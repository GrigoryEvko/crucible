"""How a program passes the arguments of one call to a wrapped model: by position, by name, and with constants.

A replay takes tensors by position.  A program can write model(x), but a library writes
model(input_ids=x, attention_mask=None, use_cache=True).  So a call has two parts here:
its tensors, in the order of the call, and its form, which is the rest.

    positions   the count of the positional arguments
    names       the names of the keywords, in the order of the call, because a forward
                can read this order from **kwargs
    slots       for each argument a constant, or the mark of a tensor

A forward can branch on each constant and on the presence of each name.  So the session
gives each form a replay of its own, as if it were another model that takes tensors by
position (CrucibleNative.enable_region_replay).  The calls of one form then never touch the
plan of another one, and a call of positional tensors alone does not come here.

The constants
    None, a bool, an int, a float, a short text, short bytes, a dtype, a device, a layout, a
    memory format, a member of an enum, and a short tuple or torch.Size of these.  A key tells
    each one from all others by its exact class and its bits (_key_of), so 1, 1.0 and True
    are three constants, and 0.0 is another one than -0.0.  A member of an enum counts by its
    identity, and the pins of the plan hold its state.  An object of any other class makes the
    call eager, also one of a class that derives from these, such as a named tuple, because it
    can hold more than its value.  So does a tensor of a subclass.  No key and no compare runs
    code of the program.

    The forward of a form gets the constants of the call that began the form.  They are equal
    to the ones of each later call, but they can be other objects.

The life of a form
    A form begins when its key comes again after a call with no form.  So a program that
    counts its steps in an argument begins none.  A model keeps at most MOST_FORMS forms.  A
    further one takes the place of the form that is unused for the longest time, at most
    MOST_FORMS times.

The pause
    A search, a verify and a record cost more than the search saves when no replay answers.
    So after MISSES_TO_PAUSE calls in a row that no replay answered, for any reason, the
    calls with the same names run eagerly with no search.  The first pause has
    MISSES_BETWEEN_PAUSES calls, and each one after it has two times as many, up to
    MOST_SKIPPED.  So a pause is no longer than the calls before it that ran without a replay.
    MISSES_BETWEEN_PAUSES calls between two pauses ask again, which is enough for a plan.  A
    call that a plan answers starts the count again.

    A call with an object, such as a cache or a list, has no form, so no plan can answer it.
    The calls with an object in a place that held one before have a pause of their own beside
    the one of their names.  A decode gives the same names in each step, first with None for its
    cache and then with the cache.  The first step can replay, and it does not end the pause of
    the other ones.
"""

from __future__ import annotations

import enum
import struct
from collections.abc import Callable, Mapping
from typing import Any

import torch

# The most forms of the calls of one model, the most forms that take the place of another one, and the most keys that wait
# for their second call.
MOST_FORMS = 16
# The most items of a tuple, the deepest tuple, and the most characters or bytes of a text in a constant.
MOST_ITEMS, MOST_DEPTH, MOST_TEXT = 16, 2, 1024
# The calls in a row with no answer before the first pause, the ones between two pauses, and the most calls of one pause.
# A form needs seven calls up to its first replay: one that waits, two for the region, one for the plan, two follows and
# the replay.
MISSES_TO_PAUSE, MISSES_BETWEEN_PAUSES, MOST_SKIPPED = 32, 8, 4096
# The mark of a tensor in the slots and in the keys of a form.
_TENSOR = object()
# The ids of the classes whose objects a key can hold as they are.  A set of the classes would ask a metaclass of the
# program for a hash.
_KINDS_BY_VALUE = frozenset(map(id, (type(None), bool, torch.dtype, torch.device, torch.layout, torch.memory_format)))
# The ids of the classes whose objects count with the names for a pause and never as an object (Pause.for_call).  A text
# or a number without a key is one of them.
_PLAIN_KINDS = _KINDS_BY_VALUE | frozenset(map(id, (torch.Tensor, torch.nn.Parameter, int, float, str, bytes)))
# The ints that fit a word.
_LEAST_INT, _END_OF_INTS = -1 << 63, 1 << 63


def _key_of(value: Any, depth: int = 0) -> Any:
    """What tells an argument from each other one: the mark of a tensor, a key of a constant, or None for an argument that
    is neither.  Two constants have equal keys exactly when no code can tell them apart but by their identity.  Linear in
    the items of a tuple, whose count has a bound."""
    kind = type(value)
    if kind is torch.Tensor or kind is torch.nn.Parameter:
        return _TENSOR
    if id(kind) in _KINDS_BY_VALUE:
        return kind, value
    if kind is int:
        return (kind, value) if _LEAST_INT <= value < _END_OF_INTS else None
    if kind is str or kind is bytes:
        return (kind, value) if len(value) <= MOST_TEXT else None
    if kind is float:
        return kind, struct.pack("d", value)
    if kind is tuple or kind is torch.Size:
        if len(value) > MOST_ITEMS or depth == MOST_DEPTH:
            return None
        keys = tuple(_key_of(item, depth + 1) for item in value)
        return None if None in keys or _TENSOR in keys else (kind, keys)
    # The form holds the member, so no other object takes the id.
    return (enum.Enum, id(value)) if issubclass(kind, enum.Enum) else None


