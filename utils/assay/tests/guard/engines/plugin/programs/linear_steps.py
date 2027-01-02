"""Random programs with linear values: each path must consume each value one time.

Families
    A family is one class of a linear value: how a body gets the first one, how code uses it by a reference, and each way
    to consume it (FAMILIES).  A family with `make` can build more values.

Steps
    A program is a tree of steps.  A step uses a value, lends it to a callee, consumes it, moves it to a new name, brings
    it through an Option, a closure or a callee, or gives a name a new value.  A step of a session sends or receives the
    next message.  A path, a loop and an early return hold more steps.  Each condition is one call of coin(), so each
    path of the text is a path of the program.

Model
    The model walks the tree with the states of each name on all paths: live, or gone after a consume.  These steps are a
    fault:
      * a use or a consume of a name that can be gone
      * the end of the scope of a name that can be live, also at an early return
      * a new value for a name that can be live
    The states of one name do not depend on the ones of a different name, and the conditions are independent.  So a fault
    in the model is a fault on a real path, and the model is exact.

Run
    fixy::Linear and the handle of a session have an oracle in a test build, which ends the process at these faults.
    coin() reads the bits of a number, and the program runs for each number less than RUN_PATHS.  So the run goes through
    each path with at most RUN_COINS conditions.  A family with no `report` has no such oracle, and its programs do not
    run.
"""

import random
from collections import Counter
from collections.abc import Collection, Iterator, Sequence
from dataclasses import dataclass, field, replace

from assay.tests.guard.engines.plugin.programs import draws, frame

LIVE, GONE = "live", "gone"
States = dict[str, frozenset[str]]
# The known gap of the plugin.
FREE_GAP = "a second consume of a session handle at the end of its protocol"
RUN_COINS = 12
RUN_PATHS = 1 << RUN_COINS
# The programs of each family from which the share of the gate takes its own.
SHARE_DRAWS = 1000
# The errors that tell a fault of a linear value: the kinds of the rule must-consume, and a use after the move of a
# closure or of a temporary, which the rule view-escape tells.
REFUSALS = (
    "quarantine: unconsumed",
    "quarantine: double-consume",
    "quarantine: use-after-consume",
    "quarantine: assign-over-live",
    "quarantine: option-unconsumed",
    "this use reads",
    "has no member named",
)

# The kinds of a step.
USE, CONSUME, MOVE = "use", "consume", "move"
# A new value for a name that stands, and one with a name of its own.
REFILL, OPEN = "new value", "new name"
# A message of a session is a move to the next place, and a wrong step is a message that the place does not have.
MESSAGE, WRONG = "message", "wrong step"
PATH, LOOP = "path", "loop"
# The ways out of a loop or of the body.  The block of such a step runs on the path that leaves.
RETURN, BREAK, CONTINUE = "early return", "break", "continue"
LEAVES = {RETURN: "return;", BREAK: "break;", CONTINUE: "continue;"}
# The forms of a path and of a loop.  A switch takes a break for itself, so a path with a break to a loop is an if.  The
# first case of the form FALL goes on into the second one.  Only a break or a return leaves an endless loop.
IF, SWITCH, FALL = "if", "switch", "fallthrough"
WHILE, FOR, DO, ENDLESS = "while", "for", "do", "endless"
# The condition of a way out, and the one of the last way out of an endless loop.  A run that has no more bits leaves it.
MAYBE, NOT_MAYBE = "coin()", "!coin()"


@dataclass(frozen=True)
class View:
    """One reader of a program, which tells the faults that it sees.

    `hidden` holds the kinds of the steps on a value that is gone that the reader does not tell.  With sees_free=False
    the reader follows no value that owes no consume.
    """

    hidden: tuple[str, ...] = ()
    sees_free: bool = True


# The model sees each fault.  The rule must-consume follows only a class with a linear mark, and a class whose values owe
# no consume has none.
MODEL, RULE = View(), View(sees_free=False)


