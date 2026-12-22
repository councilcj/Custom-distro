# Emulation distro (x86_64, milestone 1)

Build: Actions tab -> "Build x86_64 ISO" -> download the `emu-x86_64-iso` artifact.

Run: `qemu-system-x86_64 -enable-kvm -m 4G -cdrom yourdistro.iso -device virtio-vga -display gtk -device intel-hda -device hda-duplex`

Menu: arrows, Ctrl+P/N/B/F, HJKL or WASD move; Enter/Space select; Esc/Backspace/Q back; Tab or 1-3 switch tabs; mouse click, wheel, right-click back.
In game: arrows, IJKL or Ctrl+P/N/B/F for the D-pad; Z/X/A/S buttons; Enter start; Right Shift select; Q/W shoulders; Esc exits.

Limits: cores needing OpenGL hardware rendering or desktop X11/GL libraries do not run yet. APPS, Settings and the era setup screen are not built yet.

USB: write the ISO to a stick (boots on legacy BIOS and on UEFI with Secure Boot off). Games and settings persist on any drive or partition formatted FAT32 or ext4 and labeled EMUDATA; put games in its roms/<system> folders. Without it, nothing survives a reboot.

Boot theme: HyperFluent by Coopydood, GPL-3.0 (grub/theme/LICENSE).