def _is_object(value: Any) -> bool:
    """True for an argument that counts as an object for a pause: one that no form takes, but no text and no number.  Only
    a tuple, a size and a member of an enum can be a constant or not, so most objects need no key (_key_of)."""
    kind = type(value)
    if id(kind) in _PLAIN_KINDS:
        return False
    return not (kind is tuple or kind is torch.Size or issubclass(kind, enum.Enum)) or _key_of(value) is None


class CallForm:
    """The form of the calls that differ only in their tensors.

    Attributes:
        positions: The count of the positional arguments
        names: The names of the keywords, in the order of the call
        slots: For each argument a constant, or the mark of a tensor
        turn: The place of the last search that found the form among all searches, for the choice of the oldest one
        answer: The function that answers the calls of the form from their tensors, or None before the first one
        entry: The entry of the replay of the form in the session (SessionForward), which lives as long as the form
        has_ended: The cell of True after the end of the replay of the form
        pause: The pause of the names, which each form with these names shares
    """

    __slots__ = ("positions", "names", "slots", "turn", "answer", "entry", "has_ended", "pause")

    def __init__(self, positions: int, names: tuple[str, ...], slots: tuple[Any, ...]) -> None:
        """Keep the parts, with no replay yet."""
        self.positions, self.names, self.slots, self.turn = positions, names, slots, 0
        self.pause = Pause(names)
        self.answer: Callable[..., Any] | None = None
        self.entry: Any = None
        self.has_ended: list[bool] = [False]

    def take_tensors(self, args: tuple[Any, ...], kwargs: Mapping[str, Any]) -> tuple[torch.Tensor, ...] | None:
        """The tensors of a call with the names of this form whose constants are the same objects, else None.  Linear in
        the arguments."""
        if len(args) != self.positions:
            return None
        tensors = []
        # Both have one item for each position and each name.
        for value, slot in zip((*args, *kwargs.values()), self.slots):
            if slot is not _TENSOR:
                if slot is not value:
                    return None
            elif type(value) is torch.Tensor or type(value) is torch.nn.Parameter:
                tensors.append(value)
            else:
                return None
        return tuple(tensors)

    def constants(self) -> tuple[Any, ...]:
        """The constants, whose state the pins of a plan hold."""
        return tuple(slot for slot in self.slots if slot is not _TENSOR)

    def bind(self, forward: Callable[..., Any]) -> Callable[..., Any]:
        """A function of the tensors alone that calls a forward with this form."""

        def run(*tensors: Any) -> Any:
            """Put each constant and each name into its place, and call the forward."""
            rest = iter(tensors)
            values = [next(rest) if slot is _TENSOR else slot for slot in self.slots]
            return forward(*values[:self.positions], **dict(zip(self.names, values[self.positions:])))

        return run


class Pause:
    """The calls with one set of names that no replay answered.

    Attributes:
        names: The names of the keywords of the calls
        misses: The calls in a row that no replay answered, without the ones of a pause
        to_skip: The calls to come that run with no search
        of_objects: The pause of the calls with an object in one of places, or None before the first such call
        places: The positions and the names of the arguments that held an object
    """

    __slots__ = ("names", "misses", "to_skip", "of_objects", "places")

    def __init__(self, names: tuple[str, ...]) -> None:
        """Start with no call."""
        self.names = names
        self.misses = self.to_skip = 0
        self.of_objects: Pause | None = None
        self.places: tuple[int | str, ...] = ()

    def for_call(self, args: tuple[Any, ...], kwargs: Mapping[str, Any]) -> "Pause":
        """The pause that counts a call with these names: the one of the objects when it gives one, or this one.  Linear
        in the places."""
        for place in self.places:
            value = kwargs[place] if type(place) is str else args[place] if place < len(args) else None
            if _is_object(value):
                return self.of_objects or self
        return self

    def for_object(self, place: int | str) -> "Pause":
        """The pause of the calls with an object, for a call that gives one in a place."""
        if place not in self.places:
            self.places += (place,)
        if self.of_objects is None:
            self.of_objects = Pause(self.names)
        return self.of_objects

    def note_miss(self) -> int:
        """Count a call that no replay answered.  After many of them a pause begins, and each one is longer.

        Returns:
            The calls of the pause that begins, 0 with none
        """
        self.misses += 1
        pauses, rest = divmod(self.misses - MISSES_TO_PAUSE, MISSES_BETWEEN_PAUSES)
        if pauses < 0 or rest != 0:
            return 0
        self.to_skip = min(MISSES_BETWEEN_PAUSES << min(pauses, 16), MOST_SKIPPED)
        return self.to_skip


