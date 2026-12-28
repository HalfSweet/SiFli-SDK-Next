"""The EZIP compressor: PNG and GIF files, lossless streams, animations, the limits of the chips and
sdk.py ezip."""

import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from components.ezip.ezipc import (  # noqa: E402
    animation,
    deflate,
    files,
    gif,
    image,
    optimize,
    stream,
)

BYTES = {name: layout.size for name, layout in image.LAYOUTS.items()}
ADAM7 = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2),
         (0, 1, 1, 2))  # fmt: skip


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def filter_line(kind, line, above, pixel):
    """A PNG filter in its plain form."""
    out = bytearray()
    for at, value in enumerate(line):
        a = line[at - pixel] if at >= pixel else 0
        b = above[at]
        c = above[at - pixel] if at >= pixel else 0
        near = min((abs(b - c), 0, a), (abs(a - c), 1, b), (abs(a + b - 2 * c), 2, c))[2]
        out.append((value - (0, a, b, (a + b) // 2, near)[kind]) & 255)
    return bytes(out)


def png(samples, depth, color, *, interlaced=False, extra=()):
    """Write samples of height x width x channels. The rows take turns with the filters."""
    height, width, channels = samples.shape
    raw, turn = b"", 0
    for x, y, dx, dy in ADAM7 if interlaced else ((0, 0, 1, 1),):
        part = samples[y::dy, x::dx]
        if not part.size:
            continue
        above = None
        for row in part.reshape(len(part), -1):
            if depth == 16:
                line = row.astype(">u2").tobytes()
            else:
                bits = (row[:, None] >> np.arange(depth)[::-1]) & 1
                line = np.packbits(bits.astype(np.uint8)).tobytes()
            above = above or bytes(len(line))
            kind = turn % 5
            raw += bytes([kind]) + filter_line(kind, line, above, max(depth * channels // 8, 1))
            above, turn = line, turn + 1
    header = struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, interlaced)
    body = b"".join(chunk(kind, data) for kind, data in extra)
    packed = zlib.compress(raw)
    half = len(packed) // 2
    return (
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + body
        + chunk(b"IDAT", packed[:half]) + chunk(b"IDAT", packed[half:]) + chunk(b"IEND", b"")
    )  # fmt: skip


def disc(size=48):
    """A shaded disc with a soft edge on a transparent ground."""
    y, x = np.mgrid[:size, :size] - (size - 1) / 2
    alpha = np.clip(size * 0.45 - np.hypot(x, y) + 0.5, 0, 1)
    out = np.zeros((size, size, 4), np.uint8)
    out[:, :, 0] = 200 - 40 * y // size
    out[:, :, 1] = 90 + 60 * x // size
    out[:, :, 2] = 60
    out[:, :, 3] = np.rint(alpha * 255)
    return out


def rng(seed=1):
    return np.random.default_rng(seed)


def indexed(width, height, colors, seed=1):
    """Random pixels of a few colors."""
    palette = rng(seed).integers(0, 256, (colors, 4), np.uint8)
    index = np.arange(width * height) % colors
    rng(seed + 1).shuffle(index)
    return palette[index.reshape(height, width)]


def lzw(data, first_bits):
    """GIF compression in blocks of up to 255 bytes."""
    clear = 1 << first_bits
    codes, bits, held, size, out = {}, first_bits + 1, clear, first_bits + 1, bytearray()

    def restart():
        codes.clear()
        codes.update({bytes([value]): value for value in range(clear)})
        return clear + 2, first_bits + 1

    following, bits = restart()
    text = b""
    for value in data:
        longer = text + bytes([value])
        if longer in codes:
            text = longer
            continue
        held |= codes[text] << size
        size += bits
        codes[longer] = following
        if following == 1 << bits:
            bits += 1
        following += 1
        text = longer[-1:]
        if following == 4096:
            held |= clear << size
            size += bits
            following, bits = restart()
        while size >= 8:
            out.append(held & 255)
            held, size = held >> 8, size - 8
    held |= codes[text] << size
    size += bits
    # The decoder adds one more entry for the last code.
    bits += following == 1 << bits and bits < 12
    held |= (clear + 1) << size
    size += bits
    out += held.to_bytes((size + 7) // 8, "little")
    blocks = [bytes(out[at : at + 255]) for at in range(0, len(out), 255)]
    return bytes([first_bits]) + b"".join(bytes([len(b)]) + b for b in blocks) + b"\0"


def gif_file(width, height, colors, frames, *, repeats=None):
    """Frames of (x, y, indices, delay, disposal, transparent index or None, interlaced)."""
    bits = max(2, int(len(colors) - 1).bit_length())
    table = np.zeros((1 << bits, 3), np.uint8)
    table[: len(colors)] = colors
    out = b"GIF89a" + struct.pack("<HHBBB", width, height, 0x80 | bits - 1, 0, 0) + table.tobytes()
    if repeats is not None:
        out += b"\x21\xff\x0bNETSCAPE2.0\x03\x01" + struct.pack("<H", repeats) + b"\0"
    for x, y, index, delay, disposal, hidden, interlaced in frames:
        flags = disposal << 2 | (hidden is not None)
        out += b"\x21\xf9\x04" + struct.pack("<BHB", flags, delay, hidden or 0) + b"\0"
        rows, columns = index.shape
        if interlaced:
            index = np.concatenate([index[0::8], index[4::8], index[2::4], index[1::2]])
        out += b"," + struct.pack("<HHHHB", x, y, columns, rows, 0x40 * interlaced)
        out += lzw(index.astype(np.uint8).tobytes(), bits)
    return out + b";"


def apng(width, height, frames, *, plays=0, still=None):
    """Frames of (x, y, RGBA pixels, delay, unit, disposal, blend)."""

    def data(pixels):
        rows = b"".join(b"\0" + row.tobytes() for row in pixels)
        return zlib.compress(rows)

    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    out += chunk(b"acTL", struct.pack(">II", len(frames), plays))
    number = 0
    if still is not None:
        out += chunk(b"IDAT", data(still))
    for x, y, pixels, delay, unit, disposal, blend in frames:
        rows, columns, _ = pixels.shape
        fields = (number, columns, rows, x, y, delay, unit, disposal, blend)
        out += chunk(b"fcTL", struct.pack(">IIIIIHHBB", *fields))
        number += 1
        if number == 1 and still is None:
            out += chunk(b"IDAT", data(pixels))
        else:
            out += chunk(b"fdAT", struct.pack(">I", number) + data(pixels))
            number += 1
    return out + chunk(b"IEND", b"")


def moving(width=24, height=16, frames=4):
    """A square that moves over a background."""
    pictures = []
    for number in range(frames):
        picture = np.zeros((height, width, 4), np.uint8)
        picture[:] = (30, 60, 90, 255)
        picture[4:9, 2 + 3 * number : 7 + 3 * number] = (250, 180, 40, 255)
        pictures.append(picture)
    return pictures


def replay(data):
    """What a player shows for each frame, and the delays."""
    frames, _ = animation.decode_animation(data)
    fields = stream.HEADER.unpack_from(data)
    pixel = len(frames[0].pixels) // (frames[0].width * frames[0].height)
    picture = np.zeros((fields[5], fields[4], pixel), np.uint8)
    shown = []
    for frame in frames:
        area = np.frombuffer(frame.pixels, np.uint8).reshape(frame.height, frame.width, pixel)
        picture[frame.y : frame.y + frame.height, frame.x : frame.x + frame.width] = area
        shown.append(picture.tobytes())
    return shown, [frame.delay for frame in frames]


class PngTest(unittest.TestCase):
    def test_all_types(self):
        for color, channels, depths in (
            (0, 1, (1, 2, 4, 8, 16)),
            (2, 3, (8, 16)),
            (4, 2, (8, 16)),
            (6, 4, (8, 16)),
        ):
            for depth in depths:
                for width, height in ((1, 1), (3, 5), (13, 9)):
                    for interlaced in (False, True):
                        with self.subTest(color=color, depth=depth, size=(width, height)):
                            samples = rng().integers(0, 1 << depth, (height, width, channels))
                            file = png(samples, depth, color, interlaced=interlaced)
                            wide = samples * 255 // ((1 << depth) - 1)
                            if depth == 16:
                                wide = samples >> 8
                            want = np.full((height, width, 4), 255)
                            want[:, :, :3] = wide[:, :, :3] if color & 2 else wide[:, :, :1]
                            if color & 4:
                                want[:, :, 3] = wide[:, :, -1]
                            np.testing.assert_array_equal(image.read_png(file), want)

    def test_palette_and_transparency(self):
        for depth in (1, 2, 4, 8):
            index = rng().integers(0, min(1 << depth, 200), (7, 11, 1))
            colors = rng().integers(0, 256, (int(index.max()) + 1, 4), np.uint8)
            colors[2:, 3] = 255
            file = png(index, depth, 3, extra=(
                (b"PLTE", colors[:, :3].tobytes()), (b"tRNS", colors[:2, 3].tobytes()),
            ))  # fmt: skip
            np.testing.assert_array_equal(image.read_png(file), colors[index[:, :, 0]])
        gray = np.array([[[3], [9], [3]]])
        file = png(gray, 4, 0, extra=((b"tRNS", struct.pack(">H", 3)),))
        self.assertEqual(image.read_png(file)[0, :, 3].tolist(), [0, 255, 0])

    def test_rejects_other_files(self):
        good = png(rng().integers(0, 256, (4, 4, 3)), 8, 2)
        index = png(np.full((2, 2, 1), 3), 8, 3, extra=((b"PLTE", bytes(9)),))
        damaged = bytearray(good)
        damaged[-20] ^= 1
        for file in (b"", b"GIF89a", good[:-13], good[:40], bytes(damaged), index):
            with self.assertRaises(image.EzipError):
                image.read_png(file)


class DeflateTest(unittest.TestCase):
    def test_code_lengths(self):
        fibonacci = [1, 1]
        while len(fibonacci) < 30:
            fibonacci.append(sum(fibonacci[-2:]))
        for counts in (fibonacci, [5, 0], [0, 0, 3], [1] * 19, rng().integers(0, 9, 286).tolist()):
            for limit in (9, 15):
                lengths = deflate.code_lengths(counts, limit)
                self.assertLessEqual(max(lengths), limit)
                self.assertEqual(sum(1 << (15 - n) for n in lengths if n), 1 << 15)
                self.assertTrue(all(n for n, count in zip(lengths, counts, strict=True) if count))
        # Every exchange of a limited code for a worse one costs more.
        self.assertEqual(deflate.code_lengths([1, 1, 2, 4, 8], 3), [3, 3, 3, 3, 1])

    def test_symbols_cover_the_format(self):
        self.assertEqual(deflate.LENGTH_BASE[[0, 8, 27, 28]].tolist(), [3, 11, 227, 258])
        self.assertEqual(deflate.LENGTH_SYMBOL[[3, 10, 11, 12, 257, 258]].tolist(),
                         [0, 7, 8, 8, 27, 28])  # fmt: skip
        self.assertEqual(deflate.DISTANCE_BASE[[0, 4, 21, 25, 26]].tolist(),
                         [1, 5, 1537, 6145, 8193])  # fmt: skip


class StreamTest(unittest.TestCase):
    def check(self, pixels, name, **options):
        """Encode and decode. A solid stream also passes zlib, an independent decoder."""
        encoded = stream.encode(pixels, name, effort=1, threads=1, **options)
        data = encoded.data
        want = image.convert(pixels, encoded.format, options.get("clear", False)).tobytes()
        self.assertEqual(stream.decode(data), want)
        fields = stream.HEADER.unpack_from(data)
        self.assertEqual(fields[0], len(data))
        self.assertEqual(fields[3:6], (options.get("window", 2048), pixels.shape[1], len(pixels)))
        if data[4] & 0xF0 == stream.SOLID:
            start = 16 + (4 * (data[13] or 256) if data[4] & 15 == stream.INDEXED else 0)
            inflater = zlib.decompressobj(-15)
            rows = inflater.decompress(data[start:])
            self.assertTrue(inflater.eof)
            self.assertEqual(struct.pack(">I", zlib.adler32(rows)), data[-4:])
        return encoded

    def test_formats(self):
        soft = disc(32)
        solid = soft.copy()
        solid[:, :, 3] = 255
        for name in image.LAYOUTS:
            for window, block_rows in ((2048, 0), (2048, 8), (8192, 0), (8192, 1)):
                with self.subTest(name=name, window=window, block_rows=block_rows):
                    pixels = solid if name in image.OPAQUE else soft
                    self.check(pixels, name, window=window, block_rows=block_rows)

    def test_sizes_and_noise(self):
        for width, height in ((1, 1), (1, 40), (300, 1), (2, 3), (700, 3)):
            for name in ("rgb565", "argb8888"):
                with self.subTest(size=(width, height), name=name):
                    noise = rng().integers(0, 256, (height, width, 4), np.uint8)
                    noise[:, :, 3] |= 255 if name == "rgb565" else 0
                    self.check(noise, name)
        # Matches of the greatest length and distance.
        line = rng().integers(0, 256, (1, 512, 4), np.uint8)
        self.assertLess(len(self.check(np.repeat(line, 20, 0), "argb8888").data), 2400)
        self.assertLess(len(self.check(np.zeros((200, 200, 4), np.uint8), "argb8888").data), 90)

    def test_palettes(self):
        depths = set()
        for colors in (1, 2, 4, 5, 16, 17, 100, 256):
            for width in (5, 8, 31):
                with self.subTest(colors=colors, width=width):
                    encoded = self.check(indexed(width, 40, colors), "argb8888")
                    if encoded.data[4] & 15 == stream.INDEXED:
                        depths.add(encoded.data[5])
        self.assertEqual(depths, {2, 4, 8})

    def test_filters_stay_within_the_chip_limits(self):
        everything = (0, 1, 2, 3, 4)
        for width, bits, window, want in (
            (768, 16, 2048, everything),
            (769, 16, 2048, (1,)),
            (769, 16, 8192, everything),
            (2047, 16, 8192, everything),
            (2048, 16, 8192, (1,)),
            (9, 4, 2048, everything),
            (8, 4, 2048, (0, 1)),
            (5, 2, 2048, everything),
            (6, 2, 2048, (0, 1)),
            (8, 8, 2048, everything),
        ):
            with self.subTest(width=width, bits=bits, window=window):
                self.assertEqual(stream.usable_filters(width, bits, window), want)

    def test_blocks(self):
        pixels = disc(40)
        encoded = self.check(pixels, "argb8565", block_rows=16)
        rows, count, *offsets = struct.unpack_from(">HH3I", encoded.data, 16)
        self.assertEqual((encoded.data[4], rows, count), (0x4C, 16, 3))
        self.assertTrue(all(offset % 4 == 0 for offset in offsets))
        # A single block needs no table of blocks.
        self.assertEqual(self.check(pixels, "argb8565", block_rows=64).data[4], 0x1C)

    def test_auto(self):
        soft, gray = disc(24), disc(24)
        gray[:, :, 1] = gray[:, :, 2] = gray[:, :, 0]
        opaque = [np.dstack([part[:, :, :3], np.full((24, 24), 255, np.uint8)]) for part in
                  (soft, gray)]  # fmt: skip
        noise = rng().integers(0, 256, (24, 24, 4), np.uint8)
        for pixels, formats in (
            (soft, {"argb8888"}),
            (gray, {"al88"}),
            (opaque[0], {"rgb888", "argb8888"}),
            (opaque[1], {"l8", "argb8888"}),
            (noise, {"argb8888"}),
        ):
            self.assertIn(self.check(pixels, "auto").format, formats)
        # The color of hidden pixels only stays if it is wanted.
        loud = soft.copy()
        loud[soft[:, :, 3] == 0, :3] = noise[soft[:, :, 3] == 0, :3]
        self.assertLess(
            len(self.check(loud, "auto", clear=True).data) * 1.3,
            len(self.check(loud, "auto").data),
        )

    def test_the_result_does_not_depend_on_the_host(self):
        pixels = disc(102)
        one, many = (
            stream.encode(pixels, "argb8888", effort=1, threads=threads).data for threads in (1, 4)
        )
        self.assertEqual(one, many)

    def test_smaller_than_zlib(self):
        """The header and the checksum take 20 bytes. zlib gets the best filter for all rows."""
        for name, limit in (("argb8565", 0.84), ("argb8888", 0.86), ("a8", 0.93)):
            with self.subTest(name=name):
                rows = image.convert(disc(), name)
                size = len(stream.encode(disc(), name, threads=1).data) - 20
                other = optimize.estimate(rows, BYTES[name], 0, 2048, range(5))
                self.assertLess(size, limit * other)

    def test_rejects(self):
        good = disc(8)
        for options in (
            {"name": "rgb565"},
            {"name": "l8"},
            {"block_rows": 3},
            {"block_rows": -1},
            {"window": 4096},
        ):
            with self.subTest(options=options), self.assertRaises(image.EzipError):
                stream.encode(good, **options)
        with self.assertRaises(image.EzipError):
            stream.encode(np.zeros((1, stream.MAX_SIDE + 1, 4), np.uint8))

    def test_damage_never_gives_other_pixels(self):
        pixels = disc(24)  # without a palette, which the checksum leaves out
        want = image.convert(pixels, "argb8565").tobytes()
        for block_rows in (0, 8):
            data = stream.encode(pixels, "argb8565", block_rows=block_rows, threads=1).data
            found = 0
            for at in range(len(data)):
                broken = bytearray(data)
                broken[at] ^= 0x10
                try:
                    self.assertEqual(stream.decode(bytes(broken)), want, at)
                except image.EzipError:
                    found += 1
            # The window and the bits between blocks change nothing.
            self.assertGreater(found, len(data) - 12)
            with self.assertRaises(image.EzipError):
                stream.decode(data[:-1])


class AnimationFileTest(unittest.TestCase):
    COLORS = [(0, 0, 0), (200, 30, 40), (10, 220, 90), (60, 70, 255)]

    def test_gif_codes(self):
        """Every code size, up to the full table and beyond it."""
        for bits in range(1, 9):
            with self.subTest(bits=bits):
                colors = rng(bits).integers(0, 256, (1 << bits, 3), np.uint8)
                index = rng(bits + 9).integers(0, 1 << bits, (90, 100), np.uint8)
                index[40:60] = 1  # a long run uses codes before their entry is complete
                for interlaced in (False, True):
                    frames = [(0, 0, index, 5, 0, None, interlaced)]
                    result = animation.read_animation(gif_file(100, 90, colors, frames))
                    np.testing.assert_array_equal(result.pictures[0][..., :3], colors[index])
                    self.assertTrue((result.pictures[0][..., 3] == 255).all())

    def test_gif_disposal_and_time(self):
        full, spot = np.full((4, 6), 1), np.array([[2, 0], [0, 3]])
        frames = [(0, 0, full, 7, 0, None, False)]
        frames += [(x, 1, spot, delay, x, 0, False) for x, delay in ((1, 0), (2, 1), (3, 2))]
        frames += [(0, 0, spot[:1, :1], 9, 0, None, False)]
        result = animation.read_animation(gif_file(6, 4, self.COLORS, frames, repeats=2))
        self.assertEqual((result.plays, result.delays), (3, [70, 100, 100, 20, 90]))
        index = [np.full((4, 6), 1) for _ in range(5)]
        for picture in index[1:]:  # disposal 1 keeps the spot
            picture[1, 1], picture[2, 2] = 2, 3
        index[2][1, 2], index[2][2, 3] = 2, 3
        for picture in index[3:]:  # disposal 2 clears the area
            picture[1:3, 2:4] = -1
        index[3][1, 3], index[3][2, 4] = 2, 3  # disposal 3 restores what was there
        index[4][0, 0] = 2
        for number, want in enumerate(index):
            with self.subTest(frame=number):
                colors = np.array([(*color, 255) for color in self.COLORS] + [(0, 0, 0, 0)])
                np.testing.assert_array_equal(result.pictures[number], colors[want])

    def test_gif_plays(self):
        frame = (0, 0, np.zeros((2, 2)), 5, 0, None, False)
        for repeats, plays in ((None, 1), (0, 0), (1, 2)):
            data = gif_file(2, 2, self.COLORS, [frame], repeats=repeats)
            self.assertEqual(animation.read_animation(data).plays, plays)

    def test_rejects_damaged_gif(self):
        index = np.arange(64).reshape(8, 8) % 4
        data = gif_file(8, 8, self.COLORS, [(0, 0, index, 5, 0, None, False)])
        self.assertEqual(len(gif.read_gif(data)[2]), 1)
        for size in range(6, len(data)):
            with self.subTest(size=size), self.assertRaises(image.EzipError):
                animation.read_animation(data[:size])
        with self.assertRaises(image.EzipError):  # a frame beyond the edge
            frames = [(1, 0, index, 5, 0, None, False)]
            animation.read_animation(gif_file(8, 8, self.COLORS, frames))
        with self.assertRaises(image.EzipError):
            animation.read_animation(gif_file(8, 8, self.COLORS, []))

    def test_png_frames(self):
        base = np.full((4, 6, 4), (100, 150, 200, 255), np.uint8)
        half = np.full((2, 2, 4), (200, 50, 0, 128), np.uint8)
        frames = [(0, 0, base, 1, 10, 0, 0), (1, 1, half, 1, 0, 0, 1), (2, 1, half, 30, 1000, 1, 0)]
        frames += [(3, 1, half, 3, 100, 2, 1), (0, 0, half[:1, :1], 1, 2, 0, 0)]
        for still in (None, np.zeros_like(base)):
            result = animation.read_animation(apng(6, 4, frames, plays=7, still=still))
            self.assertEqual((result.plays, result.delays), (7, [100, 10, 30, 30, 500]))
            want = [base.copy() for _ in range(5)]
            for picture in want[1:]:
                picture[1:3, 1:3] = (150, 99, 99, 255)
            want[2][1:3, 2:4] = half[0, 0]
            for picture in want[3:]:  # cleared after the frame
                picture[1:3, 2:4] = 0
            want[3][1:3, 3] = half[0, 0]
            want[3][1:3, 4] = want[1][1, 1]
            want[4][0, 0] = half[0, 0]
            for number in range(5):
                with self.subTest(frame=number, still=still is not None):
                    np.testing.assert_array_equal(result.pictures[number], want[number])

    def test_a_still_png_is_no_animation(self):
        self.assertIsNone(animation.read_animation(png(disc(8).astype(int), 8, 6)))


class AnimationTest(unittest.TestCase):
    def check(self, pictures, delays=None, name="auto", plays=0, threads=1, **options):
        """Encode and play. Each frame also passes zlib and holds one deflate block."""
        delays = delays or [40] * len(pictures)
        film = animation.Animation(pictures, delays, plays)
        encoded = animation.encode_animation(film, name, effort=1, threads=threads, **options)
        data = encoded.data
        shown, times = replay(data)
        want, times_wanted = [], []
        for picture, delay in zip(pictures, delays, strict=True):
            pixels = image.convert(picture, encoded.format, options.get("clear", False)).tobytes()
            if want and want[-1] == pixels:
                times_wanted[-1] += delay
            else:
                want.append(pixels)
                times_wanted.append(delay)
        self.assertEqual(shown, want)
        self.assertEqual(times, times_wanted)
        self.assertEqual(encoded.frames, len(want))
        self.assertEqual(animation.decode_animation(data)[1], plays)

        fields = stream.HEADER.unpack_from(data)
        self.assertEqual((fields[0], fields[1] & 0xF0), (len(data), animation.ANIMATED))
        table = 24 + (4 * (data[13] or 256) if data[4] & 15 == stream.INDEXED else 0)
        for offset in struct.unpack_from(f">{encoded.frames}I", data, table):
            self.assertEqual(offset % 4, 0)
            self.assertEqual(data[offset + 30] & 7, 0b101)  # the last block, dynamic codes
            size = struct.unpack_from(">I", data, offset + 26)[0]
            inflater = zlib.decompressobj(-15)
            rows = inflater.decompress(data[offset + 30 :][:size])
            self.assertTrue(inflater.eof and not inflater.unused_data)
            checksum = data[offset + 30 + size :][:4]
            self.assertEqual(struct.pack(">I", zlib.adler32(rows)), checksum)
        return encoded

    def test_formats(self):
        solid = moving()
        soft = [np.roll(disc(24), 2 * number, axis=1) for number in range(3)]
        for name in image.LAYOUTS:
            pictures = solid if name in ("rgb565", "rgb888", "l8") else soft
            if name in ("l8", "al88", "a8"):
                pictures = [picture.copy() for picture in pictures]
                for picture in pictures:
                    picture[..., :3] = picture[..., :1] * (name != "a8")
            with self.subTest(name=name):
                self.assertEqual(self.check(pictures, name=name).format, name)

    def test_only_the_changed_area(self):
        frames, _ = animation.decode_animation(self.check(moving()).data)
        areas = [(frame.x, frame.y, frame.width, frame.height) for frame in frames]
        self.assertEqual(areas, [(0, 0, 24, 16), (2, 4, 8, 5), (5, 4, 8, 5), (8, 4, 8, 5)])
        self.assertTrue(all((frame.dispose, frame.blend) == (0, 0) for frame in frames))

    def test_equal_pictures_become_one_frame(self):
        a, b = moving(frames=2)
        self.assertEqual(self.check([a, a, b, b, b, a], [10, 20, 30, 40, 50, 60]).frames, 3)
        # A delay has 16 bits. A frame of one pixel carries the rest.
        film = animation.Animation([a, a, b], [60000, 60000, 90000])
        data = animation.encode_animation(film, effort=1, threads=1).data
        frames, _ = animation.decode_animation(data)
        self.assertEqual([frame.delay for frame in frames], [60000, 60000, 65535])
        self.assertEqual((frames[1].width, frames[1].height), (1, 1))

    def test_random_changes(self):
        """More data than one deflate block holds by choice, and both windows."""
        noise = rng(4)
        for window, colors in ((2048, 200), (8192, 1000)):
            picture = np.full((40, 70, 4), 255, np.uint8)
            palette = noise.integers(0, 256, (colors, 3), np.uint8)
            pictures = []
            for _ in range(5):
                picture = picture.copy()
                x, y = int(noise.integers(0, 50)), int(noise.integers(0, 30))
                spot = picture[y : y + 25, x : x + 30, :3]
                spot[:] = palette[noise.integers(0, colors, spot.shape[:2])]
                pictures.append(picture)
            with self.subTest(window=window):
                encoded = self.check(pictures, window=window)
                self.assertEqual(struct.unpack_from(">H", encoded.data, 6)[0], window)

    def test_transparency_and_plays(self):
        pictures = [np.roll(disc(20), number, axis=0) for number in range(3)]
        self.check(pictures, plays=5)
        self.check(pictures, name="argb8565", clear=True)

    def test_processes_give_the_same_stream(self):
        self.assertEqual(self.check(moving()).data, self.check(moving(), threads=2).data)

    def test_rejects(self):
        a, b = moving(frames=2)
        encode = animation.encode_animation
        for pictures, delays, options in (
            ([], [], {}),
            ([a, b[:-1]], [1, 1], {}),
            ([a], [1], {"window": 4096}),
            ([disc(16)], [1], {"name": "rgb565"}),
        ):
            with self.assertRaises(image.EzipError):
                encode(animation.Animation(pictures, delays), threads=1, **options)
        data = self.check([a, b]).data
        for size in (0, 16, 40, len(data) - 1):
            with self.subTest(size=size), self.assertRaises(image.EzipError):
                animation.decode_animation(data[:size])
        with self.assertRaises(image.EzipError):
            stream.decode(data)


class FilesTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.icon = self.folder / "play.png"
        self.icon.write_bytes(png(disc(16).astype(int), 8, 6))

    def test_c_source(self):
        result = files.generate(self.icon, "argb8888", threads=1)
        source, header = result.texts["play.ezip.c"], result.texts["play.ezip.h"]
        size = len(result.image.data)
        self.assertIn(f"_Alignas(4) const uint8_t ezip_play[{size}] = {{", source)
        self.assertIn(f"extern const uint8_t ezip_play[{size}];", header)
        self.assertIn("16x16 pixels, decoded to argb8888", header)
        values = source.split("{", 1)[1].split("}")[0].replace("\n", " ").split(",")[:-1]
        self.assertEqual(bytes(int(value, 16) for value in values), result.image.data)

    def test_names(self):
        self.assertEqual(files.stem("icons/play_2.png"), "play_2")
        self.assertEqual(files.stem("run.gif"), "run")
        for name in ("2play.png", "a-b.png", "play.jpg", ".png", "play"):
            with self.subTest(name=name), self.assertRaises(image.EzipError):
                files.stem(name)

    def run_sdk(self, *args):
        return subprocess.run(
            [sys.executable, ROOT / "sdk.py", "ezip", *map(str, args)],
            cwd=self.folder, capture_output=True, text=True,
        )  # fmt: skip

    def test_command(self):
        result = self.run_sdk("play.png", "-o", "out", "--effort", "1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertRegex(result.stdout, r"play\.png: 16x16 argb8888, \d+ bytes")
        self.assertEqual(
            sorted(path.name for path in (self.folder / "out").iterdir()),
            ["play.ezip.c", "play.ezip.h"],
        )
        result = self.run_sdk("play.png", "--binary", "--format", "argb8565", "--soc", "sf32lb52x")
        self.assertEqual(result.returncode, 0, result.stderr)
        data = (self.folder / "play.ezip").read_bytes()
        self.assertEqual(data[6:8], struct.pack(">H", 8192))
        self.assertEqual(stream.decode(data), image.convert(disc(16), "argb8565").tobytes())

    def write_animation(self):
        index = np.zeros((3, 8, 8), int)
        for number in range(3):
            index[number, 2:5, number : number + 3] = 1
        frames = [(0, 0, picture, 6, 0, None, False) for picture in index]
        colors = [(0, 0, 90), (255, 200, 0)]
        (self.folder / "run.gif").write_bytes(gif_file(8, 8, colors, frames, repeats=0))
        paths = []
        for number, picture in enumerate(index):
            paths.append(self.folder / f"step{number}.png")
            paths[-1].write_bytes(png(np.array(colors)[picture], 8, 2))
        return paths

    def test_animations(self):
        paths = self.write_animation()
        run = files.generate(self.folder / "run.gif", "rgb888", threads=1)
        self.assertIn("8x8 pixels, 3 frames, decoded to rgb888", run.texts["run.ezip.h"])
        step = files.generate_sequence("step", paths, 60, name="rgb888", threads=1)
        self.assertIn("ezip_step[", step.texts["step.ezip.h"])
        self.assertEqual(run.image.data, step.image.data)
        for options in ({"base": "a-b"}, {"delay": 0}, {"delay": 65536}, {"block_rows": 16}):
            with self.subTest(options), self.assertRaises(image.EzipError):
                files.generate_sequence(
                    **{"base": "step", "paths": paths, "delay": 60, "threads": 1} | options
                )
        with self.assertRaises(image.EzipError):
            files.generate(self.folder / "run.gif", block_rows=16, threads=1)

    def test_animation_command(self):
        paths = self.write_animation()
        result = self.run_sdk("run.gif", "--binary", "--effort", "1")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertRegex(result.stdout, r"run\.gif: 8x8 \w+, 3 frames, \d+ bytes")
        options = ("--sequence", "step", "--delay", 60, "--plays", 4, "--binary", "--effort", "1")
        result = self.run_sdk(*[path.name for path in paths], *options)
        self.assertEqual(result.returncode, 0, result.stderr)
        run, step = ((self.folder / f"{name}.ezip").read_bytes() for name in ("run", "step"))
        self.assertEqual(replay(run), replay(step))
        self.assertEqual(animation.decode_animation(step)[1], 4)
        result = self.run_sdk("step0.png", "--sequence", "step")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--sequence and --delay belong together", result.stderr)

    def test_command_reports_errors(self):
        result = self.run_sdk("play.png", "--format", "rgb565")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("play.png: the image has transparent pixels", result.stderr)
        self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