@dataclass(frozen=True)
class Family:
    """One class of a linear value.

    `make` is the expression of a new value, and the first value has the name v0.  A class with no such expression gives
    its first value by `parameter`, the parameter of the body.  VALUE stands for a name in `uses` and `consumes`.

    With is_session=True the value is the handle of a random protocol, which PROTOCOL in `make` names.  Its class tells
    the place in the protocol, and each message gives a handle at the next place.  With has_wrong_steps=True a program
    can also take a step that the place does not have, which the types must refuse.  The plugin reads no body of a file
    with such an error, so a program of this family has no condition and no other fault.

    With can_refill=False each value has a type of its own, so no name takes a second one.  `report` is the text of each
    report of the oracle of the class, and `hidden` holds the steps on a value that is gone that it does not report.
    """

    name: str
    make: str = ""
    parameter: str = ""
    uses: tuple[str, ...] = ("look(VALUE);", "lend(VALUE);")
    consumes: tuple[str, ...] = ()
    can_refill: bool = True
    report: str = ""
    hidden: tuple[str, ...] = (MOVE,)
    is_session: bool = False
    has_wrong_steps: bool = False


@dataclass(frozen=True)
class Step:
    """One step of a program.

    `kind` is the name of the step, `names` holds the values that it touches, and `text` is its line, the form of a path
    or of a loop, or the condition of a way out.  A step with blocks holds the steps of its paths.
    """

    kind: str
    names: tuple[str, ...] = ()
    text: str = ""
    blocks: tuple[tuple[Step, ...], ...] = ()


PRELUDE = """// Random programs with linear values.
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace cc = ::fixy::concurrent;
namespace fl = ::foundation::linear;
namespace perm = ::foundation::permissions;
namespace s = ::fixy::session;
using u32 = std::uint32_t;

// The bits that the conditions of one run take.
static u32 coins = 0;
[[gnu::noipa]] bool coin() noexcept {
    bool const is_on = (coins & 1U) != 0U;
    coins >>= 1U;
    return is_on;
}

struct Token final {
    u32 number = 3U;
};
using Value = ::fixy::Linear<Token>;
[[nodiscard]] Value make() noexcept { return ::fixy::mint_linear<Token>(); }

template <class Linear>
void look(Linear const& value) noexcept {
    if constexpr (requires { value.peek(); }) static_cast<void>(value.peek().number);
}
template <class Linear>
void lend(Linear& value) noexcept {
    look(value);
}
template <class Linear>
void end_it(Linear value) noexcept {
    if constexpr (requires { std::move(value).consume(); }) {
        static_cast<void>(std::move(value).consume());
    } else if constexpr (requires { typename Linear::protocol; }) {
        std::move(value).detach(s::detach_reason::TestInstrumentation{});
    } else {
        fl::drop(std::move(value));
    }
}
template <class Linear>
void end_by_rvalue(Linear&& value) noexcept {
    end_it(std::move(value));
}
template <class Linear>
[[nodiscard]] Linear pass(Linear value) noexcept {
    return value;
}

struct WireTag final {};
using WireRoot = decltype(perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>());
using WireScope = decltype([] {});
using Wire = cc::channel_t<u32, 8, WireRoot>;
using Producer = Wire::producer_handle<WireScope>;
using Consumer = Wire::consumer_handle<WireScope>;
struct RegionTag final {
    using permission_row = ::foundation::effects::Row<>;
};

struct Ping final {
    u32 number = 1U;
};
struct Pong final {
    u32 number = 2U;
};
struct Resource final {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    u32 sent = 0U;
};
template <class Protocol>
[[nodiscard]] auto open_session() noexcept {
    return s::mint_session<Protocol>(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, Resource{});
}
constexpr auto sends = [](Resource&, Ping&) noexcept { return true; };
constexpr auto gives = [](Resource&) noexcept { return ::fixy::some(Pong{}); };
"""

