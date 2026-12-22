# Emulation distro (x86_64, milestone 1)

Build: Actions tab -> "Build x86_64 ISO" -> download the `emu-x86_64-iso` artifact.

Run: `qemu-system-x86_64 -enable-kvm -m 4G -cdrom rootfs.iso9660 -device virtio-vga -display gtk -device intel-hda -device hda-duplex`

Controls: arrows move, Enter select, Esc back, Tab switch tabs. In game: Z/X/A/S, Enter start, Right Shift select, Q/W shoulders.

Limits: cores needing OpenGL hardware rendering or desktop X11/GL libraries do not run yet. APPS, Settings and the era setup screen are not built yet.
