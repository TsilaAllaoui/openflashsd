"""Stage the Arduino sketch with the latest RAM-linked GBA image in flash."""

from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
SKETCH = ROOT / "esp32/openflash_esp32"
STAGE = ROOT / "esp32/build/multiboot/openflash_esp32"


def main():
    image = (ROOT / "gba/gba_mb.gba").read_bytes()
    if not 0x1C0 <= len(image) <= 0x40000:
        raise SystemExit(f"Invalid multiboot image size: {len(image)}")
    if (sum(image[0xA0:0xBE]) + 0x19) & 0xFF or image[0xC3] != 0xEA:
        raise SystemExit("Bad GBA header or missing devkitARM multiboot entry at 0xC0")
    image += bytes(-len(image) % 16)

    # Stage only the firmware sources. An ordinary sketch build stays UART-only.
    STAGE.mkdir(parents=True, exist_ok=True)
    if (STAGE / "src").exists():
        shutil.rmtree(STAGE / "src")
    shutil.copytree(SKETCH / "src", STAGE / "src")
    shutil.copy2(SKETCH / "openflash_esp32.ino", STAGE)
    with (STAGE / "boot_image.h").open("w", encoding="ascii") as header:
        header.write("#pragma once\n#define OPENFLASH_BOOT_IMAGE\n")
        header.write("alignas(4) static const uint8_t boot_image[] = {\n")
        for pos in range(0, len(image), 16):
            header.write(",".join(str(b) for b in image[pos:pos+16]) + ",\n")
        header.write("};\n")
    print(f"Bundled gba/gba_mb.gba ({len(image)} bytes after alignment)")


if __name__ == "__main__":
    main()
