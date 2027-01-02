"""The draws of a random program: each choice of its writer, in their order, as a list that can run again.

A writer asks a Draws object for each choice, as it asks random.Random.  With a source, the object makes the same
choices as random.Random and keeps them.  With a list, the same writer writes the same program again.  A changed list
gives a different program, and each list gives a whole one: a choice past the end of the list is the first one, and a
number that is too large for its row of items counts as the last item.  So the shrinker of the frame changes the list,
and it knows nothing of the program.
"""

import random
from collections.abc import Iterator, Sequence

Draw = int | float
# The least share, and the most.  A writer compares a share with a bound, so the two take each side of it.
LEAST_SHARE = 0.0
MOST_SHARE = 1.0 - 2.0**-53


class Draws:
    """The choices of one program."""

    def __init__(self, source: random.Random | None = None, given: Sequence[Draw] = ()) -> None:
        """Take the choices from `source`, or from the list `given` when there is no source."""
        self._source = source
        self._given = tuple(given)
        self._made: list[Draw] = []

    @property
    def made(self) -> tuple[Draw, ...]:
        """The choices up to now."""
        return tuple(self._made)

    def _next(self, without_list: Draw) -> Draw:
        """Return the next draw of the list, or `without_list` after its end."""
        return self._given[len(self._made)] if len(self._made) < len(self._given) else without_list

    def _below(self, bound: int) -> int:
        """Return a number from 0 to `bound` - 1."""
        # The choice of random.Random out of a range takes the same bits as its choice out of a list of this length.
        value = self._source.choice(range(bound)) if self._source is not None else min(int(self._next(0)), bound - 1)
        self._made.append(value)
        return value

    def choice[Item](self, items: Sequence[Item]) -> Item:
        """Return one of the items."""
        return items[self._below(len(items))]

    def randint(self, least: int, most: int) -> int:
        """Return a number from `least` to `most`."""
        return least + self._below(most - least + 1)

    def random(self) -> float:
        """Return a share from 0 to less than 1."""
        value = self._source.random() if self._source is not None else min(float(self._next(LEAST_SHARE)), MOST_SHARE)
        self._made.append(value)
        return value


def shorter_lists(draws: tuple[Draw, ...], first: int = 0) -> Iterator[tuple[Draw, ...]]:
    """Give each list that leaves out one run of `draws` from the place `first` on.

    The lengths of the runs are the powers of two, the longest first, and two runs of one length overlap by half.
    """
    length = 1 << max(0, (len(draws) - first).bit_length() - 1)
    while length > 0:
        for start in range(first, len(draws) - length + 1, max(1, length // 2)):
            yield draws[:start] + draws[start + length :]
        length //= 2


def smaller_lists(draws: Sequence[Draw]) -> Iterator[tuple[Draw, ...]]:
    """Give each list that leaves out one run of `draws`, lowers one draw, or does both.

    A writer often draws the count of its steps first.  So a step in the middle goes only when the count falls by one
    and the draws of the step go at the same time.  Complexity: the square of the length of the list for each length of
    a run, and each list is a copy.
    """
    whole = tuple(draws)
    yield from shorter_lists(whole)
    for place, value in enumerate(whole):
        lower = (LEAST_SHARE, MOST_SHARE) if isinstance(value, float) else (0, value // 2, value - 1)
        for other in dict.fromkeys(lower):
            if other != value and other >= 0:
                yield (*whole[:place], other, *whole[place + 1 :])
        if isinstance(value, int) and value > 0:
            yield from shorter_lists((*whole[:place], value - 1, *whole[place + 1 :]), place + 1)
