#!/usr/bin/env python3
"""
Check where ee puts its two pages on every kind of flash ST makes.

Usage:
    python test/maps/maps.py FAMILY HAL_INC DEVICE_INC CORE_INC

FAMILY is ST's short name, such as g4, and the other three are the Inc folder of
its HAL driver, the Include folder of its CMSIS device headers, and the one of the
CMSIS core. CI fetches them from ST's GitHub, see .github/workflows/ci.yml.

ee.c is built with those headers for this PC, and its own search for the two
pages is run for each line of the table below, with the flash size and the
options of that line. The tests in test_ee.c run on a model of the flash, and a
model is only as right as what it was told. The table is the real thing: the
addresses, sizes and numbers in ST's reference manuals and STM32CubeProgrammer.

Needs any C compiler that makes 64 bit programs.
"""

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent

K = 1024

# One line for each kind of flash:
#   device, KB of flash, options, first page, its size, the next one's, its number, bank
# Options: "two" splits the flash into two banks where an option byte decides,
# "swap" changes the banks over, "radio N" gives the pages from N on to the
# radio core. Bank 0 means the family's erase names none. A first page of None
# means ee has to refuse. An L152xD holds 0 in its size register for 384 KB.
CASES = {
    "c0": [
        ("STM32C011xx", 32, "", 0x08007000, 2 * K, 2 * K, 14, 0),
        ("STM32C031xx", 32, "", 0x08007000, 2 * K, 2 * K, 14, 0),
        ("STM32C092xx", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 0),
    ],
    "f0": [
        ("STM32F030x6", 32, "", 0x08007800, 1 * K, 1 * K, 30, 0),
        ("STM32F030xC", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 0),
        ("STM32F072xB", 128, "", 0x0801F000, 2 * K, 2 * K, 62, 0),
    ],
    "f1": [
        ("STM32F103xB", 64, "", 0x0800F800, 1 * K, 1 * K, 62, 0),
        ("STM32F103xB", 128, "", 0x0801F800, 1 * K, 1 * K, 126, 0),
        ("STM32F103xE", 512, "", 0x0807F000, 2 * K, 2 * K, 254, 0),
        ("STM32F103xG", 1024, "", 0x080FF000, 2 * K, 2 * K, 510, 0),
        ("STM32F107xC", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 0),
        ("STM32F100xB", 128, "", 0x0801F800, 1 * K, 1 * K, 126, 0),
    ],
    "f2": [
        ("STM32F205xx", 128, "", 0x0800C000, 16 * K, 64 * K, 3, 0),
        ("STM32F207xx", 1024, "", 0x080C0000, 128 * K, 128 * K, 10, 0),
    ],
    "f3": [
        ("STM32F303xC", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 0),
        ("STM32F303xE", 512, "", 0x0807F000, 2 * K, 2 * K, 254, 0),
    ],
    "f4": [
        ("STM32F401xC", 256, "", 0x08010000, 64 * K, 128 * K, 4, 0),
        ("STM32F410Rx", 128, "", 0x0800C000, 16 * K, 64 * K, 3, 0),
        ("STM32F411xE", 512, "", 0x08040000, 128 * K, 128 * K, 6, 0),
        ("STM32F407xx", 1024, "", 0x080C0000, 128 * K, 128 * K, 10, 0),
        ("STM32F413xx", 1536, "", 0x08140000, 128 * K, 128 * K, 14, 0),
        ("STM32F429xx", 512, "two", 0x08040000, 128 * K, 128 * K, 6, 0),
        ("STM32F429xx", 1024, "", 0x080C0000, 128 * K, 128 * K, 10, 0),
        ("STM32F429xx", 1024, "two", 0x080C0000, 128 * K, 128 * K, 18, 0),
        ("STM32F429xx", 2048, "", 0x081C0000, 128 * K, 128 * K, 22, 0),
        ("STM32F469xx", 1024, "two", 0x080C0000, 128 * K, 128 * K, 18, 0),
        ("STM32F429xx", 2048, "swap", 0x081C0000, 128 * K, 128 * K, 10, 0),
    ],
    "f7": [
        ("STM32F722xx", 512, "", 0x08040000, 128 * K, 128 * K, 6, 0),
        ("STM32F730xx", 64, "", 0x08008000, 16 * K, 16 * K, 2, 0),
        ("STM32F746xx", 512, "", 0x08020000, 128 * K, 256 * K, 4, 0),
        ("STM32F746xx", 1024, "", 0x08080000, 256 * K, 256 * K, 6, 0),
        ("STM32F750xx", 64, "", None, 0, 0, 0, 0),
        ("STM32F767xx", 1024, "", 0x08080000, 256 * K, 256 * K, 6, 0),
        ("STM32F767xx", 2048, "", 0x08180000, 256 * K, 256 * K, 10, 0),
        ("STM32F767xx", 2048, "two", 0x081C0000, 128 * K, 128 * K, 22, 0),
        ("STM32F767xx", 1024, "two", 0x080C0000, 128 * K, 128 * K, 18, 0),
        ("STM32F765xx", 2048, "", 0x08180000, 256 * K, 256 * K, 10, 0),
        ("STM32F767xx", 2048, "two swap", 0x081C0000, 128 * K, 128 * K, 10, 0),
    ],
    "g0": [
        ("STM32G030xx", 64, "", 0x0800F000, 2 * K, 2 * K, 30, 1),
        ("STM32G071xx", 128, "", 0x0801F000, 2 * K, 2 * K, 62, 1),
        ("STM32G0B1xx", 128, "", 0x0801F000, 2 * K, 2 * K, 62, 1),
        ("STM32G0B1xx", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 1),
        ("STM32G0B1xx", 256, "two", 0x0803F000, 2 * K, 2 * K, 62, 2),
        ("STM32G0B1xx", 512, "two", 0x0807F000, 2 * K, 2 * K, 126, 2),
        ("STM32G0B1xx", 512, "two swap", 0x0807F000, 2 * K, 2 * K, 126, 1),
    ],
    "g4": [
        ("STM32G431xx", 128, "", 0x0801F000, 2 * K, 2 * K, 62, 1),
        ("STM32G491xx", 512, "", 0x0807F000, 2 * K, 2 * K, 254, 1),
        ("STM32G474xx", 512, "two", 0x0807F000, 2 * K, 2 * K, 126, 2),
        ("STM32G474xx", 512, "", 0x0807E000, 4 * K, 4 * K, 126, 1),
        ("STM32G474xx", 256, "two", 0x0805F000, 2 * K, 2 * K, 62, 2),
        ("STM32G474xx", 256, "", 0x0803E000, 4 * K, 4 * K, 62, 1),
        ("STM32G473xx", 128, "two", 0x0804F000, 2 * K, 2 * K, 30, 2),
        ("STM32G483xx", 256, "two", 0x0805F000, 2 * K, 2 * K, 62, 2),
        ("STM32G474xx", 512, "two swap", 0x0807F000, 2 * K, 2 * K, 126, 1),
    ],
    "h5": [
        ("STM32H503xx", 128, "", 0x0801C000, 8 * K, 8 * K, 6, 2),
        ("STM32H523xx", 256, "", 0x0803C000, 8 * K, 8 * K, 14, 2),
        ("STM32H563xx", 1024, "", 0x080FC000, 8 * K, 8 * K, 62, 2),
        ("STM32H563xx", 2048, "", 0x081FC000, 8 * K, 8 * K, 126, 2),
        ("STM32H5F5xx", 4096, "", 0x083FC000, 8 * K, 8 * K, 254, 2),
        ("STM32H5E5xx", 3072, "", 0x082FC000, 8 * K, 8 * K, 190, 2),
        ("STM32H503xx", 128, "swap", 0x0801C000, 8 * K, 8 * K, 6, 1),
    ],
    "h7": [
        ("STM32H723xx", 512, "", 0x08040000, 128 * K, 128 * K, 2, 1),
        ("STM32H723xx", 1024, "", 0x080C0000, 128 * K, 128 * K, 6, 1),
        ("STM32H743xx", 2048, "", 0x081C0000, 128 * K, 128 * K, 6, 2),
        ("STM32H743xx", 1024, "", 0x08140000, 128 * K, 128 * K, 2, 2),
        ("STM32H745xx", 2048, "", 0x081C0000, 128 * K, 128 * K, 6, 2),
        ("STM32H745xG", 1024, "", 0x08140000, 128 * K, 128 * K, 2, 2),
        ("STM32H7A3xxQ", 2048, "", 0x081FC000, 8 * K, 8 * K, 126, 2),
        ("STM32H7A3xxQ", 1024, "", 0x0817C000, 8 * K, 8 * K, 62, 2),
        ("STM32H7B0xx", 128, "", 0x0801C000, 8 * K, 8 * K, 14, 1),
        ("STM32H750xx", 128, "", None, 0, 0, 0, 0),
        ("STM32H730xx", 128, "", None, 0, 0, 0, 0),
        ("STM32H743xx", 2048, "swap", 0x081C0000, 128 * K, 128 * K, 6, 2),
    ],
    "h7rs": [
        ("STM32H7S3xx", 64, "", 0x0800C000, 8 * K, 8 * K, 6, 0),
    ],
    "l0": [
        ("STM32L011xx", 16, "", 0x08003F00, 128, 128, 126, 0),
        ("STM32L053xx", 64, "", 0x0800FF00, 128, 128, 510, 0),
        ("STM32L073xx", 192, "", 0x0802FF00, 128, 128, 1534, 0),
    ],
    "l1": [
        ("STM32L152xB", 128, "", 0x0801FE00, 256, 256, 510, 0),
        ("STM32L152xD", 0, "", 0x0805FE00, 256, 256, 1534, 0),
        ("STM32L152xE", 512, "", 0x0807FE00, 256, 256, 2046, 0),
    ],
    "l4": [
        ("STM32L432xx", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 1),
        ("STM32L476xx", 1024, "two", 0x080FF000, 2 * K, 2 * K, 254, 2),
        ("STM32L476xx", 512, "two", 0x0807F000, 2 * K, 2 * K, 126, 2),
        ("STM32L476xx", 512, "", 0x0807F000, 2 * K, 2 * K, 254, 1),
        ("STM32L496xx", 512, "", 0x0807F000, 2 * K, 2 * K, 254, 1),
        ("STM32L4R5xx", 2048, "two", 0x081FE000, 4 * K, 4 * K, 254, 2),
        ("STM32L4R5xx", 2048, "", 0x081FC000, 8 * K, 8 * K, 254, 1),
        ("STM32L476xx", 1024, "", 0x080FF000, 2 * K, 2 * K, 254, 2),
        ("STM32L4P5xx", 1024, "two", 0x080FE000, 4 * K, 4 * K, 126, 2),
        ("STM32L4R5xx", 1024, "two", 0x080FE000, 4 * K, 4 * K, 126, 2),
        ("STM32L476xx", 1024, "two swap", 0x080FF000, 2 * K, 2 * K, 254, 1),
    ],
    "l5": [
        ("STM32L552xx", 512, "two", 0x0807F000, 2 * K, 2 * K, 126, 2),
        ("STM32L552xx", 512, "", 0x0807E000, 4 * K, 4 * K, 126, 1),
        ("STM32L552xx", 256, "two", 0x0803F000, 2 * K, 2 * K, 62, 2),
        ("STM32L552xx", 256, "", 0x0803E000, 4 * K, 4 * K, 62, 1),
        ("STM32L552xx", 512, "two swap", 0x0807F000, 2 * K, 2 * K, 126, 1),
    ],
    "u0": [
        ("STM32U031xx", 64, "", 0x0800F000, 2 * K, 2 * K, 30, 1),
        ("STM32U083xx", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 1),
    ],
    "u3": [
        ("STM32U385xx", 1024, "two", 0x080FE000, 4 * K, 4 * K, 126, 2),
        ("STM32U385xx", 1024, "", 0x080FE000, 4 * K, 4 * K, 126, 2),
        ("STM32U385xx", 512, "", 0x0807E000, 4 * K, 4 * K, 126, 1),
        ("STM32U3B5xx", 2048, "two", 0x081FE000, 4 * K, 4 * K, 254, 2),
        ("STM32U335xx", 256, "two", 0x0803E000, 4 * K, 4 * K, 30, 2),
        ("STM32U335xx", 256, "", 0x0803E000, 4 * K, 4 * K, 62, 1),
        ("STM32U385xx", 1024, "two swap", 0x080FE000, 4 * K, 4 * K, 126, 1),
    ],
    "u5": [
        ("STM32U575xx", 2048, "", 0x081FC000, 8 * K, 8 * K, 126, 2),
        ("STM32U535xx", 512, "two", 0x0807C000, 8 * K, 8 * K, 30, 2),
        ("STM32U575xx", 2048, "two", 0x081FC000, 8 * K, 8 * K, 126, 2),
        ("STM32U575xx", 1024, "two", 0x080FC000, 8 * K, 8 * K, 62, 2),
        ("STM32U575xx", 1024, "", 0x080FC000, 8 * K, 8 * K, 126, 1),
        ("STM32U5A5xx", 4096, "two", 0x083FC000, 8 * K, 8 * K, 254, 2),
        ("STM32U575xx", 2048, "two swap", 0x081FC000, 8 * K, 8 * K, 126, 1),
    ],
    "wb": [
        ("STM32WB55xx", 1024, "", 0x080FE000, 4 * K, 4 * K, 254, 0),
        ("STM32WB15xx", 320, "", 0x0804F000, 2 * K, 2 * K, 158, 0),
        ("STM32WB55xx", 1024, "radio 208", 0x080CE000, 4 * K, 4 * K, 206, 0),
        ("STM32WB15xx", 320, "radio 100", 0x08031000, 2 * K, 2 * K, 98, 0),
    ],
    "wba": [
        ("STM32WBA55xx", 1024, "", 0x080FC000, 8 * K, 8 * K, 126, 0),
        ("STM32WBA65xx", 2048, "two", 0x081FC000, 8 * K, 8 * K, 126, 2),
        ("STM32WBA65xx", 1024, "", 0x080FC000, 8 * K, 8 * K, 126, 1),
        ("STM32WBA25xx", 512, "", 0x0807E000, 4 * K, 4 * K, 126, 0),
        ("STM32WBA65xx", 2048, "two swap", 0x081FC000, 8 * K, 8 * K, 126, 1),
    ],
    "wl": [
        ("STM32WL55xx", 256, "", 0x0803F000, 2 * K, 2 * K, 126, 0),
    ],
    "wb0": [
        ("STM32WB05", 192, "", 0x1006F000, 2 * K, 2 * K, 94, 0),
        ("STM32WB09", 512, "", 0x100BF000, 2 * K, 2 * K, 254, 0),
    ],
    "wl3": [
        ("STM32WL3XX", 256, "", 0x1007F000, 2 * K, 2 * K, 126, 0),
    ],
}

