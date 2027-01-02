"""The table of the thread bodies: programs in which two bodies reach one object, or two objects, at the same time.

A program has the two objects `one` and `two` of one kind.  The left body reaches `one`.  The right body reaches `one`
too, or `two`.  Each body writes its object, reads it, or only holds the way to it.  A door runs the two bodies.

Parts of a program
    door    who runs the two bodies (DOORS).  The first door runs them one after the other on the calling thread
    left    how the left body reaches its object (WAYS), and what it does there (ACTS)
    right   the same for the right body, with a way to an object of the same kind
    target  the object of the right body (TARGETS)

Model
    The two bodies of each door but the first one run at the same time.  A program is a race when both bodies reach one
    object that is no atomic cell, and one of them writes it.  The compile must refuse each race.
    The types cannot see that two bodies reach two objects, or that a body only holds a way.  So a door can refuse a
    right program too.  It must accept a program whose ways are all plain for the door (Door.plain): a copy, a const
    reference for a read, or an atomic cell.
    The first door has no race, and it must accept each program.  So a way that is not spelled right shows there.  One
    form is an exception: the left body ends an array, and then the right body reads a View of it.  The compile must
    refuse this late read.  It can refuse each other program in which one body ends the array and the other one holds a
    View of it, because the plugin knows no order of two bodies.
    runs_of_table() gives each pair of bodies one time.  ThreadSanitizer runs the pair on two threads with no door, and
    it must report each race of the model and no other one.

Known gaps
    GAPS names each way that hides a race from each door.  A program of a gap that the compile refuses is a failure too,
    so the row goes with the repair.

Share
    all_cases() gives each combination.  share_of_cases() gives a fixed share for the gate, in which the two sides are
    the same: each way with each act at the first door, each way with its first act at the fork, and each other door
    with a race and with a plain way.  A program that a door can accept or refuse is not in the share.
"""

import itertools
from collections.abc import Iterable, Iterator, Sequence
from dataclasses import dataclass, replace

from assay.tests.guard.engines.plugin.programs import frame

WRITE = "writes"
READ = "reads"
HOLD = "holds the way"
ACTS = (WRITE, READ, HOLD)


@dataclass(frozen=True)
class Kind:
    """One kind of an object: its declaration at the scope of the file and the one in the function."""

    name: str
    line: str
    outside: str = ""
    is_cell: bool = False


@dataclass(frozen=True)
class Way:
    """One way from a body to an object.

    OBJ stands for the object, and MINE for a name that only this body uses.  `setup` stands in front of the door, and
    `capture` is the capture of the body.  `write` and `read` are the statements of the body, and an empty one is an act
    that the way does not give.  `body` replaces the closure, with ACT for the statement, and `outside` stands at the
    scope of the file.  A way with is_copy=True reads the object before the door.  The write of one with is_end=True ends
    the storage of the object, and one with is_view=True names this storage.
    """

    name: str
    kind: Kind
    capture: str
    write: str = ""
    read: str = ""
    setup: str = ""
    body: str = "[CAPTURE](auto&&...) noexcept { ACT }"
    outside: str = ""
    is_copy: bool = False
    is_end: bool = False
    is_view: bool = False
    gap: str = ""

    def acts(self) -> tuple[str, ...]:
        """Return the acts that the way gives."""
        return tuple(act for act, line in ((WRITE, self.write), (READ, self.read), (HOLD, "-")) if line)


@dataclass(frozen=True)
class Gap:
    """The races that each door accepts, by the name of their cause, and their counts."""

    name: str
    in_share: int
    in_table: int


@dataclass(frozen=True)
class Door:
    """One door: the function of the prelude that runs the two bodies, and the names of its plain ways.

    A door with runs_copies=True takes one body and runs two copies of it, so its two sides are the same.
    """

    name: str
    call: str
    plain: tuple[str, ...]
    is_parallel: bool = True
    runs_copies: bool = False


