"""Deflate blocks with dynamic codes (RFC 1951)."""

import heapq
from dataclasses import dataclass

import numpy as np

MAX_MATCH = 258
END = 256  # the literal symbol that ends a block; the length symbols follow
LITERALS = 286
DISTANCES = 26  # up to 8192 bytes

LENGTH_EXTRA = np.array([0] * 8 + [n // 4 - 1 for n in range(8, 28)] + [0])
LENGTH_BASE = np.array([3, *(3 + np.cumsum(1 << LENGTH_EXTRA[:27])), 258])
LENGTH_SYMBOL = np.searchsorted(LENGTH_BASE, np.arange(259), side="right") - 1
DISTANCE_EXTRA = np.array([0] * 4 + [n // 2 - 1 for n in range(4, DISTANCES)])
DISTANCE_BASE = np.array([1, *(1 + np.cumsum(1 << DISTANCE_EXTRA))])
EXTRA = np.concatenate([np.zeros(END + 1, int), LENGTH_EXTRA, DISTANCE_EXTRA])

TABLE_ORDER = (16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15)
TABLE_EXTRA = [0] * 16 + [2, 3, 7]


def code_lengths(counts, limit):
    """Optimal code lengths of at most `limit` bits. At least two symbols get a code."""
    used = [(count, symbol) for symbol, count in enumerate(counts) if count]
    spare = (symbol for symbol, count in enumerate(counts) if not count)
    while len(used) < 2:
        used.append((0, next(spare)))
    used.sort()
    lengths = [0] * len(counts)

    # A plain Huffman code is optimal if it keeps the limit.
    parent = {}
    heap = [(count, index) for index, (count, _) in enumerate(used)]
    node = len(used)
    while len(heap) > 1:
        first = heapq.heappop(heap)
        second = heap[0]
        parent[first[1]] = parent[second[1]] = node
        heapq.heapreplace(heap, (first[0] + second[0], node))
        node += 1
    depth = {node - 1: 0}
    for index in range(node - 2, -1, -1):
        depth[index] = depth[parent[index]] + 1
    if max(depth[index] for index in range(len(used))) <= limit:
        for index, (_, symbol) in enumerate(used):
            lengths[symbol] = depth[index]
        return lengths

    # Package-merge. Each level notes which of its items are single symbols.
    levels, packages = [], []
    for _ in range(limit):
        merged = sorted([(count, 0) for count, _ in used] + [(count, 1) for count in packages])
        levels.append([kind == 0 for _, kind in merged])
        packages = [a[0] + b[0] for a, b in zip(merged[::2], merged[1::2], strict=False)]
    take = 2 * len(used) - 2
    for level in reversed(levels):
        single = sum(level[:take])
        for _, symbol in used[:single]:
            lengths[symbol] += 1
        take = 2 * (take - single)
    return lengths


def canonical(lengths):
    """The codes in the order in which they are written, from the low bit on."""
    codes, code = [0] * len(lengths), 0
    for length in range(1, 16):
        for symbol, value in enumerate(lengths):
            if value == length:
                codes[symbol] = int(f"{code:0{length}b}"[::-1], 2)
                code += 1
        code <<= 1
    return codes


def _describe(lengths, costs):
    """The cheapest code length symbols for a table, as pairs of a symbol and its extra bits."""
    size = len(lengths)
    runs = [1] * size
    for at in range(size - 2, -1, -1):
        if lengths[at] == lengths[at + 1]:
            runs[at] = runs[at + 1] + 1
    best = [0] + [1 << 30] * size
    choice = [None] * (size + 1)
    for at, length in enumerate(lengths):
        options = [(length, 1, 1)]
        if length == 0:
            options += [(17, 3, 10), (18, 11, 138)]
        if at and lengths[at - 1] == length:
            options.append((16, 3, 6))
        for symbol, least, most in options:
            cost = best[at] + costs[symbol]
            for count in range(min(most, runs[at]), least - 1, -1):
                if cost < best[at + count]:
                    best[at + count] = cost
                    choice[at + count] = (symbol, count - least, count)
    items, at = [], size
    while at:
        symbol, extra, count = choice[at]
        items.append((symbol, extra))
        at -= count
    return items[::-1]


@dataclass
class Code:
    """Code lengths and the table that describes them."""

    literal: list
    distance: list
    items: list  # of the table
    lengths: list  # of the codes for those items
    stored: int  # leading entries of TABLE_ORDER
    table_bits: int

    def body_bits(self, counts):
        return int(counts @ (np.array(self.literal + self.distance) + EXTRA))


def make_code(literal, distance, rounds):
    literals = max((n for n, length in enumerate(literal) if length), default=0) + 1
    distances = max((n for n, length in enumerate(distance) if length), default=0) + 1
    literals = max(literals, END + 1)
    lengths = literal[:literals] + distance[:distances]
    costs, best = [4 + extra for extra in TABLE_EXTRA], None
    for _ in range(rounds):
        items = _describe(lengths, costs)
        counts = [0] * 19
        for symbol, _ in items:
            counts[symbol] += 1
        sizes = code_lengths(counts, 7)
        stored = max(4, max(n + 1 for n, symbol in enumerate(TABLE_ORDER) if sizes[symbol]))
        costs = [(size or 7) + extra for size, extra in zip(sizes, TABLE_EXTRA, strict=True)]
        bits = 14 + 3 * stored + sum(n * cost for n, cost in zip(counts, costs, strict=True))
        if best and bits >= best.table_bits:
            break
        best = Code(literal, distance, items, sizes, stored, bits)
    return best


def _smooth(counts, eighths):
    """Give neighbours with similar counts one count, for runs of equal code lengths."""
    result, at = list(counts), 0
    while at < len(counts):
        end, least, most = at + 1, counts[at], counts[at]
        while end < len(counts) and counts[at] and counts[end]:
            least, most = min(least, counts[end]), max(most, counts[end])
            if most * 8 > least * (8 + eighths) + 8:
                break
            end += 1
        mean = (sum(counts[at:end]) + (end - at) // 2) // (end - at)
        result[at:end] = [mean] * (end - at)
        at = end
    return result


def best_code(counts, thorough):
    """The code with the fewest bits for the table and the symbols together."""
    literal, distance = counts[:LITERALS].tolist(), counts[LITERALS:].tolist()
    best = None
    for spread in (0, 4, 8, 14, 24) if thorough else (0, 4):
        smooth = _smooth(literal, spread)
        for limit in (15, 12, 10, 9) if thorough else (15,):
            sizes = code_lengths(smooth, limit)
            for other in {0, spread} if thorough else (0,):
                code = make_code(
                    sizes, code_lengths(_smooth(distance, other), limit), 6 if thorough else 2
                )
                bits = code.table_bits + code.body_bits(counts)
                if best is None or bits < best[0]:
                    best = bits, code
    return best


class BitWriter:
    """Collects bits from the low end of each byte on."""

    def __init__(self, data=b""):
        self.data = bytearray(data)
        self._held = self._count = 0

    def write(self, value, bits):
        self._held |= value << self._count
        self._count += bits
        if self._count >= 64:
            size = self._count // 8
            self.data += (self._held & ((1 << 8 * size) - 1)).to_bytes(size, "little")
            self._held >>= 8 * size
            self._count -= 8 * size

    def align(self, multiple=1):
        self.data += self._held.to_bytes((self._count + 7) // 8, "little")
        self._held = self._count = 0
        self.data += bytes(-len(self.data) % multiple)

    def table(self, code):
        lengths = code.literal, code.distance
        literals, distances = (max(n for n, x in enumerate(part) if x) + 1 for part in lengths)
        self.write(max(literals, END + 1) - 257, 5)
        self.write(distances - 1, 5)
        self.write(code.stored - 4, 4)
        for symbol in TABLE_ORDER[: code.stored]:
            self.write(code.lengths[symbol], 3)
        codes = canonical(code.lengths)
        for symbol, extra in code.items:
            self.write(codes[symbol], code.lengths[symbol])
            self.write(extra, TABLE_EXTRA[symbol])

    def body(self, code, tokens):
        """Write (length, distance) for each match and (0, byte) for each literal."""
        literals, distances = canonical(code.literal), canonical(code.distance)
        length_of, near = LENGTH_SYMBOL.tolist(), DISTANCE_BASE.tolist()
        distance_of = (
            np.searchsorted(DISTANCE_BASE, np.arange(near[-1]), side="right") - 1
        ).tolist()
        for length, value in tokens:
            if not length:
                self.write(literals[value], code.literal[value])
                continue
            symbol = length_of[length]
            self.write(literals[END + 1 + symbol], code.literal[END + 1 + symbol])
            self.write(length - int(LENGTH_BASE[symbol]), int(LENGTH_EXTRA[symbol]))
            symbol = distance_of[value]
            self.write(distances[symbol], code.distance[symbol])
            self.write(value - near[symbol], int(DISTANCE_EXTRA[symbol]))
        self.write(literals[END], code.literal[END])
