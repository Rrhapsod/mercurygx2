#!/usr/bin/env bash
set -eu
if [ "$#" -ne 2 ]; then printf 'Uso: %s entrada.rpx saida.wuhb\n' "$0" >&2; exit 2; fi
project_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
sdk_root=${DEVKITPRO:-/opt/devkitpro}
export PATH="$sdk_root/tools/bin:$sdk_root/portlibs/wiiu/bin:$sdk_root/portlibs/ppc/bin:$PATH"
command -v wuhbtool >/dev/null 2>&1 || { printf 'wuhbtool ausente; veja docs/build.md\n' >&2; exit 1; }
[ -f "$1" ] || { printf 'RPX ausente: %s\n' "$1" >&2; exit 1; }
# Sem --content: BIOS, jogos, logs e saves nunca entram no WUHB.
exec wuhbtool "$1" "$2" --name "MercuryGX2" --short-name "MercuryGX2" --author "Renan" --icon "$project_root/assets/icon.png" --tv-image "$project_root/assets/tv.png" --drc-image "$project_root/assets/drc.png"
