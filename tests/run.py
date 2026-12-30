#!/usr/bin/env python3
"""Single entry point for the host test suite.

    python tests/run.py                  # unit + integration + ui
    python tests/run.py unit             # one or more suites
    python tests/run.py -k psk_rate      # tests whose name matches a regex
    python tests/run.py --list

Android (tools/build_android.ps1 -Test) and hardware-in-the-loop scripts
(tests/hil) need their own toolchain or a board and are run separately.
"""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build' / 'tests'
SUITES = ('unit', 'integration', 'ui')


def find_tool(name, pattern):
    """PATH first, then the copy bundled with ESP-IDF on Windows."""
    found = shutil.which(name)
    if found:
        return found
    bundled = sorted(Path('C:/Espressif/tools').glob(pattern))
    return str(bundled[-1]) if bundled else None


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('suites', nargs='*', metavar='suite', help=', '.join(SUITES))
    parser.add_argument('-k', metavar='REGEX', help='only tests whose name matches')
    parser.add_argument('-j', type=int, default=os.cpu_count() or 4, help='parallel jobs')
    parser.add_argument('--list', action='store_true', help='list tests without running')
    parser.add_argument('--clean', action='store_true', help='rebuild from scratch')
    args = parser.parse_args()
    unknown = set(args.suites) - set(SUITES)
    if unknown:
        parser.error('unknown suite: ' + ', '.join(sorted(unknown)))

    # Windows uses Cygwin gcc; its runtime DLL must be on PATH for the tests too.
    cygwin = Path('C:/cygwin64/bin')
    if os.name == 'nt' and cygwin.is_dir():
        os.environ['PATH'] = str(cygwin) + os.pathsep + os.environ['PATH']
    compiler = os.environ.get('CC') or shutil.which('gcc')
    cmake = find_tool('cmake', 'cmake/*/bin/cmake.exe')
    if not compiler or not cmake:
        sys.exit('Need a C compiler (gcc or CC=...) and CMake 3.16 or newer')
    ctest = str(Path(cmake).with_name('ctest.exe' if os.name == 'nt' else 'ctest'))

    if args.clean and BUILD.exists():
        shutil.rmtree(BUILD)
    if not (BUILD / 'CMakeCache.txt').exists():
        configure = [cmake, '-S', str(ROOT / 'tests'), '-B', str(BUILD),
                     '-DCMAKE_C_COMPILER=' + Path(compiler).as_posix()]
        ninja = find_tool('ninja', 'ninja/*/ninja.exe')
        if ninja:
            configure += ['-G', 'Ninja', '-DCMAKE_MAKE_PROGRAM=' + Path(ninja).as_posix()]
        subprocess.run(configure, check=True)
    if not args.list:
        subprocess.run([cmake, '--build', str(BUILD), '-j', str(args.j)], check=True)

    select = [ctest, '--output-on-failure', '-j', str(args.j)]
    if args.suites:
        select += ['-L', '^(%s)$' % '|'.join(args.suites)]
    if args.k:
        select += ['-R', args.k]
    if args.list:
        select += ['-N']
    elif 'ui' in args.suites and not (ROOT / 'managed_components/lvgl__lvgl').is_dir():
        sys.exit('The ui suite needs LVGL: build the firmware once to download it')
    return subprocess.run(select, cwd=BUILD).returncode


if __name__ == '__main__':
    sys.exit(main())
