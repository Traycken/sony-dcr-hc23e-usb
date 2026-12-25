#!/usr/bin/env python3
"""Convert the Sony proprietary USB frame stream to a regular H.264 MP4."""

from __future__ import annotations

import argparse
import io
import subprocess
import sys
from pathlib import Path

from PIL import Image


FRAME_MARKER = b"\xff" * 6


def jpeg_header(width: int, height: int, quality: int) -> bytes:
    sample = Image.new("RGB", (width, height))
    encoded = io.BytesIO()
    sample.save(
        encoded,
        "JPEG",
        quality=quality,
        subsampling=1,
        optimize=False,
        progressive=False,
    )
    data = encoded.getvalue()
    sos = data.index(b"\xff\xda")
    sos_length = int.from_bytes(data[sos + 2 : sos + 4], "big")
    return data[: sos + 2 + sos_length]


def sony_frames(path: Path):
    """Yield complete Sony frames without loading a cassette-sized file in RAM."""
    pending = bytearray()
    started = False
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            pending.extend(chunk)
            while True:
                marker = pending.find(FRAME_MARKER, len(FRAME_MARKER) if started else 0)
                if marker < 0:
                    break
                if started:
                    yield bytes(pending[:marker])
                del pending[:marker]
                started = True
        if started and len(pending) > 12:
            yield bytes(pending)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--fps", default="25")
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=288)
    parser.add_argument("--display-height", type=int, default=480)
    parser.add_argument("--jpeg-quality", type=int, default=70)
    parser.add_argument("--audio", type=Path)
    args = parser.parse_args()

    if not args.input.is_file():
        parser.error(f"capture introuvable: {args.input}")
    args.output.parent.mkdir(parents=True, exist_ok=True)

    command = [
        "ffmpeg",
        "-y",
        "-hide_banner",
        "-loglevel",
        "warning",
        "-f",
        "mjpeg",
        "-framerate",
        args.fps,
        "-i",
        "pipe:0",
    ]
    if args.audio:
        if not args.audio.is_file():
            parser.error(f"audio introuvable: {args.audio}")
        command += ["-i", str(args.audio)]
    command += [
        "-vf",
        ("hqdn3d=1.0:0.8:2.0:1.5,"
         f"scale={args.width}:{args.display_height}:flags=lanczos,"
         "curves=all='0/0 0.31/0.06 0.70/0.92 1/1',"
         "colorbalance=gs=-0.06:gm=-0.03:gh=-0.02,"
         "eq=saturation=1.18,unsharp=5:5:0.30:5:5:0.0,setsar=1"),
        "-c:v",
        "libx264",
        "-preset",
        "medium",
        "-crf",
        "18",
        "-pix_fmt",
        "yuv420p",
    ]
    if args.audio:
        command += ["-c:a", "aac", "-b:a", "128k", "-shortest"]
    command += [
        "-movflags",
        "+faststart",
        "-color_range",
        "tv",
        "-colorspace",
        "bt470bg",
        "-color_primaries",
        "bt470bg",
        "-color_trc",
        "bt709",
        "-x264-params",
        "colorprim=bt470bg:transfer=bt709:colormatrix=bt470bg:fullrange=off",
        str(args.output),
    ]
    header = jpeg_header(args.width, args.height, args.jpeg_quality)
    count = 0
    process = subprocess.Popen(command, stdin=subprocess.PIPE)
    try:
        assert process.stdin is not None
        for frame in sony_frames(args.input):
            if len(frame) <= 12:
                continue
            scan = frame[8:].replace(b"\xff", b"\xff\x00")
            process.stdin.write(header + scan + b"\xff\xd9")
            count += 1
        process.stdin.close()
        return_code = process.wait()
    except (BrokenPipeError, KeyboardInterrupt):
        process.kill()
        process.wait()
        return 1

    if return_code != 0:
        print("La conversion FFmpeg a échoué.", file=sys.stderr)
        return return_code
    print(f"MP4 créé: {args.output} ({count} images)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
