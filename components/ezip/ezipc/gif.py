"""GIF files, for animations."""

import struct

import numpy as np

from .image import EzipError, Part

BACKGROUND, PREVIOUS = 1, 2  # what a part leaves behind, as in PNG files


def _pixels(data, first_bits, count):
    """Undo LZW. The first `count` indices of an image."""
    if not 2 <= first_bits <= 8:
        raise EzipError("invalid GIF code size")
    clear, end = 1 << first_bits, (1 << first_bits) + 1
    roots = [bytes([value]) for value in range(clear)] + [b"", b""]
    table, bits, last, out = roots[:], first_bits + 1, b"", bytearray()
    held = size = 0
    for byte in data:
        held |= byte << size
        size += 8
        while size >= bits:
            code = held & ((1 << bits) - 1)
            held >>= bits
            size -= bits
            if code == clear:
                table, bits, last = roots[:], first_bits + 1, b""
                continue
            if code == end or len(out) >= count:
                return bytes(out[:count])
            if code < len(table):
                piece = table[code]
            elif code == len(table) and last:
                piece = last + last[:1]
            else:
                raise EzipError("damaged GIF file")
            out += piece
            if last and len(table) < 4096:
                table.append(last + piece[:1])
                if len(table) == 1 << bits and bits < 12:
                    bits += 1
            last = piece
    return bytes(out[:count])


class _Reader:
    def __init__(self, file):
        self.file, self.at = file, 0

    def take(self, size):
        self.at += size
        if self.at > len(self.file):
            raise EzipError("the GIF file ends early")
        return self.file[self.at - size : self.at]

    def fields(self, form):
        return struct.unpack(form, self.take(struct.calcsize(form)))

    def blocks(self):
        parts = []
        while size := self.take(1)[0]:
            parts.append(self.take(size))
        return parts

    def colors(self, flags):
        """RGBA colors. Missing ones are black."""
        table = np.zeros((256, 4), np.uint8)
        table[:, 3] = 255
        if flags & 0x80:
            count = 2 << (flags & 7)
            table[:count, :3] = np.frombuffer(self.take(3 * count), np.uint8).reshape(-1, 3)
        return table


def read_gif(file):
    """The size, the parts to draw and the number of plays, 0 for an endless animation."""
    if file[:6] not in (b"GIF87a", b"GIF89a"):
        raise EzipError("not a GIF file")
    reader = _Reader(file)
    reader.take(6)
    width, height, flags, _, _ = reader.fields("<HHBBB")
    shared = reader.colors(flags)
    parts, plays = [], 1
    delay, dispose, hidden = 0, 0, None
    while (kind := reader.take(1)) != b";":
        if kind == b"!":
            label, blocks = reader.take(1)[0], reader.blocks()
            if label == 0xF9 and blocks and len(blocks[0]) == 4:
                flags, delay, index = struct.unpack("<BHB", blocks[0])
                dispose = {2: BACKGROUND, 3: PREVIOUS}.get(flags >> 2 & 7, 0)
                hidden = index if flags & 1 else None
            elif label == 0xFF and len(blocks) > 1 and blocks[0] == b"NETSCAPE2.0":
                if len(blocks[1]) == 3 and blocks[1][0] == 1:
                    # The file counts the repetitions after the first play.
                    repeats = int.from_bytes(blocks[1][1:], "little")
                    plays = repeats + 1 if repeats else 0
        elif kind == b",":
            x, y, columns, rows, flags = reader.fields("<HHHHB")
            colors = reader.colors(flags) if flags & 0x80 else shared.copy()
            if hidden is not None:
                colors[hidden] = 0
            bits = reader.take(1)[0]
            data = _pixels(b"".join(reader.blocks()), bits, columns * rows)
            if len(data) != columns * rows or not data:
                raise EzipError("damaged GIF file")
            index = np.frombuffer(data, np.uint8).reshape(rows, columns)
            if flags & 0x40:
                lines = [
                    line for a, b in ((0, 8), (4, 8), (2, 4), (1, 2)) for line in range(a, rows, b)
                ]
                index = index[np.argsort(lines)]
            # Browsers slow down the frames that ask for no delay.
            parts.append(Part(x, y, colors[index], 10 * delay if delay > 1 else 100, dispose, True))
            delay, dispose, hidden = 0, 0, None
        else:
            raise EzipError("damaged GIF file")
    return width, height, parts, plays
