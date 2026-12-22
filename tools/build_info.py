#!/usr/bin/env python3
"""Atualiza identificação sem alterar mtime quando o conteúdo não mudou."""
from pathlib import Path
import subprocess
import sys

def git(*args):
    result = subprocess.run(["git", *args], capture_output=True, text=True, check=False)
    return result.stdout.strip() if result.returncode == 0 else ""

revision = git("rev-parse", "--short=12", "HEAD") or "uncommitted"
if git("status", "--porcelain", "--untracked-files=normal"):
    revision += "+dirty"
profile = sys.argv[2] if len(sys.argv) > 2 else "exit-fix-20261022"
if profile not in ("exit-fix-20261022", "jit-probe-20261023", "jit-abi-20261024", "jit-cache-20261024", "sh2-core-20261024", "saturn-memory-20261024", "saturn-cart-20261024", "saturn-intback-20261024", "saturn-scu-20261024", "saturn-ipc-20261024", "bios-runner-20261024", "bios-ccr-20261024", "bios-cache-20261024", "bios-scu-init-20261024", "bios-integration-20261024", "bios-profile-20261024", "bios-gpu-20261024", "bios-parallel-20261024", "bios-accelerated-20261025", "bios-batched-20261025", "bios-tiles-20261025", "bios-blocks-20261025", "disc-boot-20261025", "performance-20261025", "performance-fix-20261025", "rework-20261025", "renderer-20261025", "display-fix-20261025", "video-guard-20261025", "vdp-bands-20261026", "dispatcher-gx2-20261027", "renderer-cache-20261028", "native-blocks-20261029", "native-loops-20261030", "memory-blocks-20261030", "renderer-resident-20261030", "cpu-recovery-20261031", "sh2-fusion-20261031", "source-cache-20261101", "structural-sh2-20261104", "cpu-cost-20261105", "native-exec-20261106", "event-exec-20261106", "seta-exec-20261107", "seta-core-20261107", "graphics-20261108", "input-20261108", "smpc-20261108", "match-trace-20261109", "match-plan-20261109", "compose-spans-20261109", "match-test39-20261109", "fast-paths40-20261115", "tile-links41-20261115", "frameskip42-20261115", "delay-loops43-20261115", "sprite-direct44-20261115", "vram-track45-20261115", "seta-fastpath46-20261116", "slice-costs47-20261116", "present-async48-20261116", "exit-fix49-20261117", "sh2-vdp2-50-20261117", "sound-51-20261118", "stretch-52-20261119", "audio-53-20261120", "compat-54-20261122", "compat-55-20261122", "games-56-20261122", "games-57-20261122", "games-58-20261122", "games-59-20261122", "games-60-20261122", "games-61-20261122", "games-62-20261121", "games-63-20261121", "games-64-20261121", "games-65-20261121", "games-66-20261122", "games-67-20261122", "games-68-20261122", "games-69-20261125", "games-70-20261126", "games-71-20261127", "games-72-20261127", "games-73-20261128", "games-74-20261128", "games-75-20261128", "games-76-20261128", "games-77-20261130", "games-78-20261201", "games-79-20261201", "games-80-20261201", "games-81-20261201", "games-82-20261201", "games-83-20261201", "release-0.1.0", "release-0.2.0", "release-0.3.0", "release-0.4.0", "games-84-20261202", "games-85-20261202", "games-86-20261202", "games-87-20261202", "games-88-20261202", "games-89-20261202", "games-90-20261203", "games-91-20261204", "games-92-20261205", "release-0.5.0", "games-93-20261205", "games-94-20261206", "games-95-20261206", "games-96-20261207", "games-97-20261215", "games-98-20261216", "games-99-20261216", "games-100-20261216", "games-101-20261217", "games-102-20261217", "games-103-20261218", "games-104-20261220", "games-105-20261221", "games-106-20261221", "games-107-20261222", "games-108-20261222", "games-109-20261222", "release-0.6.0"):
    raise SystemExit("Unknown build profile")
content = '#pragma once\n#define MERCURYGX2_VERSION "0.6.0"\n#define MERCURYGX2_REVISION "' + revision + '"\n#define MERCURYGX2_PROFILE "' + profile + '"\n'
path = Path(sys.argv[1])
if not path.exists() or path.read_text() != content:
    path.write_text(content)