SESSION = "open_session<PROTOCOL>()"
FAMILIES = (
    Family(
        "a Linear",
        "make()",
        uses=("look(VALUE);", "lend(VALUE);", "static_cast<void>(VALUE.peek().number);"),
        consumes=("static_cast<void>(std::move(VALUE).consume());", "end_it(std::move(VALUE));"),
        report="a Linear ",
    ),
    Family(
        "the producer of a wire",
        parameter="Producer v0",
        uses=("static_cast<void>(VALUE.try_push(1U));", "look(VALUE);", "lend(VALUE);"),
        consumes=("std::move(VALUE).close();", "fl::drop(std::move(VALUE));", "end_it(std::move(VALUE));"),
    ),
    Family(
        "the consumer of a wire",
        parameter="Consumer v0",
        uses=("static_cast<void>(VALUE.try_pop());", "look(VALUE);", "lend(VALUE);"),
        consumes=("fl::drop(std::move(VALUE));", "end_it(std::move(VALUE));", "fl::drop(std::move(VALUE).release());"),
    ),
    Family(
        "a permission",
        "perm::mint_permission_root<RegionTag>()",
        consumes=("fl::drop(std::move(VALUE));", "end_it(std::move(VALUE));"),
        can_refill=False,
    ),
    Family("a handle of a session", SESSION, report="fixy::session: ", hidden=(MOVE, USE), is_session=True),
    Family("a handle of a session with a wrong step", SESSION, is_session=True, has_wrong_steps=True),
)
# The messages of a session.  A send is S in a protocol, and a receive is R.
SEND = "auto NEW = std::move(OLD).send(Ping{}, sends);"
RECEIVE = "auto [mark_NEW, NEW] = std::move(OLD).recv(gives); static_cast<void>(mark_NEW);"
CLOSE = "static_cast<void>(std::move(OLD).close());"
DETACH = "std::move(OLD).detach(s::detach_reason::TestInstrumentation{});"
# The ways of a value to a new name.  OLD and NEW stand for the names.
MOVES = (
    "auto NEW = std::move(OLD);",
    "auto NEW = pass(std::move(OLD));",
    "auto NEW = pass(pass(std::move(OLD)));",
    'auto NEW = ::fixy::some(std::move(OLD)).expect("a value");',
    "auto NEW = fl::call_once([held = std::move(OLD)]() mutable noexcept { return std::move(held); });",
    "auto [NEW, mark_NEW] = ::fixy::Record{std::move(OLD), 1U}; static_cast<void>(mark_NEW);",
)
# The ways to consume a value of each family.
CONSUMES = (
    "end_by_rvalue(std::move(VALUE));",
    "end_it(pass(std::move(VALUE)));",
    "fl::call_once([held = std::move(VALUE)]() mutable noexcept { end_it(std::move(held)); });",
)
# The rule view-escape also follows a value behind a reference.  A free value takes none of these two ways, so the
# second consume of a free value has the same answer in each program.
REFERENCE_MOVE = "auto&& NEW = pass(std::move(OLD));"
REFERENCE_CONSUME = "[&] { end_it(std::move(VALUE)); }();"


@dataclass
class Loop:
    """One loop of the walk: the names from outside, and their states at each break and at each continue."""

    outer: frozenset[str]
    breaks: list[States] = field(default_factory=list)
    turns: list[States] = field(default_factory=list)


def joined(paths: Sequence[States]) -> States:
    """Return the states of the names of the first path on all the paths."""
    return {name: frozenset[str]().union(*(path[name] for path in paths)) for name in paths[0]}


