#!/bin/sh
# Builds one ISO that boots on legacy BIOS and UEFI (Secure Boot off).
set -e
img="$1"; out="$2"; here=$(dirname "$0"); d=$(mktemp -d)
mkdir -p "$d/boot/grub/themes/hf"
cp "$here/grub.cfg" "$d/boot/grub/"
cp -r "$here/theme/." "$d/boot/grub/themes/hf/"
cp "$img/bzImage" "$d/boot/bzImage"
cp "$img/rootfs.cpio.gz" "$d/boot/initrd"
grub-mkrescue -o "$out" "$d"
rm -rf "$d"