# The objects of the programs and the classes that hold a way to them.
OBJECTS = """// Random programs with two bodies at the same time.
#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace eff = ::foundation::effects;
namespace fc = ::foundation::core;
using u32 = std::uint32_t;
using Items = fc::HeapArray<u32>;

// The volatile object keeps the read in the program.
void look(u32 const& number) noexcept {
    u32 const volatile seen = number;
    static_cast<void>(seen);
}
[[nodiscard]] Items make_items() noexcept {
    return fc::mint_heap_array(eff::testing::test().alloc, fc::HeapCount<u32>::constant<4>(), 3U);
}
void look_at(::fixy::View<u32 const> items) noexcept { look(*items.get(0).expect("an element")); }
[[nodiscard]] auto element_of(Items const& items) noexcept { return items.get(0).expect("an element"); }

struct Mutable final {
    mutable u32 number = 3U;
};
struct HoldsReference final {
    u32& number;
};
template <class Target>
struct Holds final {
    Target target;
};
template <class Target>
Holds(Target) -> Holds<Target>;
"""
# The doors of the base.
DOOR_CALLS = """
#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace tags {
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
}  // namespace tags

using Ctx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;
using Host = cc::PoolHost<16, 4>;

[[nodiscard]] Ctx context() noexcept { return Ctx{eff::testing::bg()}; }

template <class Left, class Right>
void run_in_order(Left&& left, Right&& right) noexcept {
    left();
    right();
}
template <class Left, class Right>
void run_fork(Left&& left, Right&& right) noexcept {
    auto started = cc::mint_permission_fork<tags::Left, tags::Right>(
        context(), perm::mint_permission_root<tags::Whole>(), static_cast<Left&&>(left), static_cast<Right&&>(right));
    ::foundation::linear::drop(std::move(started).expect("the fork starts"));
}
template <class Left, class Right>
void run_spawn(Left&& left, Right&& right) noexcept {
    auto started = ::fixy::spawn::mint_spawn<::fixy::spawn::BodyCoupling::WaitOnEachOther, tags::Left, tags::Right>(
        context(), cc::WorkBudget{.read_bytes = 1U << 30U}, perm::mint_permission_root<tags::Whole>(),
        static_cast<Left&&>(left), static_cast<Right&&>(right));
    ::foundation::linear::drop(std::move(started).expect("the spawn starts"));
}
template <class Left, class Right>
void run_two_threads(Left&& left, Right&& right) noexcept {
    static_cast<void>(::fixy::thread::run_joined(context(), ::fixy::thread::ThreadOptions{}, static_cast<Left&&>(left),
                                                 static_cast<Right&&>(right))
                          .expect("the two threads start"));
}
template <class Left, class Right>
void run_beside_caller(Left&& left, Right&& right) noexcept {
    static_cast<void>(::fixy::thread::run_beside(context(), ::fixy::thread::ThreadOptions{}, static_cast<Left&&>(left),
                                                 static_cast<Right&&>(right))
                          .expect("the thread starts"));
}
template <class Left, class Right>
void run_halves(Left&& left, Right&& right) noexcept {
    ::fixy::Box<Host> const host =
        cc::mint_pool_host<16, 4>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                  cc::WorkerPlan<16>::flat(cc::WorkerCount{2U}))
            .expect("the host starts");
    host->run(RunCtx{eff::testing::bg()}, [&left, &right](auto& worker) noexcept {
        static_cast<void>(worker.join(static_cast<Left&&>(left), static_cast<Right&&>(right)));
    });
}
template <class Left, class Right>
void run_owned(Left&& left, Right&& right) noexcept {
    auto first =
        ::fixy::thread::mint_owned_thread(context(), ::fixy::thread::ThreadOptions{}, static_cast<Left&&>(left))
            .expect("the first thread starts");
    auto second =
        ::fixy::thread::mint_owned_thread(context(), ::fixy::thread::ThreadOptions{}, static_cast<Right&&>(right))
            .expect("the second thread starts");
    std::move(first).join();
    std::move(second).join();
}
struct Cells {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};
template <class Body>
void run_shards(Body&& body) noexcept {
    static_cast<void>(::fixy::with_region<Cells>(
        fc::mint_heap_array(eff::testing::test().alloc, fc::HeapCount<u32>::constant<64>(), 0U),
        [&body](auto region) noexcept {
            return ::fixy::spawn::mint_parallel_for_n(
                context(), ::fixy::spawn::waiting_parts(), cc::WorkBudget{.read_bytes = 1U << 30U}, std::move(region),
                ::fixy::spawn::ShardCount{2U}, ::fixy::spawn::reads(), static_cast<Body&&>(body));
        }));
}
template <class Body>
void run_beside_each(Body&& body) noexcept {
    static_cast<void>(::fixy::thread::run_beside_each(context(), ::fixy::thread::ThreadOptions{},
                                                      ::fixy::thread::BesideCount<2>::check(2U).expect("two threads"),
                                                      body, [] noexcept {})
                          .expect("the threads start"));
}
"""
# The door of the run: one body on a thread, and the other one on the calling thread.  It asks nothing of a body, so a
# race runs too.
#   * ThreadSanitizer can miss two accesses at the same moment.  So the right body starts after the left one, and it
#     knows that only from a relaxed flag.  Such a flag orders no access, so the two bodies still race.
#   * ThreadSanitizer keeps four accesses for each eight bytes, and the place of the program in the file decides which
#     one a new access replaces.  So one round can miss a race each time.  Each of the rounds has its own places.
RUN_CALL = """
#include <atomic>
#include <thread>

template <class Left, class Right>
void run_fork(Left&& left, Right&& right) noexcept {
    for (int round = 0; round < 8; ++round) {
        std::atomic<bool> has_run{false};
        std::thread other{[&left, &has_run] {
            left();
            has_run.store(true, std::memory_order_relaxed);
        }};
        while (!has_run.load(std::memory_order_relaxed)) std::this_thread::yield();
        right();
        other.join();
    }
}
"""
# The compiler checks a class of a body one time in a file.  So each program has classes of its own, and each refusal of
# a class names its program.
MODEL_CLASS = """struct Model_@ final {
    u32 number = 3U;
    [[nodiscard]] auto writer() noexcept {
        return [this](auto&&...) noexcept { number = 5U; };
    }
    [[nodiscard]] auto reader() const noexcept {
        return [this](auto&&...) noexcept { look(number); };
    }
};"""
WRITES_CLASS = """struct Writes_@ final {
    u32& number;
    void operator()(auto&&...) const noexcept { number = 5U; }
};"""
READS_CLASS = """struct Reads_@ final {
    u32& number;
    void operator()(auto&&...) const noexcept { look(number); }
};"""
STATIC_NUMBER = """static u32 OBJ_@ = 3U;
static void write_OBJ_@() noexcept { OBJ_@ = 5U; }
static void read_OBJ_@() noexcept { look(OBJ_@); }"""

