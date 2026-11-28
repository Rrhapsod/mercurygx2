#!/usr/bin/env python3
"""Regenerates assets/icon.png (128x128), assets/tv.png (1280x720) and
assets/drc.png (854x480) from the menu's own drawing code (src/ui/logo.cpp),
so the WUHB icon, the launch images and the menu share one identity.
Needs a host g++ and Pillow; the font only draws the launch-image wordmark.
Usage: python3 tools/make_icon.py [bold.ttf]"""
import subprocess, sys, tempfile
from pathlib import Path
from PIL import Image
root = Path(__file__).resolve().parents[1]
font = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf'
with tempfile.TemporaryDirectory() as t:
    exe = Path(t) / 'make_icon'
    subprocess.run(['g++', '-std=gnu++17', '-O2', '-I' + str(root / 'src'), '-I' + str(root / 'third_party'),
                    str(root / 'tools/make_icon.cpp'), str(root / 'src/ui/canvas.cpp'), str(root / 'src/ui/font.cpp'),
                    str(root / 'src/ui/logo.cpp'), '-o', str(exe)], check=True)
    subprocess.run([str(exe), font, t], check=True)
    Image.open(Path(t) / 'icon.ppm').resize((128, 128), Image.LANCZOS).save(root / 'assets/icon.png', optimize=True)
    Image.open(Path(t) / 'tv.ppm').save(root / 'assets/tv.png', optimize=True)
    Image.open(Path(t) / 'drc.ppm').save(root / 'assets/drc.png', optimize=True)
print('assets/icon.png, assets/tv.png, assets/drc.png')
