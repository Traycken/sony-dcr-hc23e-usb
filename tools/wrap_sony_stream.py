#!/usr/bin/env python3
"""Split Sony USB frames and restore their omitted baseline-JPEG headers."""

from __future__ import annotations

import argparse
import io
from pathlib import Path

from PIL import Image


FRAME_MARKER = b"\xff" * 6


def jpeg_header(width: int, height: int) -> bytes:
    sample = Image.new("RGB", (width, height))
    encoded = io.BytesIO()
    sample.save(encoded, "JPEG", quality=50, subsampling=1, optimize=False,
                progressive=False)
    data = encoded.getvalue()
    sos = data.index(b"\xff\xda")
    sos_length = int.from_bytes(data[sos + 2:sos + 4], "big")
    return data[:sos + 2 + sos_length]


def split_frames(data: bytes) -> list[bytes]:
    offsets: list[int] = []
    cursor = 0
    while True:
        offset = data.find(FRAME_MARKER, cursor)
        if offset < 0:
            break
        offsets.append(offset)
        cursor = offset + len(FRAME_MARKER)
    return [data[start:end] for start, end in zip(offsets, offsets[1:] + [len(data)])]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("--limit", type=int, default=0)
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=288)
    args = parser.parse_args()

    frames = split_frames(args.input.read_bytes())
    if args.limit > 0:
        frames = frames[:args.limit]
    args.output_dir.mkdir(parents=True, exist_ok=True)
    header = jpeg_header(args.width, args.height)
    written = 0
    for index, frame in enumerate(frames):
        if len(frame) <= 12:
            continue
        # Bytes 0..5 are the Sony frame sentinel; bytes 6..7 carry timing/status.
        # Sony's decoder consumes a raw bitstream. A regular JPEG decoder needs
        # byte stuffing so entropy byte FF cannot be mistaken for a marker.
        scan = frame[8:].replace(b"\xff", b"\xff\x00")
        (args.output_dir / f"frame-{index:05d}.jpg").write_bytes(
            header + scan + b"\xff\xd9"
        )
        written += 1
    print(f"{written} frame(s) written")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
