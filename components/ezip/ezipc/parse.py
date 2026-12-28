"""Matches within the window and the cheapest way to code bytes with them.

Costs count 1/64 bit as integers, so every host finds the same stream.
"""

from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass

import numpy as np

from .deflate import (
    DISTANCE_BASE,
    DISTANCES,
    END,
    EXTRA,
    LENGTH_BASE,
    LENGTH_SYMBOL,
    LITERALS,
    MAX_MATCH,
)

BIT = 64
NEVER = 1 << 60
# The longest length of each symbol. Those in front of it cost as much.
TOPS = [*(LENGTH_BASE[1:28] - 1).tolist(), 257, MAX_MATCH]


def log2(values):
    """log2 of positive integers below 2**31 in 1/64 bit, by squaring a Q31 mantissa."""
    values = np.asarray(values, np.uint64)
    whole = np.frexp(values.astype(np.float64))[1].astype(np.uint64) - np.uint64(1)
    mantissa = values << (np.uint64(31) - whole)
    result = whole.astype(np.int64) * BIT
    for bit in (32, 16, 8, 4, 2, 1):
        mantissa = (mantissa * mantissa) >> np.uint64(31)
        carry = mantissa >> np.uint64(32) != 0
        mantissa = np.where(carry, mantissa >> np.uint64(1), mantissa)
        result += np.where(carry, bit, 0)
    return result


def _entropy(counts):
    """Bits of each symbol. One that did not occur costs as much as half an occurrence."""
    total = np.maximum(2 * counts.sum(-1, keepdims=True), 2)
    return np.maximum(log2(total) - log2(np.maximum(2 * counts, 1)), BIT)


def symbol_costs(counts):
    return np.concatenate(
        [_entropy(counts[..., :LITERALS]), _entropy(counts[..., LITERALS:])], axis=-1
    )


class Costs:
    """The cost of each literal, match length and distance symbol, extra bits included."""

    def __init__(self, counts, code=None):
        costs = symbol_costs(counts)
        if code:
            lengths = np.array(code.literal + code.distance)
            costs = np.where(lengths != 0, BIT * lengths, costs)
        self.literal = costs[:END]
        costs = costs + BIT * EXTRA
        self.length = np.full(MAX_MATCH + 1, NEVER)
        self.length[3:] = costs[END + 1 + LENGTH_SYMBOL[3:]]
        self.distance = costs[LITERALS:]

    @classmethod
    def guess(cls, data):
        """Costs for bytes that no parse has seen yet."""
        counts = np.ones(LITERALS + DISTANCES, np.int64)
        counts[:END] = np.bincount(data, minlength=END)
        counts[END:LITERALS] = len(data) // 64 + 1
        return cls(counts)


class Matches:
    """The longest match at every position for each distance symbol.

    A match stays inside its segment of `segment` bytes.
    """

    def __init__(self, data, segment, window, threads):
        self.data = data
        self.bytes = data.tobytes()
        size = len(data)
        inside = np.arange(size) % segment if segment < size else None
        symbols = int(np.searchsorted(DISTANCE_BASE, window, side="right"))

        def longest(symbol):
            best = np.zeros(size, np.uint16)
            for distance in range(
                DISTANCE_BASE[symbol], min(DISTANCE_BASE[symbol + 1], window + 1, size)
            ):
                same = data[distance:] == data[:-distance]
                if inside is not None:
                    same &= inside[distance:] >= distance
                at = np.flatnonzero(same[:-2] & same[1:-1] & same[2:])
                if len(at):
                    ends = np.append(np.flatnonzero(~same), size - distance)
                    if len(ends) < len(at) // 8:  # few long runs
                        ends = np.repeat(ends, np.diff(np.searchsorted(at, ends), prepend=0))
                    else:
                        ends = ends[np.searchsorted(ends, at)]
                    run = np.minimum(ends - at, MAX_MATCH)
                    at += distance
                    best[at] = np.maximum(best[at], run)
            return best

        with ThreadPoolExecutor(threads) as pool:
            # The far symbols take longest, so they begin.
            found = list(pool.map(longest, range(symbols - 1, -1, -1)))
        self.longest = np.stack(found[::-1])

    def distance(self, position, symbol, length):
        """The nearest distance of a symbol with a match of this length."""
        near, end = int(DISTANCE_BASE[symbol]), int(DISTANCE_BASE[symbol + 1])
        found = self.bytes.rfind(
            self.bytes[position : position + length],
            max(position - end + 1, 0),
            position - near + length,
        )
        return position - found


def useful(longest, costs, every):
    """The matches that a cheapest path can take, for lengths by distance symbol and position.

    Gives positions, lengths, distance symbols and costs. A match only counts if it is longer
    than every match with a cheaper distance. `every` adds shorter copies of it, down to there.
    """
    distance = costs.distance[: len(longest)]
    order = np.argsort(distance, kind="stable")
    parts = []
    before = np.full(longest.shape[1], 2)
    for symbol in order:
        lengths = longest[symbol].astype(np.int64)
        at = np.flatnonzero(lengths > before)
        if not len(at):
            continue
        most, least = lengths[at], before[at]
        parts.append((at, most, symbol))
        if every:
            for top in TOPS:
                cut = at[(most > top) & (least < top)]
                if len(cut):
                    parts.append((cut, np.full(len(cut), top), symbol))
        before[at] = most
    if not parts:
        return (np.zeros(0, np.int64),) * 4
    at = np.concatenate([part[0] for part in parts])
    length = np.concatenate([part[1] for part in parts])
    symbol = np.concatenate([np.full(len(part[0]), part[2]) for part in parts])
    order = np.argsort(at, kind="stable")
    at, length, symbol = at[order], length[order], symbol[order]
    return at, length, symbol, costs.length[length] + distance[symbol]