class Walk:
    """The walk of the model over the steps: it holds the states of each name, and tells if a path has a fault.

    The names of `free` owe no consume, such as a handle at the end of its protocol.  `view` tells who looks.  When the
    view hides the move of a value that is gone, the new name holds a value that is gone too.
    """

    def __init__(self, states: States, free: frozenset[str] = frozenset(), view: View = MODEL) -> None:
        """Start with the states of the names."""
        self.states = dict(states)
        self.free = free
        self.view = view
        self.faults: set[str] = set()
        self.loops: list[Loop] = []

    def mark(self, kind: str, name: str, wrong: str) -> None:
        """Note a fault of this kind when a path reaches it with the name in the state `wrong`."""
        states = self.states.get(name, frozenset())
        if wrong in states:
            self.faults.add(f"{kind} of a value that is {' or '.join(sorted(states, reverse=True))}")

    def run(self, steps: Sequence[Step]) -> None:
        """Walk the steps of one block on a copy of the states.  The names that it declares end with it."""
        self.states = dict(self.states)
        outer = set(self.states)
        for step in steps:
            self.take(step)
        self.end(outer, "end")
        self.states = {name: states for name, states in self.states.items() if name in outer}

    def end(self, outer: Collection[str], kind: str) -> None:
        """End the scope of each name that is not in `outer`.  `kind` tells where."""
        for name in self.states:
            if name not in outer and name not in self.free:
                self.mark(kind, name, LIVE)

    def take(self, step: Step) -> None:
        """Walk one step."""
        walks = {PATH: self.branch, LOOP: self.repeat, RETURN: self.leave, BREAK: self.leave, CONTINUE: self.leave}
        if step.kind in walks:
            walks[step.kind](step)
            return
        name = step.names[0]
        if step.kind in (REFILL, OPEN):
            self.mark(step.kind, name, LIVE)
            self.states[name] = frozenset({LIVE})
            return
        if step.kind == WRONG:
            self.faults.add(WRONG)
        if step.kind not in self.view.hidden and (name not in self.free or self.view.sees_free):
            self.mark(step.kind, name, GONE)
        is_carried = step.kind == MOVE and MOVE in self.view.hidden
        old = self.states[name]
        if step.kind != USE:
            self.states[name] = frozenset({GONE})
        if step.kind in (MOVE, MESSAGE):
            self.states[step.names[1]] = old if is_carried else frozenset({LIVE})

    def branch(self, step: Step) -> None:
        """Walk the two blocks of a path.  The first block of the form FALL goes on into the second one."""
        entry = self.states
        self.run(step.blocks[0])
        first = self.states
        self.states = joined([entry, first]) if step.text == FALL else entry
        self.run(step.blocks[1])
        if step.text != FALL:
            self.states = joined([first, self.states])

    def leave(self, step: Step) -> None:
        """Walk the block of a path that leaves the body or the loop, and end the names of the scopes that it leaves."""
        entry = self.states
        self.states = dict(entry)
        for one in step.blocks[0]:
            self.take(one)
        loop = self.loops[-1] if self.loops and step.kind != RETURN else None
        outer = loop.outer if loop is not None else frozenset[str]()
        self.end(outer, step.kind)
        if loop is not None:
            states = {name: self.states[name] for name in outer}
            (loop.breaks if step.kind == BREAK else loop.turns).append(states)
        self.states = entry

    def repeat(self, step: Step) -> None:
        """Walk the block of a loop until the states at its head do not change.

        The condition is open, so the loop can end after each turn, and a loop with the condition at its head can end
        before the first one.  An endless loop ends only at its breaks.
        """
        entry = self.states
        head = entry
        while True:
            loop = Loop(frozenset(entry))
            self.loops.append(loop)
            self.states = head
            self.run(step.blocks[0])
            self.loops.pop()
            turned = joined([self.states, *loop.turns])
            grown = joined([head, turned])
            if grown == head:
                ends = {DO: [turned], ENDLESS: []}.get(step.text, [head])
                self.states = joined([*ends, *loop.breaks])
                return
            head = grown


