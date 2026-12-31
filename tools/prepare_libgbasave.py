"""Stage the part of libgbasave made for small devices as an Arduino library."""

from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "esp32/lib/libgbasave"
STAGE = ROOT / "esp32/build/libgbasave"

# The same list is in esp32/CMakeLists.txt.
SOURCES = ["analyzer", "compat_database", "exact_plan", "nor_layout", "nor_patch", "nor_prepare", "save_memory",
           "save_plan"]


def main():
    if not (SOURCE / "include/gbasave/streaming.h").exists():
        raise SystemExit(f"{SOURCE} is empty. Run: git submodule update --init --recursive")

    if STAGE.exists():
        shutil.rmtree(STAGE)
    shutil.copytree(SOURCE / "include", STAGE / "src")
    shutil.copytree(SOURCE / "src/streaming/internal", STAGE / "src/streaming/internal")
    for name in SOURCES:
        shutil.copy2(SOURCE / f"src/streaming/{name}.cpp", STAGE / "src/streaming")
    shutil.copy2(SOURCE / "src/flash_semantic.cpp", STAGE / "src")
    for name in ("gbabr_plan_db.h", "m36_assets.h", "save_memory_assets.h", "superfw_patch_db.h"):
        shutil.copy2(SOURCE / "generated" / name, STAGE / "src")
    # Arduino only finds a library by a header at its top level.
    (STAGE / "src/libgbasave.h").write_text('#pragma once\n#include "gbasave/streaming.h"\n', encoding="ascii")
    (STAGE / "library.properties").write_text(
        "name=libgbasave\nversion=1.0.0\nauthor=libgbasave\nmaintainer=libgbasave\n"
        "sentence=Save patches for GBA games.\nparagraph=Copy made by tools/prepare_libgbasave.py.\n"
        "category=Other\nurl=\narchitectures=*\nincludes=libgbasave.h\n", encoding="ascii")


if __name__ == "__main__":
    main()
