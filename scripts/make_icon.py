#!/usr/bin/env python3
"""
Download the Minecraft Ender Pearl texture and build a crisp multi-resolution
Windows .ico file (nearest-neighbor pixel-art upscaling) for the Ender app.
"""

from __future__ import annotations

import argparse
import io
import struct
import sys
import urllib.request
from pathlib import Path
from PIL import Image

DEFAULT_URL = (
    "https://raw.githubusercontent.com/InventivetalentDev/minecraft-assets/"
    "1.21.4/assets/minecraft/textures/item/ender_pearl.png"
)

ICON_SIZES = [16, 24, 32, 48, 64, 128, 256]


def download_texture(url: str, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    req = urllib.request.Request(
        url,
        headers={"User-Agent": "Ender-NBT-Tweaker-Build/1.0"},
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = resp.read()
    dest.write_bytes(data)


def encode_bmp_dib_rgba(img: Image.Image) -> bytes:
    """Encode a Pillow RGBA image as a 32-bit ICO BITMAPINFOHEADER + BGRA + AND mask."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    pixels = rgba.tobytes()

    # BITMAPINFOHEADER (40 bytes): height is doubled to account for XOR + AND masks
    header = struct.pack(
        "<IIIHHIIIIII",
        40,            # biSize
        w,             # biWidth
        h * 2,         # biHeight (XOR + AND)
        1,             # biPlanes
        32,            # biBitCount (32-bit BGRA)
        0,             # biCompression (BI_RGB)
        w * h * 4,     # biSizeImage
        0, 0, 0, 0,
    )

    # Bottom-up BGRA scanlines
    xor_rows = bytearray()
    for y in range(h - 1, -1, -1):
        row_start = y * w * 4
        for x in range(w):
            i = row_start + x * 4
            r, g, b, a = pixels[i], pixels[i + 1], pixels[i + 2], pixels[i + 3]
            xor_rows.extend((b, g, r, a))

    # 1-bit AND mask (bottom-up, rows padded to 4-byte boundary)
    and_row_stride = ((w + 31) // 32) * 4
    and_rows = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray(and_row_stride)
        row_start = y * w * 4
        for x in range(w):
            a = pixels[row_start + x * 4 + 3]
            if a == 0:
                row[x // 8] |= 1 << (7 - (x % 8))
        and_rows.extend(row)

    return header + bytes(xor_rows) + bytes(and_rows)


def encode_png(img: Image.Image) -> bytes:
    buf = io.BytesIO()
    img.convert("RGBA").save(buf, format="PNG", optimize=True)
    return buf.getvalue()


def build_ico(src_png: Path, dst_ico: Path) -> None:
    base = Image.open(src_png).convert("RGBA")

    # Ensure square canvas if source isn't already square
    if base.width != base.height:
        side = max(base.width, base.height)
        canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
        canvas.paste(base, ((side - base.width) // 2, (side - base.height) // 2))
        base = canvas

    entries: list[tuple[int, int, bytes]] = []
    for sz in ICON_SIZES:
        # Use NEAREST so the 16x16 Minecraft pixel art stays crisp at every size.
        resized = base.resize((sz, sz), Image.Resampling.NEAREST)
        # Use standard 32-bit BMP DIB for <= 64px (maximum compatibility with
        # Win32 LoadIcon, rc.exe, windres, and taskbar) and PNG for 128/256px.
        if sz >= 128:
            payload = encode_png(resized)
        else:
            payload = encode_bmp_dib_rgba(resized)
        entries.append((sz, sz, payload))

    # ICONDIR header (6 bytes) + ICONDIRENTRY (16 bytes each)
    header = struct.pack("<HHH", 0, 1, len(entries))
    offset = 6 + 16 * len(entries)
    dir_entries = bytearray()
    image_data = bytearray()

    for w, h, payload in entries:
        bw = 0 if w >= 256 else w
        bh = 0 if h >= 256 else h
        dir_entries.extend(
            struct.pack(
                "<BBBBHHII",
                bw,            # bWidth
                bh,            # bHeight
                0,             # bColorCount
                0,             # bReserved
                1,             # wPlanes
                32,            # wBitCount
                len(payload),  # dwBytesInRes
                offset,        # dwImageOffset
            )
        )
        image_data.extend(payload)
        offset += len(payload)

    dst_ico.parent.mkdir(parents=True, exist_ok=True)
    dst_ico.write_bytes(header + bytes(dir_entries) + bytes(image_data))


def main() -> int:
    parser = argparse.ArgumentParser(description="Build Ender Pearl app .ico")
    parser.add_argument("--url", default=DEFAULT_URL, help="Texture PNG URL")
    parser.add_argument(
        "--png", default="assets/ender_pearl.png", help="Local PNG path"
    )
    parser.add_argument("--ico", default="assets/ender.ico", help="Output ICO path")
    parser.add_argument(
        "--download",
        action="store_true",
        help="Download texture from URL (overwriting local PNG if reachable)",
    )
    args = parser.parse_args()

    png_path = Path(args.png)
    ico_path = Path(args.ico)

    if args.download or not png_path.exists():
        try:
            print(f"Downloading Minecraft Ender Pearl texture from {args.url} ...")
            download_texture(args.url, png_path)
            print(f"Saved {png_path} ({png_path.stat().st_size} bytes)")
        except Exception as exc:
            if png_path.exists():
                print(
                    f"Warning: download failed ({exc}); using existing {png_path}",
                    file=sys.stderr,
                )
            else:
                print(f"Error: failed to download texture: {exc}", file=sys.stderr)
                return 1

    build_ico(png_path, ico_path)
    print(f"Generated {ico_path} ({ico_path.stat().st_size} bytes) with sizes {ICON_SIZES}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