NUMBER = Kind("a number", "u32 OBJ = 3U;")
CELL = Kind("an atomic cell", "fc::Atomic<u32> OBJ{3U};", is_cell=True)
MUTABLE = Kind("an object with a mutable member", "Mutable const OBJ{};")
MODEL = Kind("an object with a closure of its own", "Model_@ OBJ{};", outside=MODEL_CLASS)
STATIC = Kind("a static number", "", outside=STATIC_NUMBER)
BOX = Kind("a number in a Box", "fc::Box<u32> OBJ = fc::mint_box<u32>(eff::testing::test().alloc, 3U);")
ITEMS = Kind("an array", "Items OBJ = make_items();")

# Setups of the ways.
REF = "auto const MINE = fc::to(OBJ);"
REF_IN_A_STRUCT = "Holds const MINE{fc::to(OBJ)};"
VIEW_IN_A_STRUCT = "Holds const MINE{OBJ.view()};"
REF_CELL = "fc::Atomic MINE{fc::to(OBJ)};"
IN_A_STRUCT = "HoldsReference const MINE{OBJ};"
IN_A_CLOSURE = "auto const MINE = [&OBJ](u32 value) noexcept { OBJ = value; };"
STATIC_GAP = "a write of a static object in a function that a body calls"
GAPS = (Gap(STATIC_GAP, in_share=1, in_table=20),)

