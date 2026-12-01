#!/bin/bash
# frank-xcom — the card's files: ./tools/mksd.sh OUT [UFO.iso|UFO_DIR] [TFTD.iso|TFTD_DIR]
#   OUT/xcom/common, OUT/xcom/standard   OpenXcom's own data (openxcom/bin)
#   OUT/xcom/UFO, OUT/xcom/TFTD          the original games' folders, from a CD image or
#                                        an installed copy (GEODATA, GEOGRAPH, MAPS, ...)
#   OUT/xcom/user                        options.cfg and the saves (made by the game)
# Then copy OUT/xcom to the root of the FAT32/exFAT card. The games' files are yours:
# they are never committed (sdcard/ is ignored).
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=${1:?usage: tools/mksd.sh OUT [UFO.iso|dir] [TFTD.iso|dir]}
UFO=${2:-}
TFTD=${3:-}
X="$OUT/xcom"
mkdir -p "$X/user"
rm -rf "$X/common" "$X/standard"
cp -R openxcom/bin/common openxcom/bin/standard "$X/"

# the folders OpenXcom reads from each game (the rest of a CD is the DOS game)
UFO_DIRS="GEODATA GEOGRAPH MAPS ROUTES SOUND TERRAIN UFOGRAPH UFOINTRO UNITS"
TFTD_DIRS="ANIMS FLOP_INT GEODATA GEOGRAPH MAPS ROUTES SOUND TERRAIN UFOGRAPH UNITS"

copy_game() {   # src dest dirs...
    local src=$1 dest=$2; shift 2
    rm -rf "$dest"; mkdir -p "$dest"
    if [ -f "$src" ]; then   # a CD image: bsdtar reads ISO 9660
        local pat=()
        for d in "$@"; do pat+=("$d/*"); done
        bsdtar -xf "$src" -C "$dest" "${pat[@]}" 2>/dev/null || true
    else
        for d in "$@"; do [ -d "$src/$d" ] && cp -R "$src/$d" "$dest/"; done
    fi
    chmod -R u+w "$dest"
    for d in "$@"; do [ -d "$dest/$d" ] || echo "warning: $dest has no $d" >&2; done
    echo "$dest: $(du -sh "$dest" | cut -f1)"
}

[ -n "$UFO" ] && copy_game "$UFO" "$X/UFO" $UFO_DIRS
[ -n "$TFTD" ] && copy_game "$TFTD" "$X/TFTD" $TFTD_DIRS
echo "$X: $(du -sh "$X" | cut -f1); copy it to the card's root"
