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
          '            setting_in("sdmc:/switch/n-launcher/menu.cfg", "language", lang, sizeof lang);')

    # Keep overlay OFF by default (user can still opt in with overlay=on in game.cfg).
    patch('loader/runtime/game.c',
          '        nx2_overlay = !strcmp(said, "on") ? 1 : !strcmp(said, "off") ? 0 : nx2_compat;',
          '        nx2_overlay = !strcmp(said, "on") ? 1 : 0;')

    # Multi-program NSP/XCI selection (program=N): read cnmt id_offset (+0x37) and pick the requested Program NCA index.
    patch('loader/runtime/nsp.c',
          '''typedef struct {
    u64 title;
    u32 version;
    u8 kind;
    u32 n;
    struct {
        u8 id[16], type;
        u64 size;
    } own[64];
} Meta;''',
          '''int nx2_nsp_program_index;
typedef struct {
    u64 title;
    u32 version;
    u8 kind;
    u32 n;
    struct {
        u8 id[16], type, id_offset;
        u64 size;
    } own[64];
} Meta;''')

    patch('loader/runtime/nsp.c',
          '            m->own[m->n].type = b[at + 0x36], m->n++;',
          '            m->own[m->n].type = b[at + 0x36], m->own[m->n].id_offset = b[at + 0x37], m->n++;')

    patch('loader/runtime/nsp.c',
          '''static int meta_has(const Meta *m, const char *name) {  // (an NCA is named by its id)
    u8 id[16];
    if (strlen(name) < 36 || hex_bytes(name, id, 16)) return 0;
    for (u32 k = 0; k < m->n; k++)
        if (!memcmp(m->own[k].id, id, 16)) return 1;
    return 0;
}''',
          '''static int meta_has(const Meta *m, const char *name) {  // (an NCA is named by its id)
    u8 id[16];
    if (strlen(name) < 36 || hex_bytes(name, id, 16)) return 0;
    for (u32 k = 0; k < m->n; k++)
        if (!memcmp(m->own[k].id, id, 16)) return 1;
    return 0;
}
static int meta_id_offset(const Meta *m, const char *name) {
    u8 id[16];
    if (strlen(name) < 36 || hex_bytes(name, id, 16)) return -1;
    for (u32 k = 0; k < m->n; k++)
        if (!memcmp(m->own[k].id, id, 16)) return (int)m->own[k].id_offset;
    return -1;
}''')

    patch('loader/runtime/nsp.c',
          '''    for (int k = 0; k < n; k++) {
        if (!ends_with(list[k].name, ".nca") || (by_id && !meta_has(&pick, list[k].name))) continue;
        if (nca_open(&nca, f, list[k].at, list[k].size, (const u8 (*)[32])tickets, ntickets)) continue;
        if (nca.type == 0 && (!o->has_program || nca.size > o->program.size)) o->program = nca, o->has_program = 1;
        else if (nca.type == 2 && !o->has_control) o->control = nca, o->has_control = 1;
        else if (nca.type == 1 && !o->has_meta) o->meta = nca, o->has_meta = 1;
    }
    return o->has_program ? 0 : -1;''',
          '''    int prog_count = 0, exact_prog = 0;
    for (int k = 0; k < n; k++) {
        if (!ends_with(list[k].name, ".nca") || (by_id && !meta_has(&pick, list[k].name))) continue;
        if (nca_open(&nca, f, list[k].at, list[k].size, (const u8 (*)[32])tickets, ntickets)) continue;
        if (nca.type == 0) {
            prog_count++;
            const int midx = by_id ? meta_id_offset(&pick, list[k].name) : -1;
            const int pidx = midx >= 0 ? midx : (int)(nca.title & 0xFu);
            if (pidx == nx2_nsp_program_index) {
                o->program = nca, o->has_program = 1, exact_prog = 1;
            } else if (!exact_prog && nx2_nsp_program_index == 0 && (!o->has_program || nca.size > o->program.size)) {
                o->program = nca, o->has_program = 1;
            }
        } else if (nca.type == 2 && !o->has_control) o->control = nca, o->has_control = 1;
        else if (nca.type == 1 && !o->has_meta) o->meta = nca, o->has_meta = 1;
    }
    if (nx2_nsp_program_index > 0 && !exact_prog) {
        nx2_log("[nsp] program index %u not found (container has %u program NCA(s))\\n", (u64)nx2_nsp_program_index, (u64)prog_count);
        return -1;
    }
    if (prog_count > 1 && o->has_program) {
        nx2_log("[nsp] multi-program container: %u program(s), selected index %u (NCA %u MB)\\n",
                (u64)prog_count, (u64)nx2_nsp_program_index, o->program.size >> 20);
    }
    return o->has_program ? 0 : -1;''')

    patch('loader/runtime/nsp.c',
          '    const u64 title = game.has_meta ? game.title : game.program.title;',
          '    const u64 title = game.has_meta ? game.title : (nx2_nsp_program_index ? (game.program.title & ~0xFFFull) : game.program.title);')

    patch('loader/runtime/main.c',
          '        if (!strncmp(argv[k], "usb_urbs=", 9)) usb_urbs = (u32)strtoul(argv[k] + 9, NULL, 0);',
          '        if (!strncmp(argv[k], "usb_urbs=", 9)) usb_urbs = (u32)strtoul(argv[k] + 9, NULL, 0);\n        if (!strncmp(argv[k], "program=", 8)) { extern int nx2_nsp_program_index; nx2_nsp_program_index = (int)strtoul(argv[k] + 8, NULL, 10); }')

    patch('loader/runtime/svc.c',
          '''            nx2_crash("the game asked the console to switch to another program inside a multi-program title (nn::oe::ExecuteProgram, e.g. an arcade minigame or sub-mode). "
                      "The loader does not support multi-program switching yet; the request was kept from the system so the title this was started over is not marked corrupted");''',
          '''            nx2_crash("the game asked to switch to another program inside a multi-program title (nn::oe::ExecuteProgram). "
                      "In N Launcher, open Y -> Game options -> Program (multi-game) and select the requested program index (see log.txt) to launch that sub-game directly");''')

    print('Verified nx2-flow v0.9.2 sw1-loader sources; generated adapted tree in build/sw1-loader.')
    return out


if __name__ == '__main__':
    prepare()