WAYS: tuple[Way, ...] = (
    Way("a reference", NUMBER, "&OBJ", "OBJ = 5U;", "look(OBJ);"),
    Way("a const reference", NUMBER, "&MINE", "", "look(MINE);", "u32 const& MINE = OBJ;"),
    Way("a copy", NUMBER, "MINE = OBJ", "", "look(MINE);", is_copy=True),
    Way("a pointer", NUMBER, "MINE", "*MINE = 5U;", "look(*MINE);", "u32* const MINE = &OBJ;"),
    Way("a pointer to const", NUMBER, "MINE", "", "look(*MINE);", "u32 const* const MINE = &OBJ;"),
    Way("a Ref", NUMBER, "MINE", "*MINE = 5U;", "look(*MINE);", REF),
    Way("a Ref by a const reference", NUMBER, "&MINE", "*MINE = 5U;", "look(*MINE);", REF),
    Way("a Ref in a struct", NUMBER, "MINE", "*MINE.target = 5U;", "look(*MINE.target);", REF_IN_A_STRUCT),
    Way("a Ref in a const struct", NUMBER, "&MINE", "*MINE.target = 5U;", "look(*MINE.target);", REF_IN_A_STRUCT),
    Way(
        "a Ref in an Option",
        NUMBER,
        "&MINE",
        "MINE.match([](auto const& number) noexcept { *number = 5U; }, [] noexcept {});",
        "MINE.match([](auto const& number) noexcept { look(*number); }, [] noexcept {});",
        "auto const MINE = ::fixy::some(fc::to(OBJ));",
    ),
    Way(
        "a Ref in a Record",
        NUMBER,
        "&MINE",
        "*MINE.at(::fixy::index<0>()) = 5U;",
        "look(*MINE.at(::fixy::index<0>()));",
        "fc::Record const MINE{fc::to(OBJ), 1U};",
    ),
    Way("a Ref in a cell", NUMBER, "&MINE", "*MINE.load_acquire() = 5U;", "look(*MINE.load_acquire());", REF_CELL),
    Way("a reference in a struct", NUMBER, "MINE", "MINE.number = 5U;", "look(MINE.number);", IN_A_STRUCT),
    Way("a reference in a const struct", NUMBER, "&MINE", "MINE.number = 5U;", "look(MINE.number);", IN_A_STRUCT),
    Way("a closure", NUMBER, "MINE", "MINE(5U);", "", IN_A_CLOSURE),
    Way("a closure by a const reference", NUMBER, "&MINE", "MINE(5U);", "", IN_A_CLOSURE),
    Way("a closure that reads", NUMBER, "&MINE", "", "MINE();", "auto const MINE = [&OBJ] noexcept { look(OBJ); };"),
    Way(
        "a CallRef",
        NUMBER,
        "&MINE",
        "MINE(5U);",
        "",
        "auto MINE_call = [&OBJ](u32 value) noexcept { OBJ = value; }; fc::CallRef<void(u32) noexcept> const MINE{MINE_call};",
    ),
    Way("a class that writes", NUMBER, "", "-", "", body="Writes_@{OBJ}", outside=WRITES_CLASS),
    Way("a class that reads", NUMBER, "", "", "-", body="Reads_@{OBJ}", outside=READS_CLASS),
    Way("an atomic cell", CELL, "&OBJ", "OBJ.store_release(5U);", "look(OBJ.load_acquire());"),
    Way("a Ref of an atomic cell", CELL, "MINE", "MINE->store_release(5U);", "look(MINE->load_acquire());", REF),
    Way("a mutable member", MUTABLE, "&OBJ", "OBJ.number = 5U;", "look(OBJ.number);"),
    Way("a closure of the object that writes", MODEL, "", "-", "", body="OBJ.writer()"),
    Way("a closure of the object that reads", MODEL, "", "", "-", body="OBJ.reader()"),
    Way("a static object", STATIC, "", "write_OBJ_@();", "read_OBJ_@();", gap=STATIC_GAP),
    Way("a Box", BOX, "&OBJ", "*OBJ = 5U;", "look(*OBJ);"),
    Way("a const Box", BOX, "&MINE", "", "look(*MINE);", "fc::Box<u32> const& MINE = OBJ;"),
    Way("the number of a Box", BOX, "MINE", "*MINE = 5U;", "look(*MINE);", "auto const MINE = fc::to(*OBJ);"),
    Way("an array by a reference", ITEMS, "&OBJ", "OBJ.set(0, 5U);", "look_at(OBJ.view());"),
    Way("the end of an array", ITEMS, "&OBJ", "OBJ = Items{};", is_end=True),
    Way("a const array", ITEMS, "&MINE", "", "look_at(MINE.view());", "Items const& MINE = OBJ;"),
    Way("a View", ITEMS, "MINE", "", "look_at(MINE);", "auto const MINE = OBJ.view();", is_view=True),
    Way(
        "a View in an Option",
        ITEMS,
        "&MINE",
        "",
        "MINE.match([](auto const& view) noexcept { look_at(view); }, [] noexcept {});",
        "auto const MINE = ::fixy::some(OBJ.view());",
        is_view=True,
    ),
    Way("a View in a struct", ITEMS, "MINE", "", "look_at(MINE.target);", VIEW_IN_A_STRUCT, is_view=True),
    Way("an element", ITEMS, "MINE", "", "look(*MINE);", "auto const MINE = element_of(OBJ);", is_view=True),
)

