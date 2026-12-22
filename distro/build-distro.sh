#!/bin/sh
# Builds dist/mrm-x64.efi (unified EFI-stub image) and dist/mrm-x64.img (bootable USB image).
#
#   ./distro/build-distro.sh            # uses docker/podman (alpine:latest) unless already on Alpine as root
#   MRM_SB_KEY=db.key MRM_SB_CERT=db.crt ./distro/build-distro.sh   # optionally sign the EFI image
#
# Environment: ALPINE_MIRROR (default https://dl-cdn.alpinelinux.org/alpine), ALPINE_BRANCH (latest-stable)
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
MIRROR=${ALPINE_MIRROR:-https://dl-cdn.alpinelinux.org/alpine}
BRANCH=${ALPINE_BRANCH:-latest-stable}

# ------------------------------------------------------------------ outer: re-run inside Alpine
if [ "${MRM_INNER:-0}" != 1 ]; then
    ENGINE=""
    for e in docker podman; do command -v "$e" >/dev/null 2>&1 && { ENGINE=$e; break; }; done
    if [ -n "$ENGINE" ]; then
        echo "==> building inside $ENGINE (alpine:latest)"
        exec "$ENGINE" run --rm \
            -e MRM_INNER=1 -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
            -e ALPINE_MIRROR="$MIRROR" -e ALPINE_BRANCH="$BRANCH" \
            -e MRM_SB_KEY="${MRM_SB_KEY:-}" -e MRM_SB_CERT="${MRM_SB_CERT:-}" \
            -v "$ROOT":/work -w /work alpine:latest sh /work/distro/build-distro.sh
    fi
    if [ -f /etc/alpine-release ] && [ "$(id -u)" = 0 ]; then
        MRM_INNER=1 exec sh "$0"
    fi
    echo "error: need docker/podman, or run this as root on Alpine Linux" >&2
    exit 1
fi

# ------------------------------------------------------------------ inner (Alpine, root)
WORK=/tmp/mrm-build
ROOTFS=$WORK/rootfs
DIST=$ROOT/dist
rm -rf "$WORK"
mkdir -p "$ROOTFS" "$DIST"

echo "==> repositories ($BRANCH)"
cat > /etc/apk/repositories <<REPOS
$MIRROR/$BRANCH/main
$MIRROR/$BRANCH/community
REPOS
apk update

echo "==> builder tools"
apk add --no-cache alpine-sdk cmake make g++ git curl linux-headers binutils cpio xz \
    mtools dosfstools sfdisk e2fsprogs tar sdl2-dev mesa-dev libdrm-dev nlohmann-json \
    systemd-efistub fuse3-dev bzip2-dev zlib-dev attr-dev pkgconf ${MRM_SB_KEY:+sbsigntool}

echo "==> root filesystem packages"
mkdir -p "$ROOTFS/etc/apk"
cp /etc/apk/repositories "$ROOTFS/etc/apk/repositories"
REQUIRED=$(grep -v '^[#?]' "$HERE/packages.txt" | grep -v '^$' | tr '\n' ' ')
apk add --root "$ROOTFS" --initdb --keys-dir /etc/apk/keys --repositories-file /etc/apk/repositories \
    --no-cache $REQUIRED
for p in $(grep '^?' "$HERE/packages.txt" | tr -d '?'); do
    apk add --root "$ROOTFS" --keys-dir /etc/apk/keys --repositories-file /etc/apk/repositories \
        --no-cache "$p" >/dev/null 2>&1 || echo "   note: optional package '$p' not available"
done

echo "==> apfs-fuse (read-only APFS)"
if [ ! -x "$ROOTFS/usr/bin/apfs-fuse" ]; then
    if git clone --depth 1 --recursive https://github.com/sgan81/apfs-fuse "$WORK/apfs-fuse" >/dev/null 2>&1 &&
       cmake -S "$WORK/apfs-fuse" -B "$WORK/apfs-build" -DCMAKE_BUILD_TYPE=Release >/dev/null 2>&1 &&
       cmake --build "$WORK/apfs-build" -j"$(nproc)" >/dev/null 2>&1; then
        install -m 0755 "$WORK/apfs-build/apfs-fuse" "$ROOTFS/usr/bin/apfs-fuse"
        [ -x "$WORK/apfs-build/apfs-dump" ] && install -m 0755 "$WORK/apfs-build/apfs-dump" "$ROOTFS/usr/bin/apfs-dump"
        echo "   built apfs-fuse from source"
    else
        echo "   WARNING: apfs-fuse could not be built; APFS volumes will not be mountable"
    fi
fi

echo "==> mrm-shell"
cmake -S "$ROOT/shell" -B "$WORK/shell-build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/shell-build" -j"$(nproc)"
install -m 0755 "$WORK/shell-build/mrm-shell" "$ROOTFS/usr/bin/mrm-shell"
strip "$ROOTFS/usr/bin/mrm-shell" 2>/dev/null || true

echo "==> overlay"
rm -f "$ROOTFS/etc/os-release" "$ROOTFS/usr/lib/os-release" "$ROOTFS/etc/inittab"
cp -a "$HERE/rootfs-overlay/." "$ROOTFS/"
rm -f "$ROOTFS/usr/bin/.keep"
ln -sf ../../etc/os-release "$ROOTFS/usr/lib/os-release"
chmod 0755 "$ROOTFS/init" "$ROOTFS"/usr/libexec/mrm/*
mkdir -p "$ROOTFS/mnt" "$ROOTFS/proc" "$ROOTFS/sys" "$ROOTFS/dev" "$ROOTFS/run" "$ROOTFS/tmp"
: > "$ROOTFS/etc/fstab"
# no login prompts anywhere
rm -f "$ROOTFS/etc/securetty"

KVER=$(ls "$ROOTFS/lib/modules" | head -n1)
[ -n "$KVER" ] || { echo "error: no kernel modules found in rootfs" >&2; exit 1; }
BUILD_DATE=$(date -u +%Y-%m-%dT%H:%M:%SZ)
sed -i "s/@BUILD_DATE@/$BUILD_DATE/; s/@KERNEL@/$KVER/" "$ROOTFS/etc/mrm/version.json"

echo "==> kernel $KVER"
cp "$ROOTFS/boot/vmlinuz-lts" "$WORK/vmlinuz"
rm -rf "$ROOTFS/boot" "$ROOTFS/var/cache/apk" "$ROOTFS/usr/share/doc" "$ROOTFS/usr/share/man" "$ROOTFS/usr/share/apk"
for d in sound drivers/media drivers/net/wireless drivers/infiniband drivers/bluetooth net/bluetooth net/wireless; do
    rm -rf "$ROOTFS/lib/modules/$KVER/kernel/$d"
done
depmod -b "$ROOTFS" "$KVER"
mknod -m 600 "$ROOTFS/dev/console" c 5 1 2>/dev/null || echo "   (could not mknod /dev/console; kernel devtmpfs will provide it)"
mknod -m 666 "$ROOTFS/dev/null" c 1 3 2>/dev/null || true

echo "==> initramfs (the whole root filesystem, loaded into RAM)"
( cd "$ROOTFS" && find . | cpio -o -H newc --owner 0:0 2>/dev/null | xz -T0 -9e --check=crc32 --x86 --lzma2=dict=32MiB ) > "$WORK/initramfs.xz"
ls -lh "$WORK/initramfs.xz"

echo "==> unified EFI image"
STUB=/usr/lib/systemd/boot/efi/linuxx64.efi.stub
[ -f "$STUB" ] || { echo "error: $STUB missing (package systemd-efistub)" >&2; exit 1; }
printf '%s' "console=tty0 earlycon=efifb loglevel=7 ignore_loglevel rdinit=/init mrm.session=1" > "$WORK/cmdline.txt"
# Section VMAs are computed from the real stub size (newer stubs are bigger than fixed offsets allow).
align() { echo $(( ($1 + 4095) / 4096 * 4096 )); }
STUB_END=$(objdump -h "$STUB" | awk '/^ *[0-9]+ \./ {print $3, $4}' | while read -r s v; do echo $(( 0x$s + 0x$v )); done | sort -n | tail -1)
V_OSREL=$(align "$STUB_END")
V_CMDLINE=$(align $(( V_OSREL + $(stat -c %s "$ROOTFS/etc/os-release") )))
V_LINUX=$(align $(( V_CMDLINE + $(stat -c %s "$WORK/cmdline.txt") )))
V_INITRD=$(align $(( V_LINUX + $(stat -c %s "$WORK/vmlinuz") )))
objcopy \
    --add-section .osrel="$ROOTFS/etc/os-release" --change-section-vma .osrel=$V_OSREL \
    --add-section .cmdline="$WORK/cmdline.txt"    --change-section-vma .cmdline=$V_CMDLINE \
    --add-section .linux="$WORK/vmlinuz"          --change-section-vma .linux=$V_LINUX \
    --add-section .initrd="$WORK/initramfs.xz"    --change-section-vma .initrd=$V_INITRD \
    "$STUB" "$WORK/mrm-x64.efi"
if [ -n "${MRM_SB_KEY:-}" ] && [ -n "${MRM_SB_CERT:-}" ]; then
    echo "==> signing with Secure Boot key"
    sbsign --key "$MRM_SB_KEY" --cert "$MRM_SB_CERT" --output "$WORK/mrm-x64.efi.signed" "$WORK/mrm-x64.efi"
    mv "$WORK/mrm-x64.efi.signed" "$WORK/mrm-x64.efi"
fi
cp "$WORK/mrm-x64.efi" "$DIST/mrm-x64.efi"

echo "==> USB image (GPT + FAT32 ESP, no loop devices needed)"
EFI_BYTES=$(stat -c %s "$DIST/mrm-x64.efi")
ESP_MB=$(( EFI_BYTES / 1048576 + 64 ))
[ "$ESP_MB" -lt 128 ] && ESP_MB=128
IMG=$DIST/mrm-x64.img
rm -f "$IMG" "$WORK/esp.img"
dd if=/dev/zero of="$IMG" bs=1M count=$(( ESP_MB + 2 )) 2>/dev/null
printf 'label: gpt\nstart=2048, size=%s, type=U, name="MRM-ESP"\n' $(( ESP_MB * 2048 )) | sfdisk "$IMG" >/dev/null
mkfs.vfat -F 32 -n MRM-BOOT -C "$WORK/esp.img" $(( ESP_MB * 1024 )) >/dev/null
mmd -i "$WORK/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "$WORK/esp.img" "$DIST/mrm-x64.efi" ::/EFI/BOOT/BOOTX64.EFI
printf 'fs0:\\EFI\\BOOT\\BOOTX64.EFI\r\n' > "$WORK/startup.nsh"
mcopy -i "$WORK/esp.img" "$WORK/startup.nsh" ::/startup.nsh
dd if="$WORK/esp.img" of="$IMG" bs=1M seek=1 conv=notrunc 2>/dev/null

if [ -n "${HOST_UID:-}" ]; then chown -R "$HOST_UID:${HOST_GID:-$HOST_UID}" "$DIST" 2>/dev/null || true; fi
echo
ls -lh "$DIST/mrm-x64.efi" "$DIST/mrm-x64.img"
echo "done. Test with: distro/run-qemu.sh   Flash with: dd if=dist/mrm-x64.img of=/dev/sdX bs=4M conv=fsync"
