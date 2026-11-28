# SDL GX2 texture shader subset

Unmodified texture shader assembly and generated GFD include from devkitPro/SDL,
commit `a8f1e43a4a9d70cbae397433e1a3dd40113679aa`. GaryOderNichts (2022),
SDL contributors; Zlib license in LICENSE.txt. See UPSTREAM.json for hashes.
The free decaf-emu latte-assembler produces these shaders; no proprietary SDK
or compiler is required. With latte-assembler in this directory, rebuild using:

```
./latte-assembler assemble --vsh=textureShader.vsh --psh=textureShader.psh textureShader.gsh
xxd -i textureShader.gsh > textureShader.inc
```

build_shaders.sh is the unchanged upstream recipe (also references colorShader,
not included here). MercuryGX2 uses the checked-in generated include directly,
like SDL. Corresponding assembly is shipped. SDL/its renderer are not linked.
