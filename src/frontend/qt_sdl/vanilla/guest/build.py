#!/usr/bin/env python3
"""Builds the code that runs inside the game, and writes it as C headers.

  build.py            build every feature and rewrite blobs/*.h
  build.py rules      only that one
  build.py --check    fail if blobs/*.h aren't what the sources build to

Needs arm-none-eabi-gcc (Debian and Ubuntu: gcc-arm-none-eabi). The headers are
committed, so building melonDS itself doesn't need it.
"""
import hashlib
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "blobs"
FEATURES = ["core", "multiplayer", "rules", "items", "followers", "hms", "menu"]
CFLAGS = ("-mcpu=arm946e-s -mthumb -mthumb-interwork -Os -std=gnu11 -ffreestanding -nostdlib "
          "-fno-builtin -fno-common -fomit-frame-pointer -Wall -Wextra -Werror").split()


def block(name):
    text = (HERE / "vp.h").read_text()
    def value(key):
        return int(re.search(rf"#define VP_{name.upper()}_{key}\s+(0x\w+)", text)[1], 16)
    return value("BASE"), value("SIZE")


def sources(name):
    """<name>.c, plus <name>_*.c for a feature that needs more than one file."""
    return sorted(HERE.glob(f"{name}.c")) + sorted(HERE.glob(f"{name}_*.c"))


def build(name, tmp):
    base, size = block(name)
    elf, binary = tmp / f"{name}.elf", tmp / f"{name}.bin"
    subprocess.run(["arm-none-eabi-gcc", *CFLAGS, f"-I{HERE}", *map(str, sources(name)),
                    f"-Wl,-T,{HERE / 'vp.ld'},--defsym=VP_BASE={base},--defsym=VP_SIZE={size},--build-id=none",
                    "-lgcc", "-o", str(elf)], check=True, cwd=HERE)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", "-j", ".code", str(elf), str(binary)], check=True)
    code = binary.read_bytes()
    lines = [f"// Made by guest/build.py from {', '.join(p.name for p in sources(name))}. Don't edit.",
             "// Our own code only: nothing from the game is in here.", "#pragma once", "#include <cstdint>", "",
             f"namespace VanillaBlobs {{ inline constexpr uint8_t {name}[] = {{"]
    lines += ["    " + "".join(f"0x{b:02x}," for b in code[i:i + 16]) for i in range(0, len(code), 16)]
    lines += ["}; }", ""]
    return "\n".join(lines), len(code), size


def main():
    args = sys.argv[1:]
    check = "--check" in args
    names = [a for a in args if not a.startswith("-")] or [f for f in FEATURES if sources(f)]
    bad = []
    OUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for name in names:
            text, used, size = build(name, pathlib.Path(tmp))
            path = OUT / f"{name}.h"
            if check:
                if not path.exists() or path.read_text() != text:
                    bad.append(name)
            else:
                path.write_text(text)
            print(f"{name}: {used} of {size} bytes, {hashlib.sha1(text.encode()).hexdigest()[:10]}")
    if bad:
        sys.exit(f"out of date, run build.py: {', '.join(bad)}")


if __name__ == "__main__":
    main()