class Writer:
    """The writer of one program.  It knows the states of each name, so it can choose a right step or a faulty one.

    A program is careful, and then nearly each one is right.  Or it is bold, with some faulty steps.  Or it has one
    slip: it is careful, but one consume is not there, or it stands two times.  So its fault is often the only one.
    """

    def __init__(self, source: draws.Draws, family: Family) -> None:
        """Start with the value v0."""
        self.source = source
        self.family = family
        self.count = 1
        manner = source.random() if not family.has_wrong_steps else 1.0
        self.is_bold = manner < 0.2
        self.has_slip = 0.2 <= manner < 0.5
        self.coins = 0
        self.loops: list[frozenset[str]] = []
        # The messages of the protocol, each S or R, and the place of each name in it.
        self.messages = [source.choice("SR") for _ in range(source.randint(1, 3))] if family.is_session else []
        self.places = {"v0": 0}

    def is_free(self, name: str) -> bool:
        """Tell if the name owes no consume: it is a handle at the end of the protocol."""
        return self.family.is_session and self.places[name] == len(self.messages)

    def protocol(self) -> str:
        """Return the type of the protocol."""
        types = {"S": "s::Send<Ping, {}>", "R": "s::Recv<Pong, {}>"}
        text = "s::End"
        for message in reversed(self.messages):
            text = types[message].format(text)
        return text

    def message(self, name: str) -> Step:
        """Return the step of the next message of a handle, or sometimes one that its place does not have."""
        place = self.places[name]
        rest = self.messages[place:]
        right = {"S": SEND, "R": RECEIVE}[rest[0]] if rest else CLOSE
        if self.family.has_wrong_steps and self.source.random() < 0.15:
            wrong = self.source.choice([text for text in (SEND, RECEIVE, CLOSE) if text != right])
            return Step(WRONG, (name,), wrong.replace("OLD", name).replace("NEW", self.fresh(place)))
        if not rest:
            return Step(CONSUME, (name,), CLOSE.replace("OLD", name))
        new = self.fresh(place + 1)
        return Step(MESSAGE, (name, new), right.replace("OLD", name).replace("NEW", new))

    def fresh(self, place: int) -> str:
        """Return a new name for a value at a place of the protocol."""
        name = f"v{self.count}"
        self.count += 1
        self.places[name] = place
        return name

    def choose(self, states: States, wanted: str) -> str | None:
        """Return a name whose states are only `wanted`.  A bold program sometimes takes any name, or one of two states."""
        names = sorted(states)
        if self.is_bold and names and self.source.random() < 0.2:
            both = [name for name in names if len(states[name]) > 1]
            return self.source.choice(both if both and self.source.random() < 0.5 else names)
        fitting = [name for name in names if states[name] == frozenset({wanted})]
        return self.source.choice(fitting) if fitting else None

    def consume(self, name: str) -> Step:
        """Return a step that consumes the name."""
        own = self.family.consumes
        if self.family.is_session:
            own = (CLOSE if self.is_free(name) else DETACH,)
        references = () if self.is_free(name) else (REFERENCE_CONSUME,)
        text = self.source.choice((*own, *own, *CONSUMES, *references))
        return Step(CONSUME, (name,), text.replace("VALUE", name).replace("OLD", name))

    def leave(self, kind: str, states: States, condition: str = MAYBE) -> Step:
        """Return a step that leaves the body or the loop.  It consumes the names of the scopes that it leaves.

        The last way out of an endless loop, and a way out of a bold program, can also consume a name from outside of the
        loop.
        """
        outer = self.loops[-1] if kind != RETURN else frozenset[str]()
        closes = []
        for name in states:
            share = 0.5 if self.is_bold else 1.0
            if name in outer:
                share = 0.4 if condition == NOT_MAYBE else 0.1 * self.is_bold
            if LIVE in states[name] and self.source.random() < share:
                closes.append(name)
        return Step(kind, text=condition, blocks=(tuple(self.consume(name) for name in closes),))

    def branch(self, kind: str, states: States, depth: int) -> Step:
        """Return a path or a loop, with its blocks."""
        if kind == LOOP:
            form = self.source.choice((WHILE, FOR, DO, ENDLESS))
            self.loops.append(frozenset(states))
            block = self.block(states, depth + 1, most=6, is_endless=form == ENDLESS)
            self.loops.pop()
            return Step(LOOP, text=form, blocks=(block,))
        first = self.block(states, depth + 1)
        after = self.walk_block(states, first)
        can_fall = (after == states or self.is_bold) and self.source.random() < 0.3
        second = self.block(joined([states, after]) if can_fall else states, depth + 1)
        has_break = breaks_out(first) or breaks_out(second)
        if can_fall and not has_break:
            return Step(PATH, text=FALL, blocks=(first, second))
        blocks = self.level(states, [first, second])
        return Step(PATH, text=IF if has_break else self.source.choice((IF, IF, SWITCH)), blocks=blocks)

    def walk_block(self, states: States, steps: Sequence[Step]) -> States:
        """Return the states after a block of steps."""
        walk = Walk(states)
        walk.loops = [Loop(outer) for outer in self.loops]
        walk.run(steps)
        return walk.states

    def step(self, states: States, depth: int) -> Step | None:
        """Return one step, or None when no name fits it."""
        kinds = [USE, USE, CONSUME, MOVE, MOVE]
        if self.family.make and not self.family.has_wrong_steps:
            kinds += [OPEN] * (6 if self.loops else 2) + [REFILL] * self.family.can_refill
        kinds += [MESSAGE] * 4 if self.family.is_session else []
        if depth < 3 and self.coins < 6 and not self.family.has_wrong_steps:
            kinds += [PATH, PATH, LOOP, RETURN] + [BREAK, CONTINUE] * (3 if self.loops else 0)
        kind = self.source.choice(kinds)
        if kind in (PATH, LOOP, *LEAVES):
            self.coins += 1
            return self.leave(kind, states) if kind in LEAVES else self.branch(kind, states, depth)
        if kind == OPEN:
            new = self.fresh(0)
            return Step(OPEN, (new,), f"auto {new} = {self.family.make};")
        if kind == REFILL:
            # Only a name at the first place of the protocol has the type of a new value.
            states = {name: states[name] for name in states if self.places[name] == 0}
        name = self.choose(states, GONE if kind == REFILL else LIVE)
        if name is None:
            return None
        if kind == USE:
            return Step(USE, (name,), self.source.choice(self.family.uses).replace("VALUE", name))
        if kind == CONSUME:
            return self.consume(name)
        if kind == REFILL:
            return Step(REFILL, (name,), f"{name} = {self.family.make};")
        if kind == MESSAGE:
            return self.message(name)
        new = self.fresh(self.places[name])
        text = self.source.choice(MOVES if self.is_free(name) else (*MOVES, REFERENCE_MOVE))
        return Step(MOVE, (name, new), text.replace("OLD", name).replace("NEW", new))

    def body(self) -> tuple[Step, ...]:
        """Return the steps of the program.  Half of the slips stand at a way out, when the program has one."""
        steps = self.block({"v0": frozenset({LIVE})}, 0, most=6)
        consumes = [step for step in each_step(steps) if step.kind == CONSUME]
        if not self.has_slip or not consumes:
            return steps
        at_ways_out = [one for step in each_step(steps) if step.kind in (BREAK, CONTINUE) for one in step.blocks[0]]
        places = at_ways_out if at_ways_out and self.source.random() < 0.5 else consumes
        return with_count(steps, self.source.choice(places), self.source.choice((0, 0, 2)))

    def block(self, states: States, depth: int, most: int = 3, is_endless: bool = False) -> tuple[Step, ...]:
        """Return the steps of one block, at most `most` of them.  Most blocks consume the names that they declare.

        The block of an endless loop has one more step at a random place: the break that ends each run.
        """
        walk = Walk(states)
        walk.loops = [Loop(outer) for outer in self.loops]
        steps: list[Step] = []
        count = self.source.randint(0 if depth else 1, most)
        last = self.source.randint(0, count) if is_endless else -1
        for at in range(count + is_endless):
            step = self.leave(BREAK, walk.states, NOT_MAYBE) if at == last else self.step(walk.states, depth)
            if step is not None:
                steps.append(step)
                walk.take(step)
        ending = [name for name in walk.states if depth == 0 or name not in states]
        for name in ending:
            if walk.states[name] == frozenset({LIVE}) and (not self.is_bold or self.source.random() < 0.8):
                steps.append(self.consume(name))
        return tuple(steps)

    def level(self, states: States, blocks: list[tuple[Step, ...]]) -> tuple[tuple[Step, ...], ...]:
        """Return the two blocks of a path with the same names gone at their ends, apart from a bold program."""
        walks = [self.walk_block(states, block) for block in blocks]
        for name in states:
            for at, other in ((0, 1), (1, 0)):
                is_open = LIVE in walks[at][name] and LIVE not in walks[other][name]
                if is_open and (not self.is_bold or self.source.random() < 0.7):
                    blocks[at] = (*blocks[at], self.consume(name))
        return tuple(blocks)