# The plain ways of the doors.  A half of a join can run beside a half that writes what a View of it names, so a half
# takes an array by a const reference only.  A half also takes no atomic cell, because it cannot wait for the other one.
READS = ("a const reference", "a copy", "a const Box", "a const array")
VIEWS = ("a View",)
CELLS = ("an atomic cell",)
DOORS: tuple[Door, ...] = (
    Door("one after the other", "run_in_order", tuple(way.name for way in WAYS), is_parallel=False),
    Door("a fork", "run_fork", (*READS, *VIEWS, *CELLS)),
    Door("a spawn", "run_spawn", (*READS, *VIEWS, *CELLS)),
    Door("two threads", "run_two_threads", (*READS, *VIEWS, *CELLS)),
    Door("a thread beside the caller", "run_beside_caller", ("a copy", *CELLS)),
    Door("the halves of a join", "run_halves", READS),
    Door("two owned threads", "run_owned", ("a copy",)),
    Door("the shards of a loop", "run_shards", ("a copy", *CELLS), runs_copies=True),
    Door("each thread beside the caller", "run_beside_each", ("a copy", *CELLS), runs_copies=True),
)
SAME, OTHER = "one object", "two objects"
TARGETS = (SAME, OTHER)
# Each error of a program is a refusal: the types of the base and the plugin answer together.  The first door proves that
# a program has no error of a different cause.
REFUSALS = ("",)


@dataclass(frozen=True)
class Side:
    """One body: its way and its act."""

    way: Way
    act: str

    def body(self, place: str, mine: str) -> str:
        """Return the closure of the body for the object `place`, with the name `mine` for its own names."""
        act = {WRITE: self.way.write, READ: self.way.read, HOLD: ""}[self.act]
        text = self.way.body.replace("CAPTURE", self.way.capture).replace("ACT", act)
        return text.replace("MINE", mine).replace("OBJ", place)

    def reaches(self) -> bool:
        """Tell if the body reaches the object itself while it runs."""
        is_closed = "ACT" not in self.way.body
        return not self.way.is_copy and (self.act != HOLD or is_closed)

    def writes(self) -> bool:
        """Tell if the body writes the object."""
        is_closed = "ACT" not in self.way.body
        return self.act == WRITE or (is_closed and bool(self.way.write))

    def ends(self) -> bool:
        """Tell if the body ends the storage of the object."""
        return self.way.is_end and self.act == WRITE


@dataclass(frozen=True)
class Case:
    """One program: a door, two sides and the object of the right one."""

    door: Door
    left: Side
    right: Side
    target: str

    def is_race(self) -> bool:
        """Return the answer of the model."""
        is_shared = self.target == SAME and self.left.reaches() and self.right.reaches()
        is_plain = not self.left.way.kind.is_cell
        return self.door.is_parallel and is_shared and is_plain and (self.left.writes() or self.right.writes())

    def is_late_read(self) -> bool:
        """Tell if the first door runs a body that reads a View of an array after the other body ended the array."""
        is_read = self.right.way.is_view and self.right.act == READ
        return not self.door.is_parallel and self.target == SAME and self.left.ends() and is_read

    def must_pass(self) -> bool:
        """Tell if the door must accept the program, because both ways are plain for it, and no body ends the array of a
        View that the other one holds."""
        sides = (self.left, self.right)
        is_end_beside_view = any(side.ends() for side in sides) and any(side.way.is_view for side in sides)
        is_plain = all(side.way.name in self.door.plain for side in sides)
        return is_plain and not (is_end_beside_view and self.target == SAME)

    def program(self) -> frame.Program:
        """Return the program.  Its steps are the names of its parts."""
        kind = self.left.way.kind
        places = ("one", "one" if self.target == SAME else "two")
        sides = tuple(zip((self.left, self.right), places, ("left", "right"), strict=True))
        texts = [kind.outside.replace("OBJ", name) for name in ("one", "two")]
        outside = dict.fromkeys(text for text in (*texts, self.left.way.outside, self.right.way.outside) if text)
        lines = [kind.line.replace("OBJ", name) for name in ("one", "two") if kind.line]
        setups = [side.way.setup.replace("MINE", mine).replace("OBJ", place) for side, place, mine in sides]
        lines += [setup for setup in setups if setup]
        bodies = [side.body(place, mine) for side, place, mine in sides]
        lines += [f"{self.door.call}({', '.join(bodies[:1] if self.door.runs_copies else bodies)});", "return 0;"]
        is_faulty = self.is_race() or self.is_late_read()
        return frame.Program(
            "\n".join((*outside, "u32 program_@() noexcept {", *(f"    {line}" for line in lines), "}")),
            is_faulty,
            may_refuse=not is_faulty and not self.must_pass(),
            gap=self.left.way.gap if is_faulty else "",
            steps=(self.door.name, self.left.way.name, self.left.act, self.right.way.name, self.right.act, self.target),
        )


