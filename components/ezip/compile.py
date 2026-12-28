#!/usr/bin/env python3
"""Compress an image or an animation into a C source and header for the build."""

import argparse
from pathlib import Path

from components.ezip.ezipc import files, stream
from components.ezip.ezipc.image import EzipError


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--format", choices=stream.FORMATS, default="auto")
    parser.add_argument("--window", type=int, default=2048)
    parser.add_argument("--block-rows", type=int, default=0)
    parser.add_argument("--effort", type=int, choices=(1, 2, 3), default=2)
    parser.add_argument("--clear-transparent", action="store_true")
    parser.add_argument("--threads", type=int)
    parser.add_argument("--sequence", metavar="NAME", help="the images are frames")
    parser.add_argument("--delay", type=int, default=0, help="of each frame, in milliseconds")
    parser.add_argument("--plays", type=int, default=0)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    parser.add_argument("images", nargs="+")
    args = parser.parse_args()
    options = dict(
        name=args.format,
        window=args.window,
        block_rows=args.block_rows,
        effort=args.effort,
        clear=args.clear_transparent,
        threads=args.threads,
    )
    try:
        if args.sequence:
            generated = files.generate_sequence(
                args.sequence, args.images, args.delay, args.plays, **options
            )
        elif len(args.images) == 1:
            generated = files.generate(args.images[0], **options)
        else:
            parser.error("several images need --sequence")
    except (EzipError, OSError) as error:
        raise SystemExit(f"{args.sequence or args.images[0]}: {error}") from None
    for path, text in zip((args.source, args.header), generated.texts.values(), strict=True):
        path.write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