class CallForms:
    """The forms of the calls of one model.

    A call asks in four steps.  The names whose pause began last send most calls of a model
    with no replay away at once (running).  Most other calls have the form of the call before,
    with the same constants (usual).  Then another pause sends a call away with no search
    (pauses).  The rest pays the search (find_call).  The wrap takes the first three steps
    itself, because a call that no replay answers must cost what it costs with no form.

    Attributes:
        running: One cell with the pause of the names whose calls began a pause last, or None (_run_first).  A call with
            no name can also be one of plain tensors, so it never stands there
        usual: The form of the last call that has one, or None.  A pause begins with None here, so it comes first
        pauses: The pause of each set of names
        is_waiting: True when the last search found no form for a key that can begin one, and no row of such searches
            stands before it.  So the first call of a form is no reason for a line in the log
    """

    __slots__ = ("running", "usual", "pauses", "is_waiting", "_forms", "_waiting", "_turn", "_places_to_take", "_end",
                 "_counts")

    def __init__(self, end: Callable[[CallForm], None], counts: dict[str, int]) -> None:
        """Start with no form.

        Args:
            end: Ends the replay of a form whose place another one takes
            counts: The eager calls of the session for each reason.  A pause adds all its calls at its start
        """
        self.running: list[Pause | None] = [None]
        self.usual: CallForm | None = None
        self.pauses: dict[tuple[str, ...], Pause] = {}
        self.is_waiting = False
        self._end, self._counts = end, counts
        self._forms: dict[tuple[Any, ...], CallForm] = {}
        # The keys that came one time, the oldest one first.
        self._waiting: dict[tuple[Any, ...], None] = {}
        self._turn = 0
        self._places_to_take = MOST_FORMS

    def find_call(self, names: tuple[str, ...], args: tuple[Any, ...],
                  kwargs: Mapping[str, Any]) -> tuple[CallForm, tuple[torch.Tensor, ...]] | None:
        """The form of a call and its tensors, or None for a call that runs eagerly.  names holds the names of the
        keywords.  Linear in the arguments."""
        values = (*args, *kwargs.values())
        keys = tuple(map(_key_of, values))
        is_known = None not in keys
        form = self._find_form((len(args), names, keys), values) if is_known else None
        of_names = self.pauses.get(names)
        if of_names is None:
            if len(self.pauses) >= MOST_FORMS:
                self.pauses.clear()
            of_names = self.pauses[names] = Pause(names)
        pause = of_names
        if not is_known:
            place = keys.index(None)
            if _is_object(values[place]):
                pause = of_names.for_object(place if place < len(args) else names[place - len(args)])
        if form is None:
            if self._note_miss(pause) > 0:
                self._run_first(of_names)
            self.is_waiting = is_known and pause.misses <= MOST_FORMS
            return None
        self._turn += 1
        form.turn, form.pause = self._turn, pause
        return form, tuple(value for value, key in zip(values, keys) if key is _TENSOR)

    def note_unanswered(self, form: CallForm) -> None:
        """Count a call of a form that no plan answered, and begin a pause of its names after many of them in a row.

        The reason is no matter: the forward reads a clock, each call has another
        shape, or autocast is on.  The replay has a pace of its own for its next try,
        and that pace counts the calls of the pause too (leave_out).
        """
        calls = self._note_miss(form.pause)
        if calls > 0:
            self.usual = None
            self._run_first(form.pause)
            if form.entry is not None:
                form.entry.leave_out(calls)

    def _note_miss(self, pause: Pause) -> int:
        """Count a call with no answer, and count and return the calls of the pause that it begins, 0 with none."""
        calls = pause.note_miss()
        if calls > 0:
            self._counts["pause"] = self._counts.get("pause", 0) + calls
        return calls

    def _run_first(self, of_names: Pause) -> None:
        """Ask the pause of some names before the usual form (running), after a pause of them began.  When the usual form
        has the names too, it can answer some of these calls, so it comes first."""
        if of_names.names:
            has_usual = self.usual is not None and self.usual.names == of_names.names
            self.running[0] = None if has_usual else of_names

    def _find_form(self, key: tuple[int, tuple[str, ...], tuple[Any, ...]], values: tuple[Any, ...]) -> CallForm | None:
        """The form with a key: the count of the positional arguments, the names, and the key of each argument.  A key that
        comes for the second time begins one, and one that comes for the first time waits."""
        form = self._forms.get(key)
        if form is not None:
            return form
        if key not in self._waiting:
            if len(self._waiting) >= MOST_FORMS:
                del self._waiting[next(iter(self._waiting))]
            self._waiting[key] = None
            return None
        if len(self._forms) >= MOST_FORMS:
            if self._places_to_take == 0:
                return None
            self._places_to_take -= 1
            self._end(self._forms.pop(min(self._forms, key=lambda held: self._forms[held].turn)))
        del self._waiting[key]
        positions, names, keys = key
        slots = tuple(_TENSOR if kind is _TENSOR else value for value, kind in zip(values, keys))
        form = self._forms[key] = CallForm(positions, names, slots)
        return form