def text_of(steps: Sequence[Step], indent: int) -> Iterator[str]:
    """Give the lines of the steps."""
    space = "    " * indent
    frames = {
        IF: ("if (coin()) {", "} else {", "}"),
        SWITCH: ("switch (coin() ? 1 : 0) { case 1: {", "break; } default: {", "} }"),
        FALL: ("switch (coin() ? 1 : 0) { case 1: {", "} [[fallthrough]]; default: {", "} }"),
        WHILE: ("while (coin()) {", "}"),
        FOR: ("for (; coin();) {", "}"),
        DO: ("do {", "} while (coin());"),
        ENDLESS: ("for (;;) {", "}"),
    }
    for step in steps:
        if step.kind in LEAVES:
            inner = " ".join(one.text for one in step.blocks[0])
            yield f"{space}if ({step.text}) {{ {inner} {LEAVES[step.kind]} }}"
        elif step.kind in (PATH, LOOP):
            opening, *closing = frames[step.text]
            yield f"{space}{opening}"
            for block, close in zip(step.blocks, closing, strict=True):
                yield from text_of(block, indent + 1)
                yield f"{space}{close}"
        else:
            yield f"{space}{step.text}"


def breaks_out(steps: Sequence[Step]) -> bool:
    """Tell if the steps hold a break to a loop around them."""
    return any(
        step.kind == BREAK or (step.kind == PATH and any(breaks_out(block) for block in step.blocks)) for step in steps
    )


