# Master Recovery Manager (MRM) v1.0

A minimal, appliance-style Alpine Linux recovery distro. It boots straight into a
Windows 7 Basic / WinPE "Aero-Lite" recovery shell (`mrm-shell`, C++20, SDL2 + Dear ImGui on
KMS/DRM, no X11/Wayland/login prompt). The whole root filesystem is an initramfs held in RAM, so
the boot USB (or the ESP it was started from) is unmounted right after boot.

```
distro/   packages.txt, rootfs-overlay/, build-distro.sh, run-qemu.sh
shell/    CMakeLists.txt, src/  (mrm-shell)
dist/     build output: mrm-x64.efi, mrm-x64.img
```

## Modules
System Recovery Options hub (detected OSes + ESP status), Master File Manager (dual pane, guarded
mounts, text/hex viewer-editor, LF/CRLF preserved, edits stay in RAM until Save), Embedded
Terminal (`forkpty()`, starts in the active pane's directory), Disk Health (`smartctl --json -a`),
Internal Drive Installer (ESP + `efibootmgr` + applEFI), Command Log.

## Safety rules (enforced in code)
* Every mount is `-o ro` unless you tick "Read-write (explicit)". Read-write is **downgraded to
  read-only, with a warning** for: APFS (always read-only, `apfs-fuse`), write-protected media,
  disks with a critical SMART result, and NTFS volumes where `ntfs-3g.probe --readwrite` fails
  (Windows hibernation / Fast Startup / unclean state).
* ext4 read-only mounts use `noload`, XFS `norecovery`, so nothing is replayed onto a damaged disk.
* Every mount/unmount/save/install/uninstall/reboot shows the exact command line in a confirm
  dialog before anything runs. Every executed command, timestamp and exit code is logged in RAM;
  **Export Logs** writes it to a path you choose (mount the USB read-write first) and `fsync()`s it.
* The installer only writes `\EFI\MasterRecovery\*` and `\EFI\applefi\applefi.toml` (path guard in
  code); it never touches `\EFI\BOOT\BOOTX64.EFI`, `\EFI\Microsoft` or other distro folders.
  The image is copied as `mrm-x64.efi.tmp` -> `fsync()` -> `rename()`. The boot entry is created with
  `efibootmgr --create-only` (BootOrder unchanged); "Boot once" runs `efibootmgr -n XXXX`.
  The applEFI block is appended idempotently (path matched case-insensitively) and **Uninstall**
  removes the folder, the firmware entry and that block.
* Secure Boot is read from `/sys/firmware/efi/efivars/SecureBoot-*`; if enabled you get a warning:
  `mrm-x64.efi` is unsigned. Set `MRM_SB_KEY` / `MRM_SB_CERT` when building to sign it with your own key.

## 1. Try the shell on any desktop (`--demo`)
Needs SDL2, nlohmann-json, CMake, a C++20 compiler (Dear ImGui is fetched by CMake; or pass `-DIMGUI_DIR=...`).
```sh
cmake -S shell -B build/shell && cmake --build build/shell -j
./build/shell/mrm-shell --demo
```
Demo mode uses mock `lsblk`/`smartctl` data (one SMART-critical disk, one hibernated NTFS volume, a
demo ESP under `/tmp/mrm-demo`), simulates `mount`/`umount`/`efibootmgr`/`reboot` (logged as
SIMULATED) and does real file operations only inside `/tmp/mrm-demo`. Other flags: `--windowed`,
`--software`, `--view files|terminal|health|installer|log`, `--screenshot out.bmp`.

## 2. Build the distro image
Requires Docker or Podman (or run as root on Alpine) and network access.
```sh
./distro/build-distro.sh
# -> dist/mrm-x64.efi   unified EFI-stub image (systemd-stub + linux-lts + initramfs)
# -> dist/mrm-x64.img   GPT + FAT32 ESP image with \EFI\BOOT\BOOTX64.EFI
```
The script installs `distro/packages.txt` into a rootfs with `apk --root`, builds `apfs-fuse` from
source (not in Alpine stable), builds `mrm-shell`, applies `distro/rootfs-overlay/`, packs everything
into an xz initramfs and wraps it with `objcopy` into the EFI image. Plan for >= 2 GB RAM.

## 3. Boot in QEMU
```sh
distro/run-qemu.sh            # USB image + OVMF + disposable NVMe test disk (writes discarded)
distro/run-qemu.sh --efi      # boot the bare .efi instead
distro/run-qemu.sh --persist  # keep changes to the test disk; --fresh recreates it
```
Needs `qemu-system-x86_64` and OVMF (override with `OVMF_CODE=` / `OVMF_VARS=`). The test disk has a
fake Windows ESP and an ext4 volume, so the installer, mounts and viewer can be exercised safely.

## 4. Flash to USB
```sh
sudo dd if=dist/mrm-x64.img of=/dev/sdX bs=4M conv=fsync status=progress   # double-check sdX!
```
Boot it in UEFI mode with Secure Boot off (or signed, see above).

## Notes and limits
* Written without access to real hardware: expect to tune kernel modules (`etc/mrm/modules.list`)
  and GPU firmware packages for your machines. If KMS init fails the renderer falls back to SDL's
  software renderer; the session launcher forces it after repeated crashes and eventually drops to
  a rescue shell on tty1 instead of looping.
* `lsblk` is asked for a few extra columns (`PARTTYPE,PKNAME,MODEL`) beyond the required list to
  identify the ESP reliably.
* The installer copies the image MRM was booted from; `/init` stashes it in `/run/mrm/` before the
  boot medium is unmounted (found via the `LoaderDevicePartUUID`/`LoaderImageIdentifier` EFI variables). You can edit the source path in the installer.
* Commands typed in the embedded terminal are not individually logged (only the shell start is).