# The HAL's template configuration turns every module on, and a few devices do
# not have them all. ee needs only these.
MODULE = re.compile(r"#define +HAL_\w*MODULE_ENABLED")
NEEDED = re.compile(r"#define +HAL_(MODULE|(FLASH|RCC|GPIO|DMA|CORTEX|PWR|ICACHE|EXTI)_MODULE)_ENABLED")


def hal_header(family):
    """The HAL's main header and configuration: most families are xx, two are x."""
    tail = "x" if family in ("wb0", "wl3") else "xx"
    return f"stm32{family}{tail}_hal"


def build(compiler, device, family, hal, dev, core, work):
    """Build ee's search for one device. Returns the program, or exits with the compiler's words."""
    folder = work / device
    folder.mkdir()
    header = hal_header(family)
    conf = (hal / f"{header}_conf_template.h").read_text(encoding="utf-8", errors="replace")
    conf = "\n".join(line for line in conf.splitlines() if not MODULE.match(line) or NEEDED.match(line))
    (folder / f"{header}_conf.h").write_text(conf, encoding="utf-8")
    (folder / "main.h").write_text(f'#include "{header}.h"\n', encoding="utf-8")

    program = folder / "maps.exe"
    command = [compiler, "-std=gnu11", "-w", "-Wno-implicit-function-declaration", "-O1", f"-D{device}", "-DUSE_HAL_DRIVER",
               "-DCORE_CM7" if family == "h7" else "-DCORE_CM4", "-D__ARM_ARCH=7", "-D__ARM_ARCH_PROFILE='M'",
               f"-I{folder}", f"-I{hal}", f"-I{dev}", f"-I{core}", f"-I{HERE}", f"-I{ROOT / 'src'}", f"-I{ROOT / 'test' / 'fake'}",
               str(HERE / "maps.c"), str(HERE / "stubs.c"), "-o", str(program)]
    result = subprocess.run(command, capture_output=True, text=True, errors="replace")

    if result.returncode != 0:
        print("\n".join([line for line in result.stderr.splitlines() if "error" in line or "undefined" in line][:8]))
        sys.exit(f"FAIL: {device} does not build")

    return program


