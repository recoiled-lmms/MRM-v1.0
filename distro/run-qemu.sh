#!/bin/sh
# Boots the MRM image in QEMU + OVMF with disposable test disks.
#   distro/run-qemu.sh [--img|--efi] [--mem MB] [--persist] [--fresh] [--tablet] [--virtio] [--nodisplay]
# Test disks (dist/qemu/) are attached with snapshot=on by default, so nothing you do
# (mounts, installs, edits) survives the VM; use --persist to keep changes.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
DIST=$ROOT/dist
Q=$DIST/qemu
MODE=img; MEM=3072; SNAP=on; FRESH=0; POINTER=usb-mouse; VGA="-vga std"; DISPLAY_OPT=""
while [ $# -gt 0 ]; do
    case $1 in
        --img) MODE=img;; --efi) MODE=efi;;
        --mem) MEM=$2; shift;;
        --persist) SNAP=off;; --fresh) FRESH=1;;
        --tablet) POINTER=usb-tablet;;
        --virtio) VGA="-device virtio-vga";;
        --nodisplay) DISPLAY_OPT="-display none -serial stdio";;
        *) echo "unknown option $1" >&2; exit 2;;
    esac; shift
done
command -v qemu-system-x86_64 >/dev/null || { echo "qemu-system-x86_64 not found" >&2; exit 1; }
if [ "$MODE" = efi ]; then NEED=$DIST/mrm-x64.efi; else NEED=$DIST/mrm-x64.img; fi
[ -f "$NEED" ] || { echo "build first: distro/build-distro.sh ($NEED missing)" >&2; exit 1; }

# --- OVMF firmware
CODE=${OVMF_CODE:-}; VARS=${OVMF_VARS:-}
if [ -z "$CODE" ]; then
    for c in /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/OVMF/OVMF_CODE.fd /usr/share/edk2/ovmf/OVMF_CODE.fd \
             /usr/share/edk2-ovmf/x64/OVMF_CODE.fd /usr/share/edk2/x64/OVMF_CODE.fd; do
        [ -f "$c" ] && { CODE=$c; VARS=$(echo "$c" | sed 's/CODE/VARS/'); break; }
    done
fi
[ -f "${CODE:-/nonexistent}" ] || { echo "OVMF not found; set OVMF_CODE=/path/OVMF_CODE.fd (and OVMF_VARS)" >&2; exit 1; }
mkdir -p "$Q"
cp -f "$VARS" "$Q/OVMF_VARS.fd"

# --- disposable test disks: GPT + FAT32 "ESP" (fake Windows loader) + ext4 with sample files
make_disk() {
    img=$Q/test-disk.img
    [ -f "$img" ] && [ "$FRESH" = 0 ] && return
    command -v sfdisk >/dev/null && command -v mkfs.vfat >/dev/null && command -v mke2fs >/dev/null && command -v mmd >/dev/null ||
        { echo "(skipping test disk: needs sfdisk, dosfstools, e2fsprogs, mtools)"; return; }
    rm -f "$img"; T=$Q/tmp; rm -rf "$T"; mkdir -p "$T/ext"
    dd if=/dev/zero of="$img" bs=1M count=1100 2>/dev/null
    printf 'label: gpt\nstart=2048, size=262144, type=U\nstart=264192, size=1900000, type=L\n' | sfdisk "$img" >/dev/null
    mkfs.vfat -F 32 -n SYSTEM -C "$T/esp.img" 131072 >/dev/null
    mmd -i "$T/esp.img" ::/EFI ::/EFI/Microsoft ::/EFI/Microsoft/Boot ::/EFI/BOOT ::/EFI/applefi
    echo fake > "$T/bootmgfw.efi"; mcopy -i "$T/esp.img" "$T/bootmgfw.efi" ::/EFI/Microsoft/Boot/bootmgfw.efi
    printf '[[entry]]\nname = "Windows"\npath = '"'"'\\EFI\\Microsoft\\Boot\\bootmgfw.efi'"'"'\nicon = "windows"\n' > "$T/applefi.toml"
    mcopy -i "$T/esp.img" "$T/applefi.toml" ::/EFI/applefi/applefi.toml
    printf 'PRETTY_NAME="MRM Test Linux"\n' > "$T/ext/os-release"; mkdir -p "$T/ext/etc"; mv "$T/ext/os-release" "$T/ext/etc/"
    printf 'hello\r\nfrom a CRLF file\r\n' > "$T/ext/crlf.txt"; printf 'LF file\n' > "$T/ext/lf.txt"
    mke2fs -q -t ext4 -L testroot -d "$T/ext" "$T/ext.img" 900M
    dd if="$T/esp.img" of="$img" bs=512 seek=2048 conv=notrunc 2>/dev/null
    dd if="$T/ext.img" of="$img" bs=512 seek=264192 conv=notrunc 2>/dev/null
    rm -rf "$T"
}
make_disk

# --- boot media
if [ "$MODE" = efi ]; then
    S=$Q/stage; rm -rf "$S"; mkdir -p "$S/EFI/BOOT"; cp "$DIST/mrm-x64.efi" "$S/EFI/BOOT/BOOTX64.EFI"
    BOOT="-drive if=none,id=boot,file=fat:rw:$S,format=raw -device usb-storage,drive=boot,bootindex=0"
else
    BOOT="-drive if=none,id=boot,file=$DIST/mrm-x64.img,format=raw,snapshot=on -device usb-storage,drive=boot,bootindex=0"
fi
DISKS=""
[ -f "$Q/test-disk.img" ] && DISKS="-drive if=none,id=nv0,file=$Q/test-disk.img,format=raw,snapshot=$SNAP -device nvme,drive=nv0,serial=MRMTEST01"

ACCEL=""; [ -w /dev/kvm ] && ACCEL="-enable-kvm -cpu host"
# shellcheck disable=SC2086
exec qemu-system-x86_64 -machine q35 $ACCEL -m "$MEM" -smp 2 \
    -drive if=pflash,format=raw,readonly=on,file="$CODE" \
    -drive if=pflash,format=raw,file="$Q/OVMF_VARS.fd" \
    $VGA -device qemu-xhci -device usb-kbd -device "$POINTER" \
    $BOOT $DISKS -nic none $DISPLAY_OPT
