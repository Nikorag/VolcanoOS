#!/bin/bash -e
# Host side: copy files into the image root. (build.sh drops the launcher
# source into files/volcano-src before pi-gen starts.)

install -d "${ROOTFS_DIR}/usr/src/volcano"
cp -a files/volcano-src/. "${ROOTFS_DIR}/usr/src/volcano/"

install -m 644 files/volcano.service "${ROOTFS_DIR}/etc/systemd/system/volcano.service"
install -d "${ROOTFS_DIR}/usr/libexec/volcano"
install -m 755 files/volcano-session "${ROOTFS_DIR}/usr/libexec/volcano/session"
# How far the system itself has got: a software update says which level it needs (src/updater.hpp).
install -m 644 files/volcano-image "${ROOTFS_DIR}/etc/volcano-image"
install -d "${ROOTFS_DIR}/etc/udev/rules.d"
install -m 644 files/70-volcano-uinput.rules "${ROOTFS_DIR}/etc/udev/rules.d/70-volcano-uinput.rules"
install -m 755 files/volcano-health "${ROOTFS_DIR}/usr/libexec/volcano/health"
install -m 644 files/volcano-health.service "${ROOTFS_DIR}/etc/systemd/system/volcano-health.service"
install -m 755 files/xdg-open "${ROOTFS_DIR}/usr/local/bin/xdg-open"
install -d "${ROOTFS_DIR}/usr/share/plymouth/themes/volcano"
install -m 644 files/plymouth/volcano/* "${ROOTFS_DIR}/usr/share/plymouth/themes/volcano/"
install -d "${ROOTFS_DIR}/etc/chromium.d"
install -m 644 files/chromium-volcano "${ROOTFS_DIR}/etc/chromium.d/volcano"
install -d "${ROOTFS_DIR}/etc/systemd/journald.conf.d"
install -m 644 files/journald-volcano.conf "${ROOTFS_DIR}/etc/systemd/journald.conf.d/volcano.conf"
install -m 644 files/modprobe-volcano.conf "${ROOTFS_DIR}/etc/modprobe.d/volcano.conf"
install -m 644 files/modules-volcano.conf "${ROOTFS_DIR}/etc/modules-load.d/volcano.conf"
install -d "${ROOTFS_DIR}/etc/systemd/system-preset"
install -m 644 files/00-volcano.preset "${ROOTFS_DIR}/etc/systemd/system-preset/00-volcano.preset"
install -d "${ROOTFS_DIR}/etc/polkit-1/rules.d"
install -m 644 files/50-volcano.rules "${ROOTFS_DIR}/etc/polkit-1/rules.d/50-volcano.rules"
install -d "${ROOTFS_DIR}/etc/NetworkManager/conf.d"
install -m 644 files/networkmanager-volcano.conf "${ROOTFS_DIR}/etc/NetworkManager/conf.d/volcano.conf"

# Quiet, flicker-free boot straight into the launcher, and a regulatory domain
# so the Wi-Fi radio is not left blocked on first boot.
COUNTRY="${WPA_COUNTRY:-GB}"
# `splash` starts the Plymouth boot animation; console output is moved off tty1 and
# systemd's [ OK ] status lines are switched off so nothing flashes over it.
sed -i "s/console=tty1/console=tty3/" "${ROOTFS_DIR}/boot/firmware/cmdline.txt"
sed -i "1s/\$/ quiet splash plymouth.ignore-serial-consoles systemd.show_status=false rd.systemd.show_status=false loglevel=3 logo.nologo vt.global_cursor_default=0 consoleblank=0 cfg80211.ieee80211_regdom=${COUNTRY}/" \
	"${ROOTFS_DIR}/boot/firmware/cmdline.txt"
cat >> "${ROOTFS_DIR}/boot/firmware/config.txt" <<'EOF'

# --- Volcano OS ---
disable_splash=1
boot_delay=0
EOF
