#!/usr/bin/env bash
# Ativa um SDK existente apenas para o comando filho; não instala nem altera SDKs.
set -euo pipefail
project_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
if [ "$#" -eq 0 ]; then printf 'Uso: bash tools/with_sdk.sh comando [argumentos...]\n' >&2; exit 2; fi
if [ -f "$project_root/../sdk/with-sdk.sh" ]; then
    # Alias específico do projeto para a seleção comum do workspace.
    if [ -n "${MERCURYGX2_SDK_ROOT:-}" ]; then export WIIU_SDK_ROOT=$MERCURYGX2_SDK_ROOT; fi
    exec bash "$project_root/../sdk/with-sdk.sh" "$@"
fi
# Checkout independente fora do workspace compartilhado.
if [ -n "${MERCURYGX2_SDK_ROOT:-}" ]; then
    sdk_root=$MERCURYGX2_SDK_ROOT
elif [ -f "${DEVKITPRO:-/opt/devkitpro}/wut/share/wut_rules" ]; then
    sdk_root=${DEVKITPRO:-/opt/devkitpro}
else
    sdk_root=/opt/devkitpro
fi
if [ ! -f "$sdk_root/wut/share/wut_rules" ]; then
    printf 'SDK incompleto: %s. Defina MERCURYGX2_SDK_ROOT; veja docs/build.md.\n' "$sdk_root" >&2
    exit 1
fi
export DEVKITPRO=$(CDPATH= cd -- "$sdk_root" && pwd)
export DEVKITPPC=${DEVKITPPC:-$DEVKITPRO/devkitPPC}
export WUT_ROOT=$DEVKITPRO/wut
export PORTLIBS_PATH=$DEVKITPRO/portlibs
export PATH="$DEVKITPRO/tools/bin:$DEVKITPPC/bin:$DEVKITPRO/portlibs/wiiu/bin:$DEVKITPRO/portlibs/ppc/bin:$PATH"
export PKG_CONFIG_LIBDIR="$DEVKITPRO/portlibs/wiiu/lib/pkgconfig:$DEVKITPRO/portlibs/ppc/lib/pkgconfig"
export PKG_CONFIG_PATH=
printf 'SDK: %s\n' "$DEVKITPRO" >&2
exec "$@"
