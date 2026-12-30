#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify pinned nx2-flow v0.9.2 Switch 1 direct-boot loader sources and apply N Launcher path adaptations."""
from pathlib import Path
import hashlib, json, shutil

ROOT = Path(__file__).resolve().parents[1]


def prepare():
    pin = json.loads((ROOT / 'config/sw1-loader.json').read_text(encoding='utf-8'))
    source = ROOT / 'third_party/nx2-flow-sw1'
    out = ROOT / 'build/sw1-loader'
    for name, expected in pin['files'].items():
        p = source / name
        if hashlib.sha256(p.read_bytes()).hexdigest() != expected:
            raise RuntimeError(f'Pinned sw1-loader source changed: {name}')
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, target)

    def patch(name, before, after):
        p = out / name
        s = p.read_text(encoding='utf-8')
        if s.count(before) != 1:
            raise RuntimeError(f'Patch no longer applies exactly once: {name}: {before[:70]}')
        p.write_text(s.replace(before, after), encoding='utf-8', newline='\n')

    # Redirect data root from /nx2-flow to /switch/n-launcher.
    patch('loader/runtime/nx2.h',
          '#define NX2_TOOL "nx2-flow"',
          '#define NX2_TOOL "switch/n-launcher"')

    patch('loader/runtime/log.c',
          '    mkdir("sdmc:/" NX2_TOOL, 0777);',
          '    mkdir("sdmc:/switch", 0777);\n    mkdir("sdmc:/" NX2_TOOL, 0777);')

    patch('loader/runtime/main.c',
          'FILE *next = fopen("sdmc:/nx2-flow/next.txt", "r");',
          'FILE *next = fopen("sdmc:/switch/n-launcher/next.txt", "r");')

    patch('loader/runtime/rom.c',
          '#define NX2_HOME "/nx2-flow/none"',
          '#define NX2_HOME "/switch/n-launcher/none"')

    # game.c: home dir, prod.keys fallback, compat fallback, menu.cfg, and overlay off by default.
    patch('loader/runtime/game.c',
          'static char home[40] = "/nx2-flow/unknown";',
          'static char home[64] = "/switch/n-launcher/unknown";')

    patch('loader/runtime/game.c',
          '    strcpy(home, "/nx2-flow/"), strcat(home, nx2_game_id);\n    mkdir("sdmc:/nx2-flow", 0777);',
          '    strcpy(home, "/switch/n-launcher/"), strcat(home, nx2_game_id);\n    mkdir("sdmc:/switch", 0777);\n    mkdir("sdmc:/switch/n-launcher", 0777);')

    patch('loader/runtime/game.c',
          '        if (nx2_nsp_build(path, "sdmc:/switch/prod.keys", &nup.toc, &nup.toc_size, &nup.npackages, &nup.size)) return -1;',
          '        struct stat kst;\n        const char *kpath = !stat("sdmc:/switch/prod.keys", &kst) ? "sdmc:/switch/prod.keys" : "sdmc:/switch/n-launcher/prod.keys";\n        if (nx2_nsp_build(path, kpath, &nup.toc, &nup.toc_size, &nup.npackages, &nup.size)) return -1;')

    patch('loader/runtime/game.c',
          '            char path[96];\n            snprintf(path, sizeof path, "sdmc:/nx2-flow/compat/%s.nso.zst", compat[j]);',
          '            char path[128];\n            struct stat cst;\n            snprintf(path, sizeof path, "sdmc:/switch/n-launcher/compat/%s.nso.zst", compat[j]);\n            if (stat(path, &cst)) snprintf(path, sizeof path, "sdmc:/nx2-flow/compat/%s.nso.zst", compat[j]);')

    patch('loader/runtime/game.c',
          '                FILE *m = fopen("sdmc:/nx2-flow/menu.cfg", "r");',
          '                FILE *m = fopen("sdmc:/switch/n-launcher/menu.cfg", "r");')

    patch('loader/runtime/game.c',
          '            setting_in("sdmc:/nx2-flow/menu.cfg", "language", lang, sizeof lang);',
          '            setting_in("sdmc:/switch/n-launcher/menu.cfg", "game_language", lang, sizeof lang);')

    # Keep overlay OFF by default (user can still opt in with overlay=on in game.cfg).
    patch('loader/runtime/game.c',
          '        nx2_overlay = !strcmp(said, "on") ? 1 : !strcmp(said, "off") ? 0 : nx2_compat;',
          '        nx2_overlay = !strcmp(said, "on") ? 1 : 0;')

    print('Verified nx2-flow v0.9.2 sw1-loader sources; generated adapted tree in build/sw1-loader.')
    return out


if __name__ == '__main__':
    prepare()
