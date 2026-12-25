#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the dedicated Switch 1 direct-boot loader (n-launcher-sw1.nro) from pinned nx2-flow v0.9.2."""
from pathlib import Path
import argparse, json, os, subprocess, sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from prepare_sw1_loader import prepare

EXE = '.exe' if os.name == 'nt' else ''


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--sdk', required=True)
    p.add_argument('--support', default='')
    a = p.parse_args()

    out = prepare()
    sdk = Path(a.sdk)
    runtime = out / 'loader/runtime'
    zstd = out / 'menu/third_party/zstd'
    usb = out / 'menu/source/usb'
    build = ROOT / 'build/sw1-runtime'
    build.mkdir(parents=True, exist_ok=True)

    env = dict(os.environ, DEVKITPRO=sdk.as_posix())
    env['PATH'] = str(sdk / 'devkitA64/bin') + os.pathsep + a.support + os.pathsep + env.get('PATH', '')

    def run(args, cwd=ROOT):
        subprocess.run([str(s) for s in args], env=env, cwd=cwd, check=True)

    cc = sdk / f'devkitA64/bin/aarch64-none-elf-gcc{EXE}'
    arch = ['-mcpu=cortex-a78c+crypto', '-mtp=soft', '-fPIE']
    base_flags = [
        '-O2', '-ffunction-sections', '-fdata-sections', *arch,
        '-D__SWITCH__', '-D__SWITCH2__',
        f'-I{sdk.as_posix()}/libounce/include',
        f'-I{sdk.as_posix()}/portlibs/switch2/include',
    ]

    version = (ROOT / 'include/nx2link/version.hpp').read_text(encoding='utf-8').split('"')[1]
    loader_version = json.loads((ROOT / 'config/sw1-loader.json').read_text(encoding='utf-8'))['loaderVersion']
    defines = [
        '-DNX2_LOADER',
        *[f'-DNX2_GAME_{key}=nx2_game_{key.lower()}' for key in ['MB', 'ROOM_MB', 'APART_MB', 'REMOTE_MB', 'SYSRES_KB']],
        f'-DNX2_VERSION="N-Launcher-{version}-sw1-{loader_version}"',
    ]

    objects = []

    # 1. Zstd decoder (common + decompress, excluding pool.c/threading.c)
    zstd_files = [
        'common/entropy_common.c', 'common/error_private.c', 'common/fse_decompress.c',
        'common/zstd_common.c', 'common/xxhash.c', 'common/debug.c',
        'decompress/huf_decompress.c', 'decompress/zstd_ddict.c',
        'decompress/zstd_decompress.c', 'decompress/zstd_decompress_block.c',
    ]
    for zrel in zstd_files:
        source = zstd / zrel
        obj = build / ('zstd_' + zrel.replace('/', '_') + '.o')
        run([
            cc, '-c', *base_flags,
            '-DZSTD_DISABLE_ASM', '-DXXH_NAMESPACE=ZSTD_', '-DZSTD_LEGACY_SUPPORT=0', '-DDEBUGLEVEL=0', '-DZSTD_NO_TRACE',
            f'-I{zstd.as_posix()}', f'-I{(zstd / "common").as_posix()}',
            source, '-o', obj,
        ])
        objects.append(obj)

    # 2. Switch 2 USB/FatFs support required by remote.c
    for source in sorted(list(usb.glob('*.c')) + list((usb / 'fatfs').glob('*.c'))):
        obj = build / f'usb_{source.parent.name}_{source.name}.o'
        run([cc, '-c', *base_flags, f'-I{usb.as_posix()}', source, '-o', obj])
        objects.append(obj)

    # 3. Runtime C and assembly sources
    for source in sorted(runtime.glob('*')):
        if source.suffix not in ('.c', '.s'):
            continue
        obj = build / f'{source.name}.o'
        run([
            cc, '-c', '-g', '-Wall', *base_flags, *defines,
            f'-I{runtime.as_posix()}', f'-I{zstd.as_posix()}', f'-I{usb.as_posix()}',
            source, '-o', obj,
        ], cwd=runtime)
        objects.append(obj)

    elf = build / 'n-launcher-sw1.elf'
    link_map = build / 'n-launcher-sw1.map'
    run([
        cc, *arch, '-g',
        f'-specs={sdk.as_posix()}/libounce/switch.specs',
        *objects,
        f'-L{sdk.as_posix()}/libounce/lib',
        f'-L{sdk.as_posix()}/portlibs/switch2/lib',
        '-lEGL', '-lGLESv2', '-lglapi', '-ldrm_nouveau', '-lnx',
        '-Wl,--gc-sections',
        '-Wl,--wrap=__libnx_exception_entry',
        '-Wl,--wrap=svcBreak,--wrap=svcExitProcess,--wrap=svcReturnFromException,--wrap=abort,--wrap=svcExitThread',
        f'-Wl,-Map,{link_map}',
        '-o', elf,
    ])
    run([sdk / f'tools/bin/nacptool{EXE}', '--create', 'N Launcher - SW1 Direct Loader', 'David Kalil Braga / Olmectron', version, build / 'app.nacp'])
    nro = ROOT / 'dist/n-launcher-sw1.nro'
    nro.parent.mkdir(exist_ok=True)
    run([sdk / f'tools/bin/elf2nro{EXE}', elf, nro, f'--nacp={build}/app.nacp', f'--icon={sdk.as_posix()}/libounce/default_icon.jpg'])
    run([sys.executable, ROOT / 'tools/verify_switch2_package.py', nro, link_map])
    print(nro)


if __name__ == '__main__':
    main()
