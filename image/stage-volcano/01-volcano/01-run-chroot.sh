#!/bin/bash -e
# Inside the image (aarch64, via qemu on x86 hosts): build the launcher, wire up
# the boot service, strip what a console doesn't need.

BUILD_DEPS="build-essential cmake pkg-config libsdl2-dev libsdl2-ttf-dev libsdl2-image-dev libcurl4-openssl-dev libarchive-dev"

apt-get install -y --no-install-recommends ${BUILD_DEPS}
cmake -S /usr/src/volcano -B /tmp/volcano-build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX=/opt/volcano
cmake --build /tmp/volcano-build -j"$(nproc)"
cmake --install /tmp/volcano-build
/usr/src/volcano-egl/build.sh /opt/volcano/lib/games
rm -rf /tmp/volcano-build /usr/src/volcano /usr/src/volcano-egl

# Drop the toolchain, but never the runtime libs the launcher links against.
apt-mark manual libsdl2-2.0-0 libsdl2-ttf-2.0-0 libsdl2-image-2.0-0 libcurl4t64 libarchive13t64
apt-get purge -y ${BUILD_DEPS}
apt-get autoremove -y --purge

# Not needed on a console (and swap/man pages only cost SD-card space and wear).
for p in man-db manpages triggerhappy dphys-swapfile ntfs-3g cifs-utils nfs-common apt-listchanges; do
	if dpkg-query -W "$p" >/dev/null 2>&1; then
		apt-get purge -y --auto-remove "$p"
	fi
done

# pi-gen installs cloud-init even with ENABLE_CLOUD_INIT=0 (that only skips its settings).
# It slows every boot and can rewrite the network setup. (growpart goes with it; growing
# the card on first boot uses parted, from the initramfs.)
apt-get purge -y cloud-init rpi-cloud-init-mods
rm -rf /etc/cloud /var/lib/cloud

# NetworkManager is the only network stack: the launcher talks to it via nmcli.
# (wpa_supplicant stays: NetworkManager drives it over D-Bus for Wi-Fi.)
systemctl disable dhcpcd.service 2>/dev/null || true
systemctl enable NetworkManager.service bluetooth.service
# Keep the key when pairing. Otherwise BlueZ only does so while an agent program is running, and a controller
# paired by the launcher's one-off commands shows as connected but none of its buttons work.
sed -i 's/^#* *AlwaysPairable *=.*/AlwaysPairable = true/' /etc/bluetooth/main.conf
grep -qx 'AlwaysPairable = true' /etc/bluetooth/main.conf
# Answer a paired controller's call at once, instead of listening for it only now and then. (It costs a little
# power, which a console on the mains doesn't miss.)
for kv in 'FastConnectable = true' 'AutoEnable=true'; do
	k="${kv%%[ =]*}"
	sed -i "s/^#* *${k} *=.*/${kv}/" /etc/bluetooth/main.conf
	grep -qx "${kv}" /etc/bluetooth/main.conf
done
# Bluetooth firmware loader on Pi 3/4/Zero W (no-op elsewhere).
systemctl enable hciuart.service 2>/dev/null || true

# Boot animation: select the theme and rebuild the initramfs (if the image has one)
# so it shows as early as possible.
plymouth-set-default-theme volcano
if command -v update-initramfs >/dev/null 2>&1; then
	update-initramfs -u -k all || true
fi

# Boot straight into Volcano OS on tty1 (no login prompt).
systemctl enable volcano.service volcano-health.service
systemctl set-default multi-user.target

# No system password anywhere: the console boots straight into the launcher and the
# 'volcano' account has an empty password (tty2 rescue login needs none; SSH password
# login stays refused by sshd's defaults, so use keys if you enable SSH).
passwd -d "${FIRST_USER_NAME}"

# Administrator for SSH: zonto / zonto, with sudo. The kiosk account can't log in over the network.
id zonto >/dev/null 2>&1 || useradd -m -s /bin/bash zonto
echo 'zonto:zonto' | chpasswd
usermod -aG sudo,adm,systemd-journal,video,render,input,bluetooth,netdev zonto
install -d /etc/ssh/sshd_config.d
printf 'AllowUsers zonto\nPasswordAuthentication yes\nPermitRootLogin no\n' > /etc/ssh/sshd_config.d/10-volcano.conf

# Hardware access for the kiosk user.
usermod -aG bluetooth,video,render,input,audio,netdev "${FIRST_USER_NAME}"

apt-get clean
rm -rf /var/lib/apt/lists/*
