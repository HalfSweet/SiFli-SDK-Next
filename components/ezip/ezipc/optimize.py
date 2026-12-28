"""Search for the smallest coding of an image with a filter for each row."""

import zlib
from dataclasses import dataclass

import numpy as np

from .deflate import DISTANCE_BASE, DISTANCE_EXTRA, MAX_MATCH, best_code
from .parse import NEVER, TOPS, Costs, Matches, Section, Tokens, cheapest_path, split, useful

LOOK = MAX_MATCH - 1  # positions in front of a row whose matches can reach into it


@dataclass(frozen=True)
class Effort:
    starts: int  # sets of costs that begin a search for the filters
    filter_rounds: int  # for each of them
    parse_rounds: int  # to finish
    beam: int  # choices of filters to keep for each row


EFFORTS = {1: Effort(1, 1, 4, 1), 2: Effort(2, 3, 9, 3), 3: Effort(4, 5, 24, 8)}


@dataclass
class Coding:
    data: np.ndarray  # rows, with the filter bytes if `filtered`
    filtered: bool
    blocks: list  # Tokens
    counts: list  # of the symbols in each block
    bits: int
    matches: Matches  # in `data`


def filter_rows(rows, pixel, block_rows, kinds):
    """The image under each PNG filter, with the filter bytes. A block starts without a row above."""
    above = np.zeros_like(rows)
    above[1:] = rows[:-1]
    if block_rows:
        above[::block_rows] = 0
    left, corner = np.zeros_like(rows), np.zeros_like(rows)
    left[:, pixel:], corner[:, pixel:] = rows[:, :-pixel], above[:, :-pixel]
    a, b, c = (part.astype(np.int16) for part in (left, above, corner))
    to_a, to_b, to_c = abs(b - c), abs(a - c), abs(a + b - 2 * c)
    paeth = np.where((to_a <= to_b) & (to_a <= to_c), a, np.where(to_b <= to_c, b, c))
    predictions = (np.zeros_like(a), a, b, (a + b) // 2, paeth)
    images = []
    for kind in kinds:
        image = np.empty((rows.shape[0], rows.shape[1] + 1), np.uint8)
        image[:, 0] = kind
        image[:, 1:] = rows - predictions[kind].astype(np.uint8)
        images.append(image)
    return images


class Search:
    def __init__(self, rows, row, block_rows, window, threads):
        self.rows, self.row = rows, row
        self.size = rows * row
        self.segment = block_rows * row if block_rows else self.size
        self.shared = bool(block_rows)  # one code table for all blocks
        self.single = block_rows >= rows  # one deflate block, for a frame of an animation
        self.window, self.threads = window, threads

    def parse(self, data, filtered, rounds, sections=None, matches=None):
        """Parse the bytes again and again at the costs of the parse before."""
        matches = matches or Matches(data, self.segment, self.window, self.threads)
        sections = sections or [Section(0, self.size, Costs.guess(data))]
        best, worse = None, 0
        for number in range(rounds):
            blocks = cheapest_path(matches, sections, number >= 3)
            if self.shared:
                blocks = self._segments(blocks[0])
            elif number < 2 or number % 3 == 2:
                parts = zip(*((part.at, part.length, part.symbol) for part in blocks), strict=True)
                blocks = split(Tokens(*map(np.concatenate, parts)), data)
            counts = [block.counts(data) for block in blocks]
            bits, codes = self._price(counts)
            by_code = number >= 4 and number % 2 == 0
            sections = self.sections(blocks, counts, codes if by_code else None)
            if best is None or bits < best.bits:
                best, worse = Coding(data, filtered, blocks, counts, bits, matches), 0
            else:
                worse += 1
                if worse == 3:
                    break
        return best

    def _segments(self, tokens):
        borders = np.searchsorted(tokens.at, np.arange(0, self.size + self.segment, self.segment))
        return [tokens.part(a, b) for a, b in zip(borders, borders[1:], strict=False) if a < b]

    def _price(self, counts):
        if self.shared and not self.single:
            _, code = best_code(sum(counts), False)
            words = [(3 + code.body_bits(count) + 31) // 32 for count in counts]
            return code.table_bits + 32 * (sum(words) + len(words)), [code]
        found = [best_code(count, False) for count in counts]
        return sum(3 + bits for bits, _ in found), [code for _, code in found]

    def sections(self, blocks, counts, codes=None):
        """Costs by position, for another parse or for the choice of filters."""
        codes = codes or [None] * len(blocks)
        if self.shared:
            return [Section(0, self.size, Costs(sum(counts), codes[0]))]
        begins = [int(block.at[0]) for block in blocks]
        ends = [*begins[1:], self.size]
        return [
            Section(begin, end, Costs(count, code))
            for begin, end, count, code in zip(begins, ends, counts, codes, strict=True)
        ]

    def _longest(self, buffer, keep, valid):
        """The longest match of each row byte by distance symbol and trial, and the length of the
        match at the first byte by trial and falling distance. `valid` bytes in front count."""
        window, row = self.window, self.row
        trials = len(buffer)
        symbols = int(np.searchsorted(DISTANCE_BASE, window, side="right"))
        # Columns hold the distances from the window down to 1.
        borders = [window + 1 - int(DISTANCE_BASE[n + 1]) for n in range(symbols)]
        # numpy has vector code for operations on whole arrays into another one, not in place.
        runs, spare = np.zeros((2, trials, window), np.uint8)
        most = np.full((trials, window), 254, np.uint8)
        same = np.empty((trials, window), bool)
        longest = np.zeros((symbols, trials, row), np.uint8)
        for at in range(row - 1, -1, -1):
            reach = min(valid + at, window)
            if not reach:
                break
            here, skip = keep + at, window - reach
            near, other, equal = runs[:, skip:], spare[:, skip:], same[:, skip:]
            np.equal(buffer[:, here - reach : here], buffer[:, here : here + 1], out=equal)
            np.minimum(near, most[:, skip:], out=other)
            np.add(other, 1, out=near)
            np.multiply(near, equal.view(np.uint8), out=other)
            runs, spare = spare, runs
            first = int(np.searchsorted(DISTANCE_BASE, reach, side="right"))
            starts = [max(borders[n] - skip, 0) for n in range(first - 1, -1, -1)]
            longest[first - 1 :: -1, :, at] = np.maximum.reduceat(other, starts, axis=1).T
        return longest, runs

    def _behind(self, tails, valid):
        """How many bytes up to LOOK in front of the row match those at each distance, by state."""
        behind = []
        for tail in tails:
            back = tail[::-1]
            other = np.lib.stride_tricks.sliding_window_view(back, LOOK)[1 : self.window + 1]
            differs = np.ones((self.window, LOOK + 1), bool)
            np.not_equal(other, back[:LOOK], out=differs[:, :LOOK])
            room = valid - np.arange(1, self.window + 1)
            behind.append(np.clip(np.minimum(differs.argmax(axis=1), room), 0, None))
        return np.stack(behind)

    def _enter(self, starts, state, runs, behind, costs):
        """The least cost to enter the row at each of its positions, by trial.

        Takes the longest and the cheapest of the matches that begin up to LOOK bytes in front.
        `runs` holds how far a match at the first byte goes, by trial and falling distance.
        """
        total = np.full((len(state), LOOK + 1 + self.row), NEVER)
        total[:, : LOOK + 1] = starts[state]
        ahead = runs[:, ::-1]
        reach = behind[state]
        trial, index = np.nonzero((ahead != 0) & (reach != 0))
        if not len(trial):
            return total
        price = np.repeat(costs.distance, 1 << DISTANCE_EXTRA)[index]
        ahead, reach = ahead[trial, index].astype(np.int64), reach[trial, index]
        low = (1 << 32) - 1
        for longest in (True, False):
            key = ahead << 32 | (low - price) if longest else (low - price) << 32 | ahead
            # A match serves all positions that it reaches back to.
            table = np.zeros((len(state), LOOK + 1), np.int64)
            np.maximum.at(table, (trial, reach), key)
            table = np.maximum.accumulate(table[:, ::-1], axis=1)[:, ::-1]
            table[:, 0] = 0
            owner, back = np.nonzero(table)
            high, rest = table[owner, back] >> 32, table[owner, back] & low
            most, cost = (high, low - rest) if longest else (rest, low - high)
            most = np.minimum(most + back, MAX_MATCH)
            lengths = np.minimum(most[:, None], TOPS)
            edge, top = np.nonzero(lengths > back[:, None])
            length, owner, back = lengths[edge, top], owner[edge], back[edge]
            value = total[owner, LOOK - back] + cost[edge] + costs.length[length]
            np.minimum.at(total, (owner, LOOK - back + length), value)
        return total

    def pick_filters(self, images, sections, beam):
        """Choose the filter of each row, at the costs of coding it after the rows before."""
        keep = self.window + LOOK
        tails = np.zeros((1, keep), np.uint8)
        starts, bases, chosen = [[NEVER] * LOOK + [0]], [0], [[]]
        section = 0
        for row in range(self.rows):
            at = row * self.row
            valid = min(at % self.segment, keep)
            while section + 1 < len(sections) and sections[section].end <= at + self.row // 2:
                section += 1
            costs = sections[section].costs
            lines = np.stack([image[row] for image in images])
            trials = [(state, kind) for state in range(len(tails)) for kind in range(len(images))]
            buffer = np.concatenate(
                [np.repeat(tails, len(images), axis=0), np.tile(lines, (len(tails), 1))], axis=1
            )
            longest, runs = self._longest(buffer, keep, valid)
            state_of = np.array([state for state, _ in trials])
            entry = self._enter(
                np.array(starts), state_of, runs, self._behind(tails, valid), costs
            ).tolist()
            where, length, _, price = useful(longest.reshape(len(longest), -1), costs, every=False)
            first = np.searchsorted(where, np.arange(len(trials) * self.row + 1)).tolist()
            length, price = length.tolist(), price.tolist()
            literals = costs.literal[lines].tolist()

            results = []
            for number, (state, kind) in enumerate(trials):
                total = entry[number]
                edge = first[number * self.row]
                stops = first[number * self.row + 1 : (number + 1) * self.row + 1]
                position = LOOK
                for literal, stop in zip(literals[kind], stops, strict=True):
                    base = total[position]
                    if base + literal < total[position + 1]:
                        total[position + 1] = base + literal
                    while edge < stop:
                        value, target = base + price[edge], position + length[edge]
                        if value < total[target]:
                            total[target] = value
                        edge += 1
                    position += 1
                results.append((bases[state] + total[-1], number, total))

            results.sort(key=lambda result: result[:2])
            kept, new = [], ([], [], [])
            for _, number, total in results:
                tail = buffer[number, -keep:]
                # Of two states with the same bytes in reach, the cheaper one wins.
                if any(np.array_equal(tail, other) for other in kept):
                    continue
                kept.append(tail)
                state, kind = trials[number]
                last = total[-LOOK - 1 :]
                least = min(last)
                new[0].append([min(value - least, NEVER) for value in last])
                new[1].append(bases[state] + least)
                new[2].append([*chosen[state], kind])
                if len(kept) == beam:
                    break
            tails, (starts, bases, chosen) = np.stack(kept), new
        return np.concatenate([images[kind][row] for row, kind in enumerate(chosen[0])])


def estimate(rows, pixel, block_rows, window, kinds):
    """About the size in bytes, by zlib with one filter for the whole image."""
    images = [rows, *filter_rows(rows, pixel, block_rows, kinds)]
    sizes = []
    for image in images:
        coder = zlib.compressobj(9, zlib.DEFLATED, -(window.bit_length() - 1), 9)
        sizes.append(len(coder.compress(image.tobytes()) + coder.flush()))
    return min(sizes)


def _begin(search, data, filtered):
    return search.parse(data, filtered, 3)


def _refine(search, images, best, blend, effort):
    """Choose the filters again and again at the costs of the coding before."""
    if best:
        sections = search.sections(best.blocks, best.counts)
    else:
        sections = [Section(0, search.size, Costs(blend))]
    for number in range(effort.filter_rounds):
        data = search.pick_filters(images, sections, effort.beam)
        if best and np.array_equal(data, best.data):
            break
        coding = search.parse(data, True, 4, sections if number else None)
        small = best and coding.bits >= best.bits - best.bits // 4096
        if best is None or coding.bits < best.bits:
            best = coding
        if small:
            break
        sections = search.sections(best.blocks, best.counts)
    return best


def _finish(search, coding, rounds):
    sections = search.sections(coding.blocks, coding.counts)
    return search.parse(coding.data, coding.filtered, rounds, sections, coding.matches)


def compress(rows, pixel, block_rows, window, kinds, effort, threads, run=map, plain=True):
    """Code the rows of an image. Each takes one of the PNG filters `kinds`, or none has one if
    `plain` allows it."""
    count, size = rows.shape
    bare = Search(count, size, block_rows, window, threads)
    search = Search(count, size + 1, block_rows, window, threads)
    images = filter_rows(rows, pixel, block_rows, kinds)
    work = [(bare, rows.ravel(), False)] if plain else []
    work += [(search, image.ravel(), True) for image in images]
    codings = list(run(_begin, *zip(*work, strict=True)))
    singles = [coding for coding in codings if coding.filtered]

    if len(images) > 1:
        # Begin with the costs of all codings together, which prefer no filter, and with those of
        # the best ones.
        blend = sum(sum(coding.counts) for coding in singles)
        singles.sort(key=lambda coding: coding.bits)
        starts = [None, *singles][: effort.starts]
        work = [(search, images, start, blend, effort) for start in starts]
        codings += run(_refine, *zip(*work, strict=True))

    codings.sort(key=lambda coding: coding.bits)
    work = [
        (search if coding.filtered else bare, coding, effort.parse_rounds) for coding in codings[:2]
    ]
    codings += run(_finish, *zip(*work, strict=True))
    return min(codings, key=lambda coding: coding.bits)
