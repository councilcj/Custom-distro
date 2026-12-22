#!/bin/sh
set -e
T="$1"; B="$BR2_EXTERNAL_EMUDISTRO_PATH"
mkdir -p "$T/usr/lib/libretro"
cat "$B"/../cores/cores.tar.xz.part-* | xz -d | tar x -C "$T/usr/lib/libretro"
for d in $(cat "$B/board/romdirs.txt"); do mkdir -p "$T/roms/$d"; done
cat > "$T/etc/init.d/S99emufront" <<'S'
#!/bin/sh
[ "$1" = start ] || exit 0
(while true; do SDL_VIDEODRIVER=kmsdrm /usr/bin/emufront >/var/log/emufront.log 2>&1; sleep 3; done) &
S
chmod +x "$T/etc/init.d/S99emufront"