def sides_of(kind: Kind) -> list[Side]:
    """Return each way to an object of the kind with each act that it gives.

    A way with a closed body has one act, because its body does not change with the act.
    """
    return [
        Side(way, act)
        for way in WAYS
        if way.kind == kind
        for act in (way.acts() if "ACT" in way.body else way.acts()[:1])
    ]


def cases_of(door: Door) -> Iterator[Case]:
    """Give each program of one door."""
    for kind in dict.fromkeys(way.kind for way in WAYS):
        sides = sides_of(kind)
        if door.runs_copies:
            yield from (Case(door, side, side, SAME) for side in sides)
        else:
            pairs = itertools.product(sides, sides, TARGETS)
            yield from (Case(door, left, right, target) for left, right, target in pairs)


def all_cases(first: int = 0, last: int | None = None) -> Iterator[Case]:
    """Give each program of the table from the number `first` to the one before `last`."""
    return itertools.islice(itertools.chain.from_iterable(cases_of(door) for door in DOORS), first, last)


def count_of_cases() -> int:
    """Return the count of the whole table."""
    return sum(1 for _ in all_cases())


def share_of_cases() -> list[Case]:
    """Return the fixed share of the gate (the share)."""
    in_order, fork = DOORS[:2]
    ways = {way.name: way for way in WAYS}
    write = Side(WAYS[0], WRITE)
    cases = []
    for way in WAYS:
        sides = [Side(way, act) for act in way.acts() if act != HOLD]
        cases += [Case(in_order, side, side, SAME) for side in sides]
        cases.append(Case(fork, sides[0], sides[0], SAME))
    for door in DOORS[2:]:
        plain = Side(ways[door.plain[0]], READ)
        cases += [Case(door, write, write, SAME), Case(door, plain, plain, SAME)]
    return [case for case in cases if not case.program().may_refuse]


def batch_of(name: str, cases: Iterable[Case]) -> frame.Batch:
    """Return one file with the programs of the cases, which only the compile judges."""
    programs = tuple(case.program() for case in cases)
    return frame.Batch(name, OBJECTS + DOOR_CALLS, programs, refusals=REFUSALS, has_runs=False)


def run_of(name: str, cases: Iterable[Case]) -> frame.Batch:
    """Return one file that only runs: the programs of the cases, which have the door of the fork, with two threads."""
    return frame.Batch(name, OBJECTS + RUN_CALL, tuple(case.program() for case in cases), is_judged=False)


def runs_of_table(first: int = 0, last: int | None = None) -> Iterator[Case]:
    """Give each pair of bodies one time, at the door of the fork, from the number `first` to the one before `last`."""
    return itertools.islice(cases_of(DOORS[1]), first, last)


def case_of(steps: Sequence[str]) -> Case:
    """Return the case whose parts have the names `steps`."""
    door, left, left_act, right, right_act, target = steps
    ways = {way.name: way for way in WAYS}
    return Case(
        next(one for one in DOORS if one.name == door), Side(ways[left], left_act), Side(ways[right], right_act), target
    )


def smaller_forms(program: frame.Program) -> Iterator[frame.Program]:
    """Give the program with the door of the fork, and with one side in place of the other one."""
    case = case_of(program.steps)
    yield replace(case, door=DOORS[1]).program()
    yield replace(case, right=case.left).program()
    yield replace(case, left=case.right).program()