def look(program, kb, options):
    """Run the search. Returns whether it found two pages, and each as (address, size, number, bank)."""
    words = options.split()
    radio = words[words.index("radio") + 1] if "radio" in words else "0"
    result = subprocess.run([str(program), str(kb), str(int("two" in words)), str(int("swap" in words)), radio],
                            capture_output=True, text=True)
    if result.returncode != 0:
        return None, f"stopped with {result.returncode}"

    lines = [[int(n) for n in line.split()] for line in result.stdout.splitlines()]
    return bool(lines[0][0]), [tuple(line[1:]) for line in lines]


def show(pages):
    return ", ".join(f"0x{a:08X} {s // K} KB number {n} bank {b}" if s >= K else f"0x{a:08X} {s} B number {n} bank {b}"
                     for a, s, n, b in pages)


def main():
    if len(sys.argv) != 5:
        print(__doc__)
        return 2

    family = sys.argv[1]
    hal, dev, core = (Path(a).resolve() for a in sys.argv[2:])
    compiler = shutil.which("gcc") or shutil.which("clang") or shutil.which("cc")

    if compiler is None:
        print("No C compiler on PATH.")
        return 2

    wrong = 0
    with tempfile.TemporaryDirectory() as temp:
        programs = {}

        for device, kb, options, first, size, size_2, number, bank in CASES[family]:
            if device not in programs:
                programs[device] = build(compiler, device, family, hal, dev, core, Path(temp))

            found, pages = look(programs[device], kb, options)
            name = f"{device} {kb} KB {options}".strip()

            if first is None:
                right, want = found is False, "to be refused"
            else:
                expected = [(first, size, number, bank), (first + size, size_2, number + 1, bank)]
                right, want = found is True and pages == expected, show(expected)

            if right:
                print(f"ok    {name}")
            else:
                wrong += 1
                print(f"WRONG {name}\n      wants {want}\n      ee    {pages if found is None else show(pages)}"
                      f"{' but refused' if found is False else ''}")

    print(f"\n{'FAIL' if wrong else 'PASS'}: {len(CASES[family]) - wrong} of {len(CASES[family])} right")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
