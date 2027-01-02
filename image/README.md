# Volcano OS SD-card image

Builds a flashable image: Raspberry Pi OS Lite (Debian 13 "trixie", 64-bit) with the desktop
stripped out, booting straight into Volcano OS, a standalone console for Zonto Games. Supports Raspberry Pi
3, 4, 5 and Zero 2 W.

What's in it:

- **No passwords**: it boots straight into the launcher with no login prompt, and the `volcano` account has no password.
- **Boot**: `volcano.service` runs [cage](https://github.com/cage-kiosk/cage) (a single-app Wayland compositor) on tty1 with the launcher inside. No login prompt, no desktop. If the launcher exits or crashes it restarts.
- **Screen**: 1080p at up to 60 Hz, including on a 4K TV, where games would otherwise be slow and often limited to 30 Hz (`packaging/console/screen`). Films play at 1080p too.
- **Controllers**: USB and Bluetooth pads work through SDL. The launcher's **Bluetooth** page pairs them (`bluetoothctl`); `uhid` is loaded and ERTM is disabled so Xbox pads behave. The Bluetooth drivers are loaded at boot and paired controllers are answered at once (`FastConnectable`).
- **Networking**: NetworkManager. The launcher's **Wi-Fi** page scans, joins (password via the on-screen keyboard), joins hidden networks and forgets networks. Ethernet works with no setup. On first boot with no network the Wi-Fi page opens by itself.
- **Web games and sign-in**: Chromium (Wayland), launched by the launcher. XWayland is installed for X11-only native games. Web games run in kiosk mode: no browser bars, menus or link addresses. Without it (Chromium has aborted that way in a VM) the launcher starts the game again the old way.
- **chiaki-ng's "PSN Login"** opens a web browser. While it is open the controller is a mouse (left stick moves, right stick scrolls, A / X click, B back, Y keyboard, Start closes), through a virtual mouse on `/dev/uinput` (`files/70-volcano-uinput.rules`). When the sign-in is done it closes, and "Click to Paste URL" pastes the address it ended on. (`src/padmouse.hpp`. The apps that are websites have a mouse of their own, `src/pointer.hpp`.)
- **Updates without flashing**: the launcher updates itself from Settings > System. `/usr/libexec/volcano/session` starts the newest version that works: the one on the card in `/opt/volcano`, or a downloaded one in `~/.local/share/zonto/volcanoos/system`. Only changes to what is in this folder need a new card. See [Releasing an update](../README.md#releasing-an-update).
- **SD-card friendly**: logs limited to 64 MB, no swap file, Wi-Fi power saving off.

## Build

Needs Docker (Docker Desktop on macOS, or a Linux machine) or Podman running as root, and about
15 GB free. It takes about 10 minutes on a recent Arm Mac, and much longer on an x86 machine.

    ./image/build.sh
    DOCKER=podman ./image/build.sh

The result is `image/out/<date>-volcano-os.img.xz`. Options (environment variables):

| Variable | Default | |
|---|---|---|
| `VOLCANO_COUNTRY` | `GB` | Wi-Fi regulatory country. Wrong values hide channels. |
| `VOLCANO_TZ` | `Europe/London` | Timezone |
| `VOLCANO_SSH` | `1` | SSH is on from first boot: `ssh zonto@volcano.local`, password `zonto`, with `sudo`. Anyone on your network can use that password, so change it with `passwd`. `0` leaves SSH off |
| `PIGEN_REF` | `arm64` | pi-gen branch to build with (Debian 13). If you built an earlier version, delete `image/work` first. |

The launcher source is snapshotted from your working tree (tracked and untracked,
minus gitignored files) and compiled inside the image, so a build always matches
what you have checked out.

## Flash

Raspberry Pi Imager: *Choose OS -> Use custom*, pick the `.img.xz`, choose the card.
Or from a terminal (macOS: find the disk with `diskutil list`, then
`diskutil unmountDisk /dev/diskN`):

    xzcat image/out/*-volcano-os.img.xz | sudo dd of=/dev/rdiskN bs=4m status=progress   # macOS
    xzcat image/out/*-volcano-os.img.xz | sudo dd of=/dev/sdX bs=4M status=progress      # Linux

Put the card in the Pi, plug in HDMI and a controller, power on. The root partition
grows to fill the card on first boot.

## Using it

1. First boot with no network: the **Wi-Fi** page opens. Pick your network with the d-pad, press A, type the password.
2. Back out (B), press A on **Sign in**: a code and QR appear. Scan the QR with your phone (or go to the address shown and type the code), sign in there, tap Approve. The console signs itself in. No keyboard needed.
3. Anytime: Start (or the Guide button) -> **Network** / **Bluetooth**. Controller not responding? Hold its pairing button and use the **Bluetooth** page from another controller or a keyboard.

## Known limitations

- **"Use this device's browser" sign-in needs a keyboard.** The phone sign-in is the intended route. The browser fallback (Y on the sign-in screen) opens Chromium, which has no controller-driven keyboard.
- **Signed out after two months unused.** Refresh tokens last 60 days from last use; after that, sign in on your phone again.
- **Native games must exist for `linux/aarch64`.** Web games work everywhere.
- **Bluetooth keyboards/mice that need a PIN** can't be paired from the launcher (controllers use "just works" pairing and are fine). Pair those from a console with `bluetoothctl` (Ctrl+Alt+F2 on a USB keyboard, log in as `volcano`, no password).
- Enterprise (802.1X) Wi-Fi isn't supported.
- **Lightly tested on hardware.** On a Raspberry Pi 5 it boots, draws, joins Wi-Fi, signs in and runs web games. Not confirmed there yet: controllers over Bluetooth with the lasting-pairing setting, Godot games with the libEGL in `packaging/console/egl`, HDMI sound, chiaki-ng's video and its real PlayStation sign-in (tested against a stand-in page), and how much sooner controllers connect after a start.

## Debugging

    journalctl -u volcano -b        # launcher + cage output (on a USB keyboard: Ctrl+Alt+F2, log in)
    journalctl -b -1 -e             # the end of the previous run, e.g. after the console died
    cat /etc/volcano-image          # this card's image level
    journalctl -u volcano -b | grep "Starting Volcano OS"   # which version runs, and from where
    journalctl -u volcano-health    # voltage, temperature and throttling, every half minute
    nmcli device wifi list
    bluetoothctl devices
    systemd-analyze critical-chain bluetooth.service   # what Bluetooth waited for at boot
    journalctl -b -g 'bluetooth|hci|playstation'   # when each part came up
    grep volcano ~/.local/share/zonto/volcanoos/logs/web.log   # which GPU a web game got, and its frame rate

Launcher logs for games and the browser are under `~/.local/share/zonto/volcanoos/logs`.

## Building in CI / on a self-hosted runner

`.github/workflows/image.yml` runs `image/build.sh` and uploads the image as an artifact
(manual trigger). It has not been run yet. For a k3s cluster using actions-runner-controller:

- Use a runner scale set in **dind** mode with `privileged: true` (pi-gen needs loop devices and qemu `binfmt_misc`).
- The nodes need the `loop` kernel module loaded.
- Give runners about 30 GB of ephemeral storage and 4+ GB RAM.
- On x86 nodes the arm64 image is built under qemu (the workflow registers it); expect several hours for the first build.
- Set the repo variable `IMAGE_RUNNER` to the scale set name. Otherwise it uses GitHub's free-for-public-repos `ubuntu-24.04-arm` runner, which builds natively (no qemu) and is the quickest route.
