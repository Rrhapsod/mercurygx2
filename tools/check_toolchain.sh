#!/usr/bin/env bash
set -eu
sdk_root=${DEVKITPRO:-/opt/devkitpro}
ppc_root=${DEVKITPPC:-$sdk_root/devkitPPC}
export PATH="$ppc_root/bin:$sdk_root/tools/bin:$sdk_root/portlibs/wiiu/bin:$sdk_root/portlibs/ppc/bin:$PATH"
missing=0
for tool in powerpc-eabi-g++ elf2rpl wuhbtool make python3; do
    if command -v "$tool" >/dev/null 2>&1; then
        printf 'OK %s: %s\n' "$tool" "$(command -v "$tool")"
    else
        printf 'AUSENTE: %s\n' "$tool"
        missing=1
    fi
done
for file in "$sdk_root/wut/share/wut_rules" "$sdk_root/wut/share/wut.specs" "$sdk_root/wut/include/whb/gfx.h" "$sdk_root/wut/lib/libwut.a"; do
    if [ -f "$file" ]; then printf 'OK %s\n' "$file"; else printf 'AUSENTE: %s\n' "$file"; missing=1; fi
done
if command -v powerpc-eabi-g++ >/dev/null 2>&1; then powerpc-eabi-g++ --version | head -n 1; fi
if [ "$missing" -ne 0 ]; then
    printf '\nToolchain incompleta. Veja docs/build.md. Nenhum RPX/WUHB foi gerado por esta verificacao.\n'
fi
exit "$missing"