@dataclass
class Section:
    """Bytes [begin, end) at one set of costs."""

    begin: int
    end: int
    costs: Costs


@dataclass
class Tokens:
    """Positions of literals and matches in order, with length and distance symbol 0 for literals."""

    at: np.ndarray
    length: np.ndarray
    symbol: np.ndarray

    def part(self, begin, end):
        return Tokens(self.at[begin:end], self.length[begin:end], self.symbol[begin:end])

    def symbols(self, data):
        """The literal symbol of each token and the distance symbol of each match."""
        match = self.length != 0
        literal = np.where(match, END + 1 + LENGTH_SYMBOL[self.length], data[self.at])
        return literal, LITERALS + self.symbol[match], np.flatnonzero(match)

    def counts(self, data):
        literal, distance, _ = self.symbols(data)
        counts = np.bincount(literal, minlength=LITERALS + DISTANCES)
        counts += np.bincount(distance, minlength=LITERALS + DISTANCES)
        counts[END] = 1
        return counts


def cheapest_path(matches, sections, every):
    """The cheapest tokens for each section. The borders move to where they cost least."""
    size = len(matches.data)
    slack = [
        1024 + min(a.end - a.begin, b.end - b.begin) // 2
        for a, b in zip(sections, sections[1:], strict=False)
    ]
    after, after_begin, layers = [0], size, []
    for index in range(len(sections) - 1, -1, -1):
        section = sections[index]
        begin = max(section.begin - slack[index - 1], 0) if index else 0
        begin = min(begin, after_begin)
        end = min(section.end + slack[index], size) if index < len(slack) else size
        end = max(end, after_begin)
        span = end - begin
        room = np.minimum(np.arange(span, 0, -1), MAX_MATCH)
        at, length, symbol, cost = useful(
            np.minimum(matches.longest[:, begin:end], room), section.costs, every
        )
        first = np.searchsorted(at, np.arange(span + 1)).tolist()
        literal = section.costs.literal[matches.data[begin:end]].tolist()
        reach, price = length.tolist(), cost.tolist()
        # Cost from each position to the end of all bytes, and the token there: the index of a
        # match, -1 for a literal or -2 where the next section begins.
        total, choice = [NEVER] * (span + 1), [-2] * (span + 1)
        shift = begin - after_begin
        total[span] = after[span + shift]
        stop = first[span]
        for position in range(span - 1, -1, -1):
            best, pick = literal[position] + total[position + 1], -1
            start = first[position]
            for edge in range(start, stop):
                value = price[edge] + total[position + reach[edge]]
                if value < best:
                    best, pick = value, edge
            stop = start
            if position + shift >= 0 and after[position + shift] <= best and layers:
                best, pick = after[position + shift], -2
            total[position], choice[position] = best, pick
        layers.append((begin, choice, reach, symbol.tolist()))
        after, after_begin = total, begin

    paths, position = [], 0
    for begin, choice, reach, symbol in reversed(layers):
        at, lengths, symbols = [], [], []
        while (pick := choice[position - begin]) != -2:
            at.append(position)
            lengths.append(reach[pick] if pick >= 0 else 0)
            symbols.append(symbol[pick] if pick >= 0 else 0)
            position += reach[pick] if pick >= 0 else 1
        if at:
            paths.append(Tokens(*(np.array(part) for part in (at, lengths, symbols))))
    return paths


def split(tokens, data):
    """Cut tokens into blocks where another code pays off, by joining small pieces."""
    count = len(tokens.at)
    unit = max(48, count // 384)
    literal, distance, match = tokens.symbols(data)
    pieces = -(-count // unit)
    width = LITERALS + DISTANCES
    counts = np.bincount(np.arange(count) // unit * width + literal, minlength=pieces * width)
    counts += np.bincount(match // unit * width + distance, minlength=pieces * width)
    counts = list(counts.reshape(pieces, width))
    ends = [min((index + 1) * unit, count) for index in range(pieces)]

    def bits(rows):
        """About the size of a block: entropy and the runs in its code table."""
        rows = np.array(rows)
        rows[:, END] = 1
        costs = symbol_costs(rows)
        lengths = np.where(rows != 0, (costs + BIT // 2) // BIT, 0)
        changes = np.diff(lengths, axis=1, prepend=0) != 0
        table = 224 * (changes & (lengths != 0)).sum(1) + 77 * (~changes & (lengths != 0)).sum(1)
        return (rows * costs).sum(1) + table + 448 * (changes & (lengths == 0)).sum(1) + 45 * BIT

    alone = bits(counts).tolist()
    joined = (
        bits([a + b for a, b in zip(counts, counts[1:], strict=False)]).tolist()
        if pieces > 1
        else []
    )
    while joined:
        saved = [a + b - c for a, b, c in zip(alone, alone[1:], joined, strict=False)]
        best = max(range(len(saved)), key=saved.__getitem__)
        if saved[best] < 0:
            break
        counts[best] = counts[best] + counts.pop(best + 1)
        alone[best] = joined.pop(best)
        alone.pop(best + 1)
        ends.pop(best)
        pairs = [index for index in (best - 1, best) if 0 <= index < len(counts) - 1]
        if pairs:
            new = bits([counts[index] + counts[index + 1] for index in pairs]).tolist()
            for index, value in zip(pairs, new, strict=True):
                joined[index] = value
    return [tokens.part(a, b) for a, b in zip([0, *ends], ends, strict=False)]