def each_step(steps: Sequence[Step]) -> Iterator[Step]:
    """Give each step, also the steps inside of a path and a loop."""
    for step in steps:
        yield step
        for block in step.blocks:
            yield from each_step(block)


def with_count(steps: Sequence[Step], wanted: Step, count: int) -> tuple[Step, ...]:
    """Return the steps with the object `wanted` standing `count` times at its place."""
    made: list[Step] = []
    for step in steps:
        blocks = tuple(with_count(block, wanted, count) for block in step.blocks)
        made += [replace(step, blocks=blocks)] * (count if step is wanted else 1)
    return tuple(made)


def has_price(steps: Sequence[Step]) -> bool:
    """Tell if the plugin may refuse the program although it is right.

    The rule view-escape does not see a new value through a reference.  So it refuses the next use of a name that is a
    reference, after a move out of it and a new value for it.
    """
    made = list(each_step(steps))
    references = {step.names[1] for step in made if step.kind == MOVE and step.text.startswith("auto&&")}
    return any(step.kind == REFILL and step.names[0] in references for step in made)


def faults_of(steps: Sequence[Step], free: frozenset[str], view: View) -> tuple[str, ...]:
    """Return the kind of each fault that a path of the program has for the view."""
    walk = Walk({"v0": frozenset({LIVE})}, free, view)
    for step in steps:
        walk.take(step)
    walk.end((), "end")
    return tuple(sorted(walk.faults))


def write_program(source: draws.Draws, family: Family) -> frame.Program:
    """Return one random program of the family with the answer of the model."""
    writer = Writer(source, family)
    steps = writer.body()
    free = frozenset(name for name in writer.places if writer.is_free(name))
    views = (MODEL, View(hidden=family.hidden), RULE)
    faults, reported, seen = (faults_of(steps, free, view) for view in views)
    first = [f"    auto v0 = {family.make};"] if family.make else []
    lines = "\n".join([*first, *text_of(steps, 1)]).replace("PROTOCOL", writer.protocol())
    body = f"[[maybe_unused]] static void body_@({family.parameter}) noexcept {{\n{lines}\n}}"
    runs = f"    for (u32 path = 0; path < {RUN_PATHS}U; ++path) {{\n        coins = path;\n        body_@();\n    }}\n"
    return frame.Program(
        f"{body}\nu32 program_@() noexcept {{\n{runs if family.report else ''}    return 0;\n}}",
        bool(faults),
        may_refuse=has_price(steps),
        is_silent=bool(faults) and not reported,
        gap=FREE_GAP if faults and not seen else "",
        faults=faults,
        steps=tuple(step.kind for step in each_step(steps)),
        writer=family.name,
        draws=source.made,
    )


def file_of(seed: int, family: Family, count: int) -> frame.Batch:
    """Return the file of one seed with `count` programs of the family."""
    source = random.Random(f"{family.name} {seed}")
    programs = tuple(write_program(draws.Draws(source), family) for _ in range(count))
    return frame.Batch(
        f"{family.name}, seed {seed}",
        PRELUDE,
        programs,
        refusals=REFUSALS,
        has_runs=bool(family.report),
        report=family.report,
    )


def file_of_share(right: int, each: int) -> frame.Batch:
    """Return the file of the gate, which only the plugin judges.

    For each family, the file holds `right` programs with no fault.  For each kind of a fault, it holds at most `each`
    programs that have only this fault, so each place of the rule that tells a fault has a program of its own.  The
    wrong steps are not there, because the plugin reads no body of a file with an error of a type.
    """
    programs = []
    for family in FAMILIES:
        counts: Counter[str] = Counter()
        for program in file_of(0, family, SHARE_DRAWS).programs if not family.has_wrong_steps else ():
            kind = program.faults[0] if program.faults else ""
            if len(program.faults) < 2 and counts[kind] < (each if kind else right):
                counts[kind] += 1
                programs.append(program)
    return frame.Batch("share", PRELUDE, tuple(programs), refusals=REFUSALS, has_runs=False)


def smaller_forms(program: frame.Program) -> Iterator[frame.Program]:
    """Give the program of each smaller list of draws."""
    family = next(one for one in FAMILIES if one.name == program.writer)
    for given in draws.smaller_lists(program.draws):
        yield write_program(draws.Draws(given=given), family)
