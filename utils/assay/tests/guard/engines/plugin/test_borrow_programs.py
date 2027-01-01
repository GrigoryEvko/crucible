"""The test of the rule view-escape on random programs: the plugin must give the answer of a model and of the run.

usage: guard selftest tests.guard.engines.plugin.test_borrow_programs [--files N] [--first SEED] [--plugin PATH]
                                                                      --build-dir DIR

Programs
    Each file holds PROGRAMS functions with a fixed seed.  A program has two owners, a list, a scratch owner and two
    Views.  Each step moves an owner into a home, ends one, or takes a View, and the last lines read each View.  A
    program has no branch, so the static answer and the run must agree.
    An owner enters a place (PLACES), such as a member or an object of a Box, out of a name or out of the list.  A View
    can start there.  Then the owner leaves the place, to a name or to the list, and the place ends.
    A row of steps stores a View in a holder by a call.  A later call gets this holder and a second one, and it stores the
    View there or only reads it.  Then the program reads the second holder.
    One step moves an owner into a Box and reads it by a plain reference.  Beside the read, the same call ends this Box,
    ends a different Box, or writes the object.

Model
    The model knows the storage of each owner and of each View, so it tells if a read is stale.  A step uses only an
    owner that has storage.  The list takes two elements, and only its doors append(), take_last() and clear() get it.
    So the walk of the plugin counts its elements, and it knows which owner each door takes or gives.

Guessed programs
    GUESSED_PROGRAMS more functions of each file have steps that the walk of the plugin does not follow to the end:
      * a callee ends the owner beside a View that it reads first, or later by a name that its own body made
      * a callee moves two owners, on each path or on one path only, and it can end one of them
      * an object with two Views has a second name, and a write changes its members
      * one part leaves a named object, and the object ends with the other one
      * an owner leaves a place whose end the walk takes as the end of the owner (GUESSED_PLACES)
    So the plugin can refuse such a program when it is right, and it can never accept it when it is stale.

Root
    The plugin trusts an annotation of the base, such as empties_holder of clear(), only in a base file under its
    root.  So the root holds the headers of the repository, and the rule table names them as layers, as in each
    build.  With the headers outside of the root, the test asks a plugin that no build runs.  The program
    root_witness of each file is right, and its answer depends on the annotation of clear().  So the test fails
    when the headers leave the root.  The programs stand in a folder of the build DIR for the time of the test.

Regions
    A second file of each seed holds REGION_PROGRAMS functions with two regions and two Views.  A region holds the right
    to write a run and no storage, so no run shows a defect, and the model alone tells the answer.  A read of a View
    after the end of its region is stale.  A call that gets a region by a value and a View of this region in a different
    argument gives one object two names, in both orders of the arguments.  The plugin must refuse exactly the programs
    with such a step.

Answers
    The test compiles each file two times: with the plugin, and with no plugin as a program.  It runs each function
    under AddressSanitizer.  These answers fail the test:
      * the run of a program is stale and the model tells that it is right, or the opposite
      * the plugin refuses a right program that is no guessed one
      * the plugin accepts a stale program
    The text of each failure holds the seed, the number and the lines of the program.
    The report counts the programs of each step (STEPS), also of a step that no program uses.

The compile flags come from the compile of FLAGS_SOURCE in the build DIR.  A build with no AddressSanitizer or with no
plugin gives SKIPPED.  The ctest test plugin_borrow_programs runs DEFAULT_FILES seeds, and the step borrow-programs of
the plan of `loop nightly` (assay.loop.plan) runs many more.

Complexity: three compiles for each seed, one run for each program with storage, and linear in the steps.
"""

import argparse
import os
import random
import re
import shlex
import subprocess
import tempfile
from collections import Counter
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.guard.engines.plugin import runner
from assay.readers import compdb

VOICE = "borrow programs"
FLAGS_SOURCE = "/test/fixy/test_completion.cpp"
PROGRAMS = 90
GUESSED_PROGRAMS = 60
REGION_PROGRAMS = 30
# The maximum of the list of each program, and the share of the steps that run a row of its doors.
LIST_MAXIMUM = 2
LIST_SHARE = 0.15
# The share of the steps that run a row of two holders.
HOLDER_SHARE = 0.1
# The share of the steps of a row of the list that move an owner through a place.
PLACE_SHARE = 0.25
# Each place that an owner can enter and leave: the declaration of the place `place` with the owner OWNER in it, and the
# object inside of it, or none when no name reaches it.  The walk follows an owner through a place of PLACES to the end.
# An owner leaves a place by a move or an exchange of the object, or only by the door of OWN_DOORS.
MINT = "fc::mint_box<%s>(eff::testing::test().alloc, %s)"
PLACES = (
    ("Wrap<O> place{OWNER, 1U};", "place.owner"),
    ("Wrap<Wrap<O>> place{Wrap<O>{OWNER, 1U}, 1U};", "place.owner.owner"),
    ("auto place = ::fixy::some(OWNER);", ""),
    (f"auto place = {MINT % ('Wrap<O>', 'Wrap<O>{OWNER, 1U}')};", "place->owner"),
    (f"auto place = {MINT % ('Wrap<Wrap<O>>', 'Wrap<Wrap<O>>{Wrap<O>{OWNER, 1U}, 1U}')};", "place->owner.owner"),
    (
        f"auto place = {MINT % ('fc::Box<Wrap<O>>', MINT % ('Wrap<O>', 'Wrap<O>{OWNER, 1U}'))};",
        "(*place)->owner",
    ),
    ("auto place = std::make_unique<Wrap<O>>(Wrap<O>{OWNER, 1U});", "place->owner"),
    (
        "::fixy::FixedArray<O, 2> place{}; static_cast<void>(place.exchange(fc::index<1>(), OWNER));",
        "place.at(fc::index<1>())",
    ),
)
GUESSED_PLACES = (
    (f"auto place = {MINT % ('O', 'OWNER')};", "(*place)"),
    ("std::array<O, 2> place{OWNER, O{}};", "place[0]"),
    ("std::optional<O> place{OWNER};", "(*place)"),
    ("std::pair<O, std::uint32_t> place{OWNER, 1U};", "place.first"),
    (
        '::fixy::FixedList<O, 2> place{}; static_cast<void>(place.append(OWNER).expect("room"));',
        "(*place.view().begin())",
    ),
    (
        (
            "auto place = fc::mint_heap_array_with<O>(eff::testing::test().alloc, fc::HeapCount<O>::constant<2>(), "
            "[](auto) noexcept { return O{}; }); static_cast<void>(place.exchange(std::size_t{0}, OWNER));"
        ),
        "(*place.begin())",
    ),
)
OWN_DOORS = {
    "": 'std::move(place).expect("one")',
    "place.at(fc::index<1>())": "place.exchange(fc::index<1>(), O{})",
    "(*place.begin())": "place.exchange(std::size_t{0}, O{})",
    "(*place.view().begin())": 'place.take_last().expect("one")',
}
# The name of each step, for the report of the steps.
STEPS = (
    "View",
    "View through a temporary Ref",
    "View of a member that the walk guesses",
    "new owner",
    "clear of the list",
    "exchange",
    "assignment",
    "swap",
    "end in a call",
    "end in an aggregate",
    "end in a Record",
    "back from a call",
    "back from an aggregate",
    "back beside a holder",
    "back beside a holder that changes",
    "back from an inner list",
    "end in an inner list",
    "back from a closure",
    "end in a binding of a Record",
    "end in a binding of an aggregate",
    "back from a binding",
    "end in a named Box",
    "end in one of two homes",
    "back from one of two homes",
    "step that changes a holder",
    "move into a holder",
    "closure with the owner and a View",
    "call with the owner and a View",
    "object of a Box",
    "loop over a View",
    "append to the list",
    "append to the full list",
    "take from the list",
    "end of a holder",
    "move out of a holder",
    "late read by a name of the callee",
    "owner in a place",
    "owner from the list in a place",
    "owner from a place to the list",
    "View in a place",
    "second holder gets the View",
    "second holder gets nothing",
    "two owners: loop",
    "two owners: swap_times",
    "two owners: swap_and_end",
    "two owners: swap_and_take",
    "two owners: put_over_and_end",
    "two owners: put_first",
    "two owners: swap_when",
    "two owners: try_out",
    "two owners: part",
    "region: view",
    "region: rename",
    "region: back",
    "region: beside",
    "region: write",
    "region: read",
    "region: end",
)
DEFAULT_FILES = 2
JOBS = 8
RUN_LIMIT_S = 60
STALE_TEXT = "reads a borrow of"
NAMES_TEXT = "gives one object to two parameters"
# The arguments of the plugin that the test takes from the build, by their names.  The test gives the root and the
# rules itself.
KEPT_ARGUMENTS = ("padded-list-limit=", "must-consume=")
# The flags of the compile for the run, after the ones of the build.  Each program runs one time, and no report has a
# name, so the compile makes no optimized code and no debug data.
RUN_FLAGS = ("-O0", "-g0")
# The static libraries of the build that the programs use, in the order of the link.
LIBRARIES = ("libfixy.a", "libfoundation.a")
WHOLE_LIBRARY = "libfoundation_memory.a"
HEAP_DOOR = "-Wl,--require-defined=_ZN10foundation4core6detail27heap_door_of_the_c_library_Ev"
# The rule table of the random programs (the root).  Each path is relative to the root of the plugin.
RULE_TABLE = """# The rule table of the random programs.
layer low 0 {foundation}/
layer high 1 {fixy}/

quarantine {programs}/
"""
RULES_NAME = "rules.txt"
# The lines of the program root_witness (the root).  clear() ends each View of the list, so the end of the owner after
# it ends no borrow that a name holds.
ROOT_WITNESS = (
    "one = make<O>();",
    "::fixy::FixedList<View, 2> seen{};",
    'static_cast<void>(seen.append(view_of(one)).expect("room"));',
    "seen.clear();",
    "one = make<O>();",
    "sink += static_cast<std::uint32_t>(seen.size());",
)

PRELUDE = """// Random programs with owners, homes and Views.
#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/core/List.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace {
namespace eff = ::foundation::effects;
namespace fc = ::foundation::core;
using Items = ::fixy::HeapArray<std::uint32_t>;
using View = ::fixy::View<std::uint32_t const>;

struct Held final {
    Items items{};
    std::uint32_t count = 0;
};
struct Snap final {
    View view{};
    std::uint32_t count = 0;
};
struct Keeper final {
    View view{};
    void keep(View given) noexcept { view = given; }
};
struct Taker final {
    View view{};
    std::uint32_t sum = 0;
    void take_from(Keeper const& keeper) noexcept { view = keeper.view; }
    void add_from(Keeper const& keeper) noexcept { sum += static_cast<std::uint32_t>(keeper.view.size()); }
};
[[maybe_unused]] void hand_over(Keeper const& keeper, Taker& taker) noexcept { taker.view = keeper.view; }
[[maybe_unused]] void look_at_both(Keeper const& keeper, Taker& taker) noexcept {
    static_cast<void>(keeper);
    static_cast<void>(taker);
}
struct Two {
    View first{};
    View second{};
};
struct Three final : Two {
    View third{};
};
union Cell {
    View first;
    View second;
};
class Turned final {
    View first_{};
    View second_{};

public:
    Turned(View first, View second) noexcept : first_{first}, second_{second} {}
    Turned(Turned const& other) noexcept : first_{other.second_}, second_{other.first_} {}
    Turned& operator=(Turned const& other) = delete("no program assigns it");
    [[nodiscard]] View second() const noexcept { return second_; }
};
template <class Owner>
struct Wrap final {
    Owner owner{};
    std::uint32_t mark = 0;
};
template <class Owner>
struct Duo final {
    Owner first{};
    Owner second{};
};
template <class Body>
struct Job final {
    Body body;
    [[nodiscard]] std::uint32_t go() noexcept { return body(); }
};
class Lender final {
    View view_{};

public:
    explicit Lender(View view) noexcept : view_{view} {}
    [[nodiscard]] View const& look(this Lender const& self CRUCIBLE_LIFETIMEBOUND) noexcept { return self.view_; }
};

[[nodiscard]] std::uint32_t sum_of(View view) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const word : view)
        sum += word;
    return sum;
}
template <class Owner>
[[nodiscard]] Owner make() noexcept;
template <>
[[nodiscard, maybe_unused]] Items make<Items>() noexcept {
    return fc::mint_heap_array(eff::testing::test().alloc, fc::HeapCount<std::uint32_t>::constant<4>(), 7U);
}
template <>
[[nodiscard, maybe_unused]] Held make<Held>() noexcept { return Held{make<Items>(), 1U}; }
[[maybe_unused, nodiscard]] View view_of(Items const& items CRUCIBLE_LIFETIMEBOUND) noexcept { return items.view(); }
[[maybe_unused, nodiscard]] View view_of(Held const& held CRUCIBLE_LIFETIMEBOUND) noexcept { return held.items.view(); }
template <class Owner>
[[maybe_unused, nodiscard]] Snap snap_of(Owner const& owner CRUCIBLE_LIFETIMEBOUND) noexcept {
    return Snap{view_of(owner), 4U};
}
template <class Owner>
[[maybe_unused, nodiscard]] Two two_of(Owner const& one CRUCIBLE_LIFETIMEBOUND,
                                       Owner const& other CRUCIBLE_LIFETIMEBOUND) noexcept {
    return Two{view_of(one), view_of(other)};
}
template <class Owner>
[[maybe_unused]] void take(Owner owner) noexcept { static_cast<void>(sizeof owner); }
template <class Owner>
[[maybe_unused, nodiscard]] Owner give_back(Owner owner) noexcept { return owner; }
template <class Owner>
[[maybe_unused, nodiscard]] Owner pass(Wrap<Owner>& scratch, Owner owner) noexcept { ++scratch.mark; return owner; }
template <class Owner>
[[maybe_unused, nodiscard]] Owner run_step(Wrap<Owner>& scratch, Owner owner) noexcept {
    scratch.owner = make<Owner>();
    return owner;
}
template <class Owner>
[[maybe_unused, nodiscard]] Owner trade(Owner& target, Owner owner) noexcept {
    return std::exchange(target, std::move(owner));
}
template <class Owner>
[[maybe_unused]] void put_in_one(Owner& one, Owner& two, Owner given, bool is_first) noexcept {
    if (is_first) {
        one = std::move(given);
    } else {
        two = std::move(given);
    }
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t read_and_end(View view, Owner& owner) noexcept {
    std::uint32_t const sum = sum_of(view);
    owner = make<Owner>();
    return sum;
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t end_and_read(View view, Owner& owner) noexcept {
    owner = make<Owner>();
    return sum_of(view);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t read_beside(View view, Owner owner) noexcept {
    static_cast<void>(sizeof owner);
    return sum_of(view);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t end_the_value_and_read(Owner owner, View view) noexcept {
    owner = Owner{};
    return sum_of(view);
}
template <class Owner>
[[maybe_unused]] void swap_times(Owner& one, Owner& two, std::uint32_t times) noexcept {
    for (std::uint32_t turn = 0; turn < times; ++turn)
        fc::swap(one, two);
}
template <class Owner>
[[maybe_unused]] void swap_and_end(Owner& one, Owner& two) noexcept {
    fc::swap(one, two);
    one = make<Owner>();
}
template <class Owner>
[[maybe_unused]] void swap_and_take(Owner& one, Owner& two) noexcept {
    fc::swap(one, two);
    take(std::move(one));
    one = make<Owner>();
}
template <class Owner>
[[maybe_unused]] void put_over_and_end(Owner& one, Owner& two) noexcept {
    one = std::move(two);
    one = make<Owner>();
    two = make<Owner>();
}
template <class Owner>
[[maybe_unused]] void put_first(Duo<Owner> both, Owner& home) noexcept { home = std::move(both.first); }
[[maybe_unused]] void turn_members(Two& two) noexcept {
    View const kept = two.first;
    two.first = two.second;
    two.second = kept;
}
template <class Owner>
[[maybe_unused]] void swap_when(Owner& one, Owner& two, bool is_on) noexcept {
    Owner held = std::move(one);
    if (is_on) {
        one = std::move(two);
        two = std::move(held);
    } else {
        one = std::move(held);
    }
}
template <class Owner>
[[maybe_unused]] void try_out(Owner& one, Owner& two, bool is_on) noexcept {
    Owner held = std::move(one);
    if (is_on) {
        two = std::move(held);
        one = make<Owner>();
        return;
    }
    one = std::move(held);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_copy(View const& view, Owner& owner) noexcept {
    View const kept = view;
    owner = make<Owner>();
    return sum_of(kept);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_member(Snap const& snap, Owner& owner) noexcept {
    View const kept = snap.view;
    owner = make<Owner>();
    return sum_of(kept);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_store(View view, Owner& owner, Snap& snap) noexcept {
    snap.view = view;
    owner = make<Owner>();
    return sum_of(snap.view);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_part(View view, Owner& owner, Owner& other) noexcept {
    Two const parts = Two{view.prefix_up_to(2), view.suffix_after(2)};
    owner = make<Owner>();
    static_cast<void>(sizeof other);
    return sum_of(parts.first) + sum_of(parts.second);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t pass_on(View const& view, Owner& owner) noexcept {
    return end_and_read(view, owner);
}
template <class Body, class... Arguments>
[[maybe_unused, nodiscard]] std::uint32_t forward_to(Body const& body, Arguments&&... arguments) noexcept {
    return body(std::forward<Arguments>(arguments)...);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_by_a_ref(View view, Owner& owner) noexcept {
    return [](View given, auto target) noexcept {
        *target = make<Owner>();
        return sum_of(given);
    }(view, fc::to(owner));
}
template <class Body>
[[maybe_unused, nodiscard]] std::uint32_t run_then_read(Body const& body, View view) noexcept {
    body();
    return sum_of(view);
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_by_a_closure(View view, Owner& owner) noexcept {
    return run_then_read([&owner]() noexcept { owner = make<Owner>(); }, view);
}
struct Reader final {
    View view{};
    template <class Owner>
    [[nodiscard]] std::uint32_t late_read(Owner& owner) const noexcept {
        owner = make<Owner>();
        return sum_of(view);
    }
};
struct LastRead final {
    View view{};
    std::uint32_t& target;
    LastRead(View given, std::uint32_t& out) noexcept : view{given}, target{out} {}
    ~LastRead() noexcept { target = sum_of(view); }
    LastRead(LastRead const&) = delete("one object reads one time");
    LastRead& operator=(LastRead const&) = delete("one object reads one time");
};
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t late_destructor(View view, Owner& owner) noexcept {
    std::uint32_t sum = 0;
    {
        LastRead const last{view, sum};
        owner = make<Owner>();
    }
    return sum;
}
template <class Owner>
[[maybe_unused, nodiscard]] fc::Box<Owner> make_box() noexcept {
    return fc::mint_box<Owner>(eff::testing::test().alloc, make<Owner>());
}
template <class First, class Second>
[[maybe_unused]] void run_last_first(First first, Second second) noexcept {
    second();
    first();
}
template <class First, class Second>
[[maybe_unused]] void run_in_order(First first, Second second) noexcept {
    first();
    second();
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t end_box_and_look(Owner const& object, fc::Box<Owner>& box) noexcept {
    box = make_box<Owner>();
    return sum_of(view_of(object));
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t look_and_end_box(Owner const& object, fc::Box<Owner>& box) noexcept {
    std::uint32_t const sum = sum_of(view_of(object));
    box = make_box<Owner>();
    return sum;
}
template <class Owner>
[[maybe_unused, nodiscard]] std::uint32_t write_box_and_look(Owner& object, fc::Box<Owner>& box) noexcept {
    *box = make<Owner>();
    return sum_of(view_of(object));
}
}  // namespace

"""

REGION_PRELUDE = """// Random programs with regions and Views of their runs.
#include <fixy/Core.h>
#include <fixy/OwnedRegion.h>
#include <foundation/Linear.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {
struct RunTag final {
    using permission_row = ::foundation::effects::Row<>;
};
using Region = ::fixy::OwnedRegion<std::uint32_t, RunTag>;
using View = ::fixy::View<std::uint32_t const>;
}  // namespace

// The functions with no body stand for the ones of a different unit.
void hand_on(Region region) noexcept;
[[nodiscard]] Region pass_on(Region region) noexcept;
[[nodiscard]] Region pass_value_first(Region region, View view) noexcept;
[[nodiscard]] Region pass_view_first(View view, Region region) noexcept;
void write_run(Region& region) noexcept;

namespace {
[[maybe_unused, nodiscard]] std::size_t size_of(View view) noexcept { return view.size(); }
[[maybe_unused]] void end(Region region) noexcept { ::foundation::linear::drop(std::move(region).release()); }
[[maybe_unused, nodiscard]] Region give_back(Region region) noexcept { return region; }
[[maybe_unused, nodiscard]] Region take_value_first(Region region, View view) noexcept {
    static_cast<void>(view.size());
    return region;
}
[[maybe_unused, nodiscard]] Region take_view_first(View view, Region region) noexcept {
    static_cast<void>(view.size());
    return region;
}
}  // namespace

"""

MAIN = """
int main(int count, char** words) {
    static_cast<void>(count);
    int which = 0;
    for (char const* at = words[1]; *at != '\\0'; ++at)
        which = which * 10 + (*at - '0');
    switch (which) {
%s        default: return 9;
    }
}
"""


@dataclass
class Model:
    """The storage of each name of a program: the number of a block, or None for an owner or a View with none."""

    blocks: int = 0
    ended: set[int] = field(default_factory=set)
    names: dict[str, int | None] = field(default_factory=dict)
    listed: list[int] = field(default_factory=list)
    views: dict[str, int | None] = field(default_factory=dict)
    is_stale: bool = False

    def make(self, name: str) -> None:
        """Give the owner `name` a new block, and end the one that it had."""
        self.end(name)
        self.blocks += 1
        self.names[name] = self.blocks

    def end(self, name: str) -> None:
        """End the block of the owner `name`, which then has none."""
        block = self.names.get(name)
        if block is not None:
            self.ended.add(block)
        self.names[name] = None

    def move(self, source: str, target: str) -> None:
        """Move the block of `source` to `target`, and end the one that `target` had."""
        block, self.names[source] = self.names.get(source), None
        self.end(target)
        self.names[target] = block

    def exchange(self, kept: str, given: str) -> None:
        """Give the block of `given` to `kept`, and the old one of `kept` to `given`."""
        self.names[kept], self.names[given] = self.names.get(given), self.names.get(kept)

    def read(self, view: str) -> None:
        """Read the View `view`, which is stale when its block ended."""
        block = self.views.get(view)
        self.is_stale = self.is_stale or (block is not None and block in self.ended)

    def end_list(self) -> None:
        """End each element of the list."""
        self.ended.update(self.listed)
        self.listed.clear()


@dataclass(frozen=True)
class Program:
    """One program: its name, its lines and the answers of the model."""

    name: str
    lines: tuple[str, ...]
    is_stale: bool
    has_regions: bool = False
    is_guessed: bool = False
    steps: frozenset[str] = frozenset()

    def text(self) -> str:
        """Return the function of the program."""
        body = "\n    ".join(self.lines)
        if self.has_regions:
            return (
                f"void {self.name}(Region one, Region two) noexcept {{\n    View early{{}};\n    View late{{}};\n"
                f"    {body}\n}}\n"
            )
        return (
            f"[[nodiscard]] std::uint32_t {self.name}() noexcept {{\n    std::uint32_t sink = 0;\n"
            f"    O one{{}};\n    O two{{}};\n    ::fixy::FixedList<O, {LIST_MAXIMUM}> list{{}};\n    Wrap<O> scratch{{}};\n"
            f"    View early{{}};\n    View late{{}};\n    {body}\n    return sink;\n}}\n"
        )


class Writer:
    """The writer of one program: each method adds one step, and tells the model what it does."""

    def __init__(self, source: random.Random, is_guessed: bool = False) -> None:
        """Start with two owners that have storage.  With `is_guessed`, the program gets the guessed steps too."""
        self.source = source
        self.is_guessed = is_guessed
        self.model = Model()
        self.lines: list[str] = []
        self.used: set[str] = set()
        self.has_holders = False
        for name in ("one", "two"):
            self.model.make(name)
            self.lines.append(f"{name} = make<O>();")

    def view(self) -> None:
        """Take a View of an owner with storage, in one of the forms."""
        full = [name for name in ("one", "two") if self.model.names[name] is not None]
        if not full:
            return
        owner, view = self.source.choice(full), self.source.choice(("early", "late"))
        other = "two" if owner == "one" else "one"
        form = self.source.choice(
            (
                f"view_of({owner})",
                f"Snap{{view_of({owner}), 1U}}.view",
                f"snap_of({owner}).view",
                f"Two{{view_of({owner}), view_of({other})}}.first",
                f"Two{{view_of({other}), view_of({owner})}}.second",
                f'::fixy::some(snap_of({owner})).expect("full").view',
                f"Lender{{view_of({owner})}}.look()",
                f"Two const pair{{view_of({other}), view_of({owner})}}; {view} = pair.second;",
                f"Two pair{{view_of({other}), view_of({other})}}; pair.first = view_of({owner}); {view} = pair.first;",
                f"Lender const lender{{view_of({owner})}}; {view} = lender.look();",
                (
                    f"auto const [seen, mark] = fc::Record<View, std::uint32_t>{{view_of({owner}), 3U}}; "
                    f"static_cast<void>(mark); {view} = seen;"
                ),
                (
                    f"auto const [first, second] = Two{{view_of({owner}), view_of({other})}}; "
                    f"static_cast<void>(second); {view} = first;"
                ),
                *self.views_through_a_ref(owner, view),
            )
        )
        is_guess = self.is_guessed and self.source.random() < 0.4
        if is_guess:
            form = self.guessed_view(owner, other, view)
        name = "View of a member that the walk guesses" if is_guess else "View"
        self.use("View through a temporary Ref" if "fc::to(" in form else name)
        self.lines.append(f"{{ {form} }}" if form.endswith(";") else f"{view} = {form};")
        self.model.views[view] = self.model.names[owner]
        if is_guess and self.source.random() < 0.5:
            self.fill(owner)

    @staticmethod
    def views_through_a_ref(owner: str, view: str) -> tuple[str, ...]:
        """Return the forms that take `view` through a temporary Ref to a holder of `owner`, and give the owner back."""
        wrap = f"Wrap<O> wrap{{std::move({owner}), 1U}};"
        box = f"auto box = fc::mint_box<Wrap<O>>(eff::testing::test().alloc, Wrap<O>{{std::move({owner}), 1U}});"
        return (
            f"{wrap} {view} = view_of(fc::to(wrap)->owner); {owner} = std::move(wrap.owner);",
            f"{wrap} {view} = view_of((*fc::to(wrap)).owner); {owner} = std::move(wrap.owner);",
            f"{box} {view} = view_of(fc::to(*box)->owner); {owner} = std::move(box->owner);",
        )

    def guessed_view(self, owner: str, other: str, view: str) -> str:
        """Return lines that take `view` of `owner` out of an object whose members the walk does not tell apart."""
        both = f"Two{{view_of({other}), view_of({owner})}}"
        return self.source.choice(
            (
                f"Three const three{{{both}, view_of({other})}}; {view} = three.second;",
                f"Three const three{{{both}, view_of({other})}}; Two const part = three; {view} = part.second;",
                f"Two pair = {both}; turn_members(pair); {view} = pair.first;",
                (
                    f"Two pair = {both}; auto const turn = [&pair]() noexcept {{ turn_members(pair); }}; turn(); "
                    f"{view} = pair.first;"
                ),
                f"Two pair = {both}; fc::swap(pair.first, pair.second); {view} = pair.first;",
                f"Two pair = {both}; Two const& name = pair; pair.first = pair.second; {view} = name.first;",
                f"Two pair = {both}; Two const& name = pair; turn_members(pair); {view} = name.first;",
                f"Two pair = {both}; Two const* const name = &pair; turn_members(pair); {view} = name->first;",
                f"Two pair = {both}; View const& name = pair.first; pair.first = pair.second; {view} = name;",
                (
                    f"Two pair = {both}; auto const read = [&name = pair.first]() noexcept {{ return name; }}; "
                    f"turn_members(pair); {view} = read();"
                ),
                (
                    f"Two pair = {both}; auto const& [name, more] = pair; turn_members(pair); "
                    f"static_cast<void>(more); {view} = name;"
                ),
                f"Cell const cell{{.first = view_of({owner})}}; {view} = cell.second;",
                (
                    f"Turned const from{{view_of({owner}), view_of({other})}}; Turned const copy = from; "
                    f"{view} = copy.second();"
                ),
                (
                    f"auto const [pair, mark] = fc::Record<Two, std::uint32_t>{{{both}, 3U}}; "
                    f"static_cast<void>(mark); {view} = pair.second;"
                ),
            )
        )

    def step(self) -> None:
        """Add one step that each owner of it can take."""
        model, source = self.model, self.source
        full = [name for name in ("one", "two") if model.names[name] is not None]
        name = source.choice(full) if full else ""
        other = "two" if name == "one" else "one"
        view = source.choice(("early", "late"))
        if self.is_guessed and full and source.random() < 0.5:
            if len(full) == 2 and source.random() < 0.6:
                self.change_both(name, other)
            else:
                self.read_late(name, other, view)
            return
        if source.random() < LIST_SHARE:
            self.run_list()
            return
        if source.random() < HOLDER_SHARE:
            self.run_holders()
            return
        steps: list[tuple[str, Callable[[], None]]] = [
            ("new owner", self.new_owner),
            ("clear of the list", self.clear),
        ]
        if len(full) == 2:
            steps += [
                ("exchange", lambda: self.exchange(name, other)),
                ("assignment", lambda: self.assign(name, other)),
                ("swap", lambda: self.swap(name, other)),
            ]
        if full:
            steps += [
                ("end in a call", lambda: self.end(name, f"take(std::move({name}));")),
                (
                    "end in an aggregate",
                    lambda: self.end(name, f"{{ Wrap<O> wrap{{std::move({name}), 1U}}; static_cast<void>(wrap); }}"),
                ),
                (
                    "end in a Record",
                    lambda: self.end(
                        name, f"static_cast<void>(fc::Record<O, std::uint32_t>{{std::move({name}), 3U}});"
                    ),
                ),
                ("back from a call", lambda: self.keep(f"{name} = give_back(std::move({name}));")),
                (
                    "back from an aggregate",
                    lambda: self.keep(f"{{ Wrap<O> wrap{{std::move({name}), 1U}}; {name} = std::move(wrap.owner); }}"),
                ),
                ("back beside a holder", lambda: self.keep(f"{name} = pass(scratch, std::move({name}));")),
                (
                    "back beside a holder that changes",
                    lambda: self.keep(f"{{ Wrap<O> inner{{}}; {name} = run_step(inner, std::move({name})); }}"),
                ),
                (
                    "back from an inner list",
                    lambda: self.keep(
                        f"{{ ::fixy::FixedList<O, 2> inner{{}}; "
                        f'static_cast<void>(inner.append(std::move({name})).expect("room")); '
                        f'{name} = inner.take_last().expect("one"); }}'
                    ),
                ),
                (
                    "end in an inner list",
                    lambda: self.end(
                        name,
                        f"{{ ::fixy::FixedList<O, 2> inner{{}}; "
                        f'static_cast<void>(inner.append(std::move({name})).expect("room")); }}',
                    ),
                ),
                (
                    "back from a closure",
                    lambda: self.keep(
                        f"{{ auto body = [own = std::move({name})]() mutable noexcept {{ return std::move(own); }}; "
                        f"{name} = body(); }}"
                    ),
                ),
                (
                    "end in a binding of a Record",
                    lambda: self.end(
                        name,
                        f"{{ auto const [own, mark] = fc::Record<O, std::uint32_t>{{std::move({name}), 3U}}; "
                        "static_cast<void>(own); static_cast<void>(mark); }",
                    ),
                ),
                (
                    "end in a binding of an aggregate",
                    lambda: self.end(
                        name,
                        f"{{ auto [own, mark] = Wrap<O>{{std::move({name}), 3U}}; static_cast<void>(mark); "
                        "take(std::move(own)); }",
                    ),
                ),
                (
                    "back from a binding",
                    lambda: self.keep(
                        f"{{ auto [own, mark] = fc::Record<O, std::uint32_t>{{std::move({name}), 3U}}; "
                        f"static_cast<void>(mark); {name} = std::move(own); }}"
                    ),
                ),
                (
                    "end in a named Box",
                    lambda: self.end(
                        name,
                        f"{{ auto const box = fc::mint_box<O>(eff::testing::test().alloc, std::move({name})); "
                        "static_cast<void>(box); }",
                    ),
                ),
                (
                    "end in one of two homes",
                    lambda: self.end(
                        name,
                        f"{{ O first{{}}; O second{{}}; put_in_one(first, second, std::move({name}), "
                        f"{source.choice(('true', 'false'))}); }}",
                    ),
                ),
                (
                    "back from one of two homes",
                    lambda: self.keep(
                        f"{{ O first{{}}; O second{{}}; put_in_one(first, second, std::move({name}), true); "
                        f"{name} = std::move(first); }}"
                    ),
                ),
                ("step that changes a holder", lambda: self.run_step(name)),
                ("move into a holder", lambda: self.stash(name)),
                ("closure with the owner and a View", lambda: self.closure(name, view)),
                ("call with the owner and a View", lambda: self.give_both(name, view)),
                ("object of a Box", lambda: self.look_behind_box(name)),
                ("owner in a place", lambda: self.visit_place(name, view, is_listed=False)),
            ]
            if model.views.get(view) is not None:
                steps.append(("loop over a View", lambda: self.loop(name, view)))
            append = "append to the full list" if len(model.listed) == LIST_MAXIMUM else "append to the list"
            steps.append((append, lambda: self.append(name)))
        if model.listed:
            steps += [
                ("take from the list", lambda: self.take_last(source.choice(("one", "two")))),
                (
                    "owner from the list in a place",
                    lambda: self.visit_place(source.choice(("one", "two")), view, is_listed=True),
                ),
            ]
        if model.names.get("scratch") is not None:
            steps += [
                ("end of a holder", self.end_scratch),
                ("move out of a holder", lambda: self.unstash(source.choice(("one", "two")))),
            ]
        name_of_step, add = source.choice(steps)
        self.use(name_of_step)
        add()

    def use(self, name: str) -> None:
        """Note that the program has the step `name`, which must stand in STEPS, so the report shows a step with no program."""
        if name not in STEPS:
            raise KeyError(f"STEPS has no row for the step {name!r}. Add the name there.")
        self.used.add(name)

    def new_owner(self) -> None:
        """Assign a new owner over an old one."""
        self.fill(self.source.choice(("one", "two")))

    def fill(self, name: str) -> None:
        """Give `name` a new owner, which ends the old one."""
        self.lines.append(f"{name} = make<O>();")
        self.model.make(name)

    def keep(self, line: str) -> None:
        """Add a line that gives the owner back to its name."""
        self.lines.append(line)

    def end(self, name: str, line: str) -> None:
        """Add a line that ends the owner of `name`."""
        self.lines.append(line)
        self.model.end(name)

    def exchange(self, name: str, other: str) -> None:
        """Let two owners take turns."""
        door = self.source.choice(("std::exchange", "trade<O>"))
        self.lines.append(f"{name} = {door}({other}, std::move({name}));")
        self.model.exchange(name, other)

    def swap(self, name: str, other: str) -> None:
        """Let a callee change two owners by a reference."""
        self.lines.append(f"{self.source.choice(('fc::swap', 'std::swap'))}({name}, {other});")
        self.model.exchange(name, other)

    def change_both(self, name: str, other: str) -> None:
        """Let a callee or a loop move two owners, and end one of them."""
        door = self.source.choice(
            (
                "loop",
                "swap_times",
                "swap_and_end",
                "swap_and_take",
                "put_over_and_end",
                "put_first",
                "swap_when",
                "try_out",
                "part",
            )
        )
        self.use(f"two owners: {door}")
        times = self.source.randint(0, 3)
        if door in ("swap_when", "try_out"):
            is_on = self.source.random() < 0.5
            self.lines.append(f"{door}({name}, {other}, {'true' if is_on else 'false'});")
            if is_on and door == "swap_when":
                self.model.exchange(name, other)
            elif is_on:
                self.model.move(name, other)
                self.model.make(name)
            if self.source.random() < 0.5:
                self.fill(self.source.choice((name, other)))
            return
        if door == "part":
            self.take_part(name, other)
            return
        if door == "put_first":
            words = f"Duo<O>{{std::move({name}), std::move({other})}}"
            self.lines.append(f"{{ O home{{}}; put_first({words}, home); {name} = std::move(home); }}")
            self.model.end(other)
            return
        if door == "loop":
            self.lines.append(f"for (std::uint32_t turn = 0; turn < {times}U; ++turn) {{ fc::swap({name}, {other}); }}")
        else:
            self.lines.append(f"{door}({name}, {other}{f', {times}U' if door == 'swap_times' else ''});")
        if door in ("loop", "swap_times"):
            if times % 2 == 1:
                self.model.exchange(name, other)
        elif door == "put_over_and_end":
            self.model.move(other, name)
            self.model.make(name)
            self.model.make(other)
        else:
            self.model.exchange(name, other)
            self.model.make(name)

    def take_part(self, name: str, other: str) -> None:
        """Move both owners into one named object, and take one of them out again.  The object ends with the other one."""
        is_first = self.source.random() < 0.5
        part = 0 if is_first else 1
        form = self.source.choice(
            (
                (
                    f"fc::Record<O, O> pack{{std::move({name}), std::move({other})}}; "
                    f"{name} = std::move(pack.at(fc::index<{part}>()));"
                ),
                (
                    f"std::pair<O, O> pack{{std::move({name}), std::move({other})}}; "
                    f"{name} = std::move(pack.{'first' if is_first else 'second'});"
                ),
                (
                    f"std::tuple<O, O> pack{{std::move({name}), std::move({other})}}; "
                    f"{name} = std::move(std::get<{part}>(pack));"
                ),
                (
                    f"Duo<O> pack{{std::move({name}), std::move({other})}}; "
                    f"{name} = std::move(pack.{'first' if is_first else 'second'});"
                ),
            )
        )
        self.lines.append(f"{{ {form} }}")
        if not is_first:
            self.model.exchange(name, other)
        self.model.end(other)

    def read_late(self, name: str, other: str, view: str) -> None:
        """Give a View and an owner to a callee that ends the owner and then reads the View by a name of its own.

        The caller drops the View after that, so no later read shows the same defect.
        """
        form = self.source.choice(
            (
                f"sink += late_copy({view}, {name});",
                f"{{ Snap const snap{{{view}, 1U}}; sink += late_member(snap, {name}); }}",
                f"{{ Snap snap{{}}; sink += late_store({view}, {name}, snap); }}",
                f"sink += late_part({view}, {name}, {other});",
                f"sink += pass_on({view}, {name});",
                (
                    f"sink += forward_to([](View given, O& owner) noexcept {{ return end_and_read(given, owner); }}, "
                    f"{view}, {name});"
                ),
                f"sink += late_by_a_ref({view}, {name});",
                f"sink += late_by_a_closure({view}, {name});",
                f"{{ Reader const reader{{{view}}}; sink += reader.late_read({name}); }}",
                f"sink += late_destructor({view}, {name});",
            )
        )
        self.use("late read by a name of the callee")
        self.lines += [form, f"{view} = View{{}};"]
        self.model.make(name)
        self.model.read(view)
        self.model.views[view] = None

    def give_both(self, name: str, view: str) -> None:
        """Give a View and an owner to one call, whose body reads first or ends the owner first.

        The plugin refuses each call that ends an owner beside its View, also when the body reads first.  So only a
        guessed program has that one.
        """
        doors = ("end_and_read", "read_beside", "end_the_value_and_read")
        door = self.source.choice((*doors, "read_and_end") if self.is_guessed else doors)
        if door == "read_and_end":
            self.model.read(view)
            self.model.make(name)
        elif door == "end_and_read":
            self.model.make(name)
            self.model.read(view)
        elif door == "read_beside":
            self.model.read(view)
            self.model.end(name)
        else:
            self.model.end(name)
            self.model.read(view)
        words = {
            "read_beside": f"{view}, std::move({name})",
            "end_the_value_and_read": f"std::move({name}), {view}",
        }.get(door, f"{view}, {name}")
        self.lines.append(f"sink += {door}({words});")

    def loop(self, name: str, view: str) -> None:
        """Copy the elements of a View in a loop, whose body can give an owner a new value."""
        self.model.read(view)
        body = "sink += word;"
        if self.source.random() < 0.5:
            body += f" {name} = make<O>();"
            self.model.make(name)
            self.model.read(view)
        self.lines.append(f"for (std::uint32_t const word : {view}) {{ {body} }}")

    def assign(self, name: str, other: str) -> None:
        """Move one owner over the other one."""
        self.lines.append(f"{name} = std::move({other});")
        self.model.move(other, name)

    def run_step(self, name: str) -> None:
        """Give the owner to a step that ends the scratch owner and gives the owner back."""
        self.lines.append(f"{name} = run_step(scratch, std::move({name}));")
        self.model.make("scratch")

    def stash(self, name: str) -> None:
        """Move the owner into the scratch owner."""
        self.lines.append(f"scratch.owner = std::move({name});")
        self.model.move(name, "scratch")

    def end_scratch(self) -> None:
        """End the scratch owner by an assignment."""
        self.lines.append("scratch.owner = O{};")
        self.model.end("scratch")

    def unstash(self, name: str) -> None:
        """Take the scratch owner out by an exchange."""
        self.lines.append(f"{name} = std::exchange(scratch.owner, O{{}});")
        self.model.move("scratch", name)

    def append(self, name: str) -> None:
        """Move the owner into the list.  A full list ends the owner that it refuses."""
        if len(self.model.listed) == LIST_MAXIMUM:
            self.use("append to the full list")
            self.end(name, f"static_cast<void>(list.append(std::move({name})));")
            return
        self.use("append to the list")
        self.lines.append(f'static_cast<void>(list.append(std::move({name})).expect("room"));')
        block = self.model.names[name]
        self.model.names[name] = None
        if block is not None:
            self.model.listed.append(block)

    def run_list(self) -> None:
        """Add a row of doors of the list, so the program reaches a full list and a take after it."""
        for _ in range(self.source.randint(2, 6)):
            full = [name for name in ("one", "two") if self.model.names[name] is not None]
            if full and self.source.random() < 0.4:
                self.view()
            view = self.source.choice(("early", "late"))
            if self.source.random() < PLACE_SHARE and (full or self.model.listed):
                is_listed = bool(self.model.listed) and (not full or self.source.random() < 0.5)
                self.use("owner from the list in a place" if is_listed else "owner in a place")
                self.visit_place(self.source.choice(("one", "two") if is_listed else full), view, is_listed)
            elif self.model.listed and self.source.random() < 0.4:
                self.take_last(self.source.choice(("one", "two")))
            elif full:
                self.append(self.source.choice(full))
            else:
                self.new_owner()

    def run_holders(self) -> None:
        """Add a row of calls with two holders: the first one gets a View, and a later call stores it in the second one or not.

        An owner can get a new value between two calls and before the last line, which reads the second holder.  A call
        that gets a holder with a stale View is a use for the plugin.  So before the call the first holder then gets a
        View again, and the second one an empty value.
        """
        model, source = self.model, self.source
        if not self.has_holders:
            self.has_holders = True
            self.lines.append("Keeper keeper{}; Taker taker{};")
        for _ in range(source.randint(1, 3)):
            full = [name for name in ("one", "two") if model.names[name] is not None]
            if not full:
                self.fill("one")
                full = ["one"]
            kept = model.views.get("keeper")
            if kept is None or kept in model.ended or source.random() < 0.3:
                owner = source.choice(full)
                self.lines.append(f"keeper = Keeper{{}}; keeper.keep(view_of({owner}));")
                model.views["keeper"] = model.names[owner]
            is_stored = source.random() < 0.5
            self.use("second holder gets the View" if is_stored else "second holder gets nothing")
            if is_stored or source.random() < 0.6 or model.views.get("taker") in model.ended:
                self.lines.append("taker = Taker{};")
                model.views["taker"] = None
            if is_stored:
                self.lines.append(source.choice(("taker.take_from(keeper);", "hand_over(keeper, taker);")))
                model.views["taker"] = model.views["keeper"]
            else:
                self.lines.append(source.choice(("taker.add_from(keeper);", "look_at_both(keeper, taker);")))
            if source.random() < 0.5:
                self.new_owner()
        self.lines.append("sink += sum_of(taker.view) + taker.sum;")
        model.read("taker")

    def take_last(self, name: str) -> None:
        """Move the last element of the list to a name."""
        self.use("take from the list")
        self.lines.append(f'{name} = list.take_last().expect("one");')
        block = self.model.listed.pop()
        self.model.end(name)
        self.model.names[name] = block

    def visit_place(self, name: str, view: str, is_listed: bool) -> None:
        """Move an owner into a place and out of it again, to `name` or to the list, and then end the place.

        With `is_listed`, the last element of the list is the owner, and else `name` is.  The place gets the owner at its
        start or by an assignment.  The View `view` can start in the place.
        """
        model, source = self.model, self.source
        declared, inside = source.choice(PLACES + GUESSED_PLACES if self.is_guessed else PLACES)
        given = 'list.take_last().expect("one")' if is_listed else f"std::move({name})"
        if inside in OWN_DOORS or source.random() < 0.5:
            lines = [declared.replace("OWNER", given)]
        else:
            lines = [declared.replace("OWNER", "O{}"), f"{inside} = {given};"]
        if is_listed:
            block: int | None = model.listed.pop()
        else:
            block, model.names[name] = model.names[name], None
        if inside and source.random() < 0.7:
            self.use("View in a place")
            lines.append(f"{view} = view_of({inside});")
            model.views[view] = block
        if block is not None and len(model.listed) < LIST_MAXIMUM and source.random() < 0.3:
            self.use("owner from a place to the list")
            leaves = OWN_DOORS.get(inside, f"std::move({inside})")
            lines.append(f'static_cast<void>(list.append({leaves}).expect("room"));')
            model.listed.append(block)
        else:
            by_name = source.choice((f"std::move({inside})", f"std::exchange({inside}, O{{}})"))
            leaves = OWN_DOORS.get(inside, by_name)
            lines.append(f"{name} = {leaves};")
            model.end(name)
            model.names[name] = block
        self.lines.append(f"{{ {' '.join(lines)} }}")

    def clear(self) -> None:
        """End each element of the list."""
        self.lines.append("list.clear();")
        self.model.end_list()

    def closure(self, name: str, view: str) -> None:
        """Run a closure that has the owner and a View: it reads first, or it ends the owner first."""
        head = f"[seen = {view}, own = std::move({name})]() mutable noexcept"
        if self.source.random() < 0.5:
            body = f"{head} {{ std::uint32_t const sum = sum_of(seen); own = O{{}}; return sum; }}"
            self.model.read(view)
            self.model.end(name)
        else:
            body = f"{head} {{ own = O{{}}; return sum_of(seen); }}"
            self.model.end(name)
            self.model.read(view)
        form = self.source.choice(
            (
                f"auto body = {body}; sink += body();",
                f"Job job{{{body}}}; sink += job.go();",
                f"auto body = [inner = {body}]() mutable noexcept {{ return inner(); }}; sink += body();",
            )
        )
        self.lines.append(f"{{ {form} }}")

    def look_behind_box(self, name: str) -> None:
        """Move the owner into a Box and read it by a plain reference, beside an event on this Box or on a different one.

        The event ends the Box, ends the spare Box, or writes the object.  The storage of the object is a block of its
        own in the model.  Only a guessed program reads first and ends the Box in the same call.
        """
        event = self.source.choice(("end", "spare", "write"))
        is_read_first = self.is_guessed and self.source.random() < 0.3
        target = "spare" if event == "spare" else "box"
        change = "*box = make<O>();" if event == "write" else f"{target} = make_box<O>();"
        look = "sink += sum_of(view_of(object));"
        order = "run_in_order" if is_read_first else "run_last_first"
        door = {"write": "write_box_and_look"}.get(event, "look_and_end_box" if is_read_first else "end_box_and_look")
        form = self.source.choice(
            (
                f"{order}([&object, &sink]() noexcept {{ {look} }}, [&{target}]() noexcept {{ {change} }});",
                (
                    f"{order}([at = &object, &sink]() noexcept {{ sink += sum_of(view_of(*at)); }}, "
                    f"[&{target}]() noexcept {{ {change} }});"
                ),
                (
                    f"auto const both = [&object, &{target}, &sink]() noexcept "
                    f"{{ {f'{look} {change}' if is_read_first else f'{change} {look}'} }}; both();"
                ),
                f"sink += {door}(object, {target});",
                f"sink += {door}(*box, {target});",
                f"{look} {change}" if is_read_first else f"{change} {look}",
            )
        )
        self.lines.append(
            f"{{ auto box = fc::mint_box<O>(eff::testing::test().alloc, std::move({name})); auto spare = make_box<O>(); "
            f"O& object = *box; static_cast<void>(spare); static_cast<void>(object); {form} }}"
        )
        self.model.make("box")
        self.model.views["object"] = self.model.names["box"]
        if event == "end" and not is_read_first:
            self.model.end("box")
        self.model.read("object")
        self.model.end("box")
        self.model.end(name)


def write_program(name: str, source: random.Random, is_guessed: bool = False) -> Program:
    """Return one random program with the answers of the model."""
    writer = Writer(source, is_guessed)
    writer.view()
    for _ in range(source.randint(1, 5)):
        writer.step()
        if source.random() < 0.3:
            writer.view()
    for view in ("early", "late"):
        writer.lines.append(f"sink += sum_of({view});")
        writer.model.read(view)
    return Program(
        name, tuple(writer.lines), writer.model.is_stale, is_guessed=is_guessed, steps=frozenset(writer.used)
    )


def write_region_program(name: str, source: random.Random) -> Program:
    """Return a random program with two regions, whose answer the model tells."""
    model = Model(blocks=2, names={"one": 1, "two": 2}, views={"early": None, "late": None})
    lines: list[str] = []
    used: set[str] = set()
    is_refused = False
    for turn in range(source.randint(3, 9)):
        owner = source.choice([name for name, block in model.names.items() if block is not None])
        view = source.choice(["early", "late"])
        after = f"after_{turn}"
        step = source.choice(["view", "view", "rename", "back", "beside", "beside", "write", "read", "end"])
        used.add(f"region: {step}")
        if step == "view":
            lines.append(f"{view} = ::fixy::mint_borrowed({owner});")
            model.views[view] = model.names[owner]
        elif step in ("rename", "back"):
            door = source.choice(["give_back", "pass_on"])
            value = f"std::move({owner})" if step == "rename" else f"{door}(std::move({owner}))"
            lines.append(f"Region {after} = {value};")
            model.move(owner, after)
        elif step == "beside":
            door = source.choice(["take", "pass"])
            is_value_first = source.random() < 0.5
            words = [f"std::move({owner})", view] if is_value_first else [view, f"std::move({owner})"]
            order = "value_first" if is_value_first else "view_first"
            lines.append(f"Region {after} = {door}_{order}({', '.join(words)});")
            model.read(view)
            is_refused = is_refused or model.views[view] == model.names[owner]
            model.move(owner, after)
        elif step == "write":
            lines.append(f"write_run({owner});")
        elif step == "read":
            lines.append(f"static_cast<void>(size_of({view}));")
            model.read(view)
        elif sum(block is not None for block in model.names.values()) > 1:
            lines.append(f"{source.choice(['end', 'hand_on'])}(std::move({owner}));")
            model.end(owner)
    for view in ("early", "late"):
        lines.append(f"static_cast<void>(size_of({view}));")
        model.read(view)
    lines.extend(f"end(std::move({name}));" for name, block in model.names.items() if block is not None)
    return Program(name, tuple(lines), model.is_stale or is_refused, has_regions=True, steps=frozenset(used))


def write_region_file(seed: int) -> tuple[str, list[Program]]:
    """Return the source of the region programs of one seed, and the programs."""
    source = random.Random(f"regions {seed}")
    programs = [write_region_program(f"region_{number}", source) for number in range(REGION_PROGRAMS)]
    return REGION_PRELUDE + "\n".join(program.text() for program in programs), programs


def write_file(seed: int) -> tuple[str, list[Program]]:
    """Return the source of one file and its programs, with root_witness as the last one (the root).

    The owner of an even seed is an array, and the one of an odd seed is a class with an array.
    """
    source = random.Random(seed)
    programs = [
        write_program(f"program_{number}", source, is_guessed=number >= PROGRAMS)
        for number in range(PROGRAMS + GUESSED_PROGRAMS)
    ]
    programs.append(Program("root_witness", ROOT_WITNESS, is_stale=False))
    owner = "Held" if seed % 2 else "Items"
    calls = "".join(
        f"        case {number}: return static_cast<int>({program.name}() & 1U);\n"
        for number, program in enumerate(programs)
    )
    functions = "\n".join(program.text() for program in programs)
    return f"{PRELUDE}using O = {owner};\n\n{functions}{MAIN % calls}", programs


@dataclass(frozen=True)
class Tools:
    """What the test needs of a build.

    `words` is a compile with no plugin, and `arguments` holds the arguments of the plugin.  `directory` is the folder
    of the compile, `place` the one of the test, and `source` the one of the repository.
    """

    words: tuple[str, ...]
    arguments: tuple[str, ...]
    directory: str
    plugin: Path
    build: Path
    place: Path
    source: Path

    def root(self) -> Path:
        """Return the root for the plugin: the lowest folder that holds the repository and the programs."""
        return Path(os.path.commonpath((self.source, self.place)))

    def write_rules(self) -> None:
        """Write the rule table, which names the headers as layers and the programs as judged files."""
        paths = {
            "foundation": self.source / "include/foundation",
            "fixy": self.source / "include/fixy",
            "programs": self.place,
        }
        rows = {name: path.relative_to(self.root()).as_posix() for name, path in paths.items()}
        (self.place / RULES_NAME).write_text(RULE_TABLE.format(**rows), encoding="utf-8")


def read_tools(build: Path, plugin: Path | None, place: Path) -> Tools | None:
    """Return the tools of the test in the folder `place`, or None for a build with no AddressSanitizer or no plugin."""
    entry = next((entry for entry in compdb.entries(build) if entry.file.endswith(FLAGS_SOURCE)), None)
    if entry is None:
        return None
    given = list(entry.arguments) if entry.arguments else shlex.split(entry.command)
    loaded = next((word.removeprefix("-fplugin=") for word in given if word.startswith("-fplugin=")), None)
    root_option = f"{runner.PLUGIN_ARGUMENT}root="
    source = next((word.removeprefix(root_option) for word in given if word.startswith(root_option)), None)
    if loaded is None or source is None or "-fsanitize=address" not in given:
        return None
    words: list[str] = []
    is_value = False
    for word in given:
        if is_value:
            is_value = False
        elif word in ("-o", "-MF", "-MT", "-MQ"):
            is_value = True
        elif not (
            word in ("-c", "-MD", "-MMD", "-DCRUCIBLE_QUARANTINE_ACTIVE", "-fdiagnostics-color=always")
            or word.startswith(("-fplugin", "-Werror"))
            or word.endswith(FLAGS_SOURCE)
        ):
            words.append(word)
    kept = tuple(word for word in given if word.removeprefix(runner.PLUGIN_ARGUMENT).startswith(KEPT_ARGUMENTS))
    return Tools(
        (*words, "-w", "-fdiagnostics-color=never"),
        kept,
        entry.directory,
        plugin or Path(loaded),
        build,
        place.resolve(),
        Path(source).resolve(),
    )


def run(words: list[str], directory: str) -> subprocess.CompletedProcess[str]:
    """Run one command and return its result."""
    return subprocess.run(words, cwd=directory, capture_output=True, text=True, check=False, errors="replace")


def lines_of(programs: list[Program], text: str) -> list[tuple[int, int]]:
    """Return the first and the last line of each program in the source `text`."""
    found = []
    for program in programs:
        start = text[: text.index(f" {program.name}(")].count("\n") + 1
        found.append((start, start + program.text().count("\n")))
    return found


def refused_programs(
    tools: Tools, source: Path, spans: list[tuple[int, int]], texts: tuple[str, ...]
) -> set[int] | str:
    """Return the number of each program that the plugin refuses with one of `texts`, or a different error."""
    argument = runner.PLUGIN_ARGUMENT
    words = [
        *tools.words,
        "-DCRUCIBLE_QUARANTINE_ACTIVE",
        f"-fplugin={tools.plugin}",
        *tools.arguments,
        f"{argument}root={tools.root()}",
        f"{argument}rules={tools.place / RULES_NAME}",
        f"{argument}mode=error",
        "-fsyntax-only",
        str(source),
    ]
    done = run(words, tools.directory)
    refused: set[int] = set()
    for line in done.stderr.splitlines():
        match = re.search(rf"{re.escape(source.name)}:(\d+):\d+: error: (.*)", line)
        if match and any(text in match[2] for text in texts):
            refused.update(number for number, (first, last) in enumerate(spans) if first <= int(match[1]) <= last)
        elif (
            "internal compiler error" in line
            or "fatal error" in line
            or (" error: " in line and "quarantine: " not in line)
        ):
            return line[-400:]
    return refused


def stale_runs(tools: Tools, source: Path, count: int) -> set[int] | str:
    """Return the number of each program whose run is stale under AddressSanitizer, or the text of an error."""
    unit, program = source.with_suffix(".o"), source.with_suffix("")
    made = run([*tools.words, *RUN_FLAGS, "-c", "-o", str(unit), str(source)], tools.directory)
    if made.returncode != 0:
        return made.stderr[-1500:]
    libraries = [str(tools.build / name) for name in LIBRARIES]
    linked = run(
        [
            tools.words[0],
            "-fsanitize=address,undefined",
            "-pie",
            "-o",
            str(program),
            HEAP_DOOR,
            str(unit),
            "-Wl,--push-state,--whole-archive",
            str(tools.build / WHOLE_LIBRARY),
            "-Wl,--pop-state",
            "-Wl,--start-group",
            *libraries,
            "-Wl,--end-group",
        ],
        tools.directory,
    )
    if linked.returncode != 0:
        return linked.stderr[-1500:]

    def is_stale(number: int) -> bool | str:
        """Run one program, and return its answer or the text of an end of a different kind.

        The report holds addresses and no names.  The answer needs no name, and the search of the names in the debug
        data takes most of the time of a run with a report.
        """
        environment = {"ASAN_OPTIONS": "detect_leaks=0:detect_stack_use_after_return=1:symbolize=0"}
        ran = subprocess.run(
            [str(program), str(number)],
            capture_output=True,
            text=True,
            check=False,
            timeout=RUN_LIMIT_S,
            env=environment,
        )
        if "AddressSanitizer: heap-use-after-free" in ran.stderr:
            return True
        return False if ran.returncode in (0, 1) else f"program_{number} exits {ran.returncode}: {ran.stderr[:300]}"

    stale = set()
    with ThreadPoolExecutor(JOBS) as pool:
        for number, answer in enumerate(pool.map(is_stale, range(count))):
            if isinstance(answer, str):
                return answer
            if answer:
                stale.add(number)
    return stale


def count_steps(seeds: range) -> list[str]:
    """Return a line for each step: the programs that use it and the stale ones of them, from the rarest step on.

    A table of answers says little about a step that few programs use, so the report shows it.  Complexity: linear in the
    programs, which the function writes again.
    """
    programs = [one for seed in seeds for one in (*write_file(seed)[1], *write_region_file(seed)[1])]
    used = Counter(step for one in programs for step in one.steps)
    stale = Counter(step for one in programs if one.is_stale for step in one.steps)
    return [
        f"{used[step]:8} programs, {stale[step]:8} stale: {step}" for step in sorted(STEPS, key=lambda step: used[step])
    ]


def judge_file(tools: Tools, seed: int) -> tuple[list[str], int]:
    """Return the failures of one file, and the number of its stale programs."""
    folder = tools.place / f"seed-{seed}"
    folder.mkdir()
    text, programs = write_file(seed)
    source = folder / "programs.cpp"
    source.write_text(text, encoding="utf-8")
    with ThreadPoolExecutor(2) as pool:
        refusing = pool.submit(refused_programs, tools, source, lines_of(programs, text), (STALE_TEXT,))
        running = pool.submit(stale_runs, tools, source, len(programs))
        refused, stale = refusing.result(), running.result()
    for answer, side in ((refused, "the compile with the plugin"), (stale, "the compile and the run with no plugin")):
        if isinstance(answer, str):
            return [f"seed {seed}: {side} fails: {answer}"], 0
    failures = []
    for number, program in enumerate(programs):
        reasons = []
        if (number in stale) != program.is_stale:
            reasons.append(
                f"the model tells {'stale' if program.is_stale else 'right'}, and the run tells the opposite"
            )
        if number in refused and not program.is_stale and not program.is_guessed:
            reasons.append("the plugin refuses a right program")
        if number not in refused and program.is_stale:
            reasons.append("the plugin accepts a stale program")
        if reasons:
            shown = "\n        ".join(program.lines)
            failures.append(f"seed {seed}, {program.name}: {', and '.join(reasons)}\n        {shown}")
    for path in folder.rglob("programs*"):
        path.unlink()
    return failures + judge_regions(tools, seed, folder), len(stale)


def judge_regions(tools: Tools, seed: int, folder: Path) -> list[str]:
    """Return the failures of the region programs of one seed: each answer that is not the one of the model."""
    text, programs = write_region_file(seed)
    source = folder / "regions.cpp"
    source.write_text(text, encoding="utf-8")
    refused = refused_programs(tools, source, lines_of(programs, text), (STALE_TEXT, NAMES_TEXT))
    source.unlink()
    if isinstance(refused, str):
        return [f"seed {seed}: the compile of the regions with the plugin fails: {refused}"]
    failures = []
    for number, program in enumerate(programs):
        if (number in refused) != program.is_stale:
            reason = "refuses a right program" if number in refused else "accepts a wrong program"
            shown = "\n        ".join(program.lines)
            failures.append(f"seed {seed}, {program.name}: the plugin {reason}\n        {shown}")
    return failures


def main(argv: list[str]) -> int:
    """Judge the files of the seeds, and print each failure."""
    parser = argparse.ArgumentParser(
        prog="test_borrow_programs", description="random programs against the rule view-escape"
    )
    parser.add_argument("--files", type=int, default=DEFAULT_FILES, help="the number of files")
    parser.add_argument("--first", type=int, default=1, metavar="SEED", help="the seed of the first file")
    parser.add_argument("--plugin", type=Path, default=None, help="a plugin in place of the one of the build")
    parser.add_argument("--build-dir", type=Path, required=True, metavar="DIR", help="a build with AddressSanitizer")
    options = parser.parse_args(argv)
    build = options.build_dir.resolve()
    with tempfile.TemporaryDirectory(prefix="borrow-programs-", dir=build) as name:
        tools = read_tools(build, options.plugin, Path(name))
        if tools is None:
            check_report.write_line(
                f"{VOICE}: {options.build_dir} has no AddressSanitizer or no plugin, so no program runs"
            )
            return ExitCode.SKIPPED
        tools.write_rules()
        seeds = range(options.first, options.first + options.files)
        with ThreadPoolExecutor(JOBS) as pool:
            judged = list(pool.map(lambda seed: judge_file(tools, seed), seeds))
    failures = [text for found, _ in judged for text in found]
    for text in failures:
        check_report.write_line(f"{VOICE}: {text}", is_error=True)
    stale = sum(count for _, count in judged)
    check_report.write_line(f"{VOICE}: the steps of the programs\n" + "\n".join(count_steps(seeds)))
    check_report.write_line(
        f"{VOICE}: {options.files * (PROGRAMS + GUESSED_PROGRAMS)} programs of {options.files} seeds, "
        f"{stale} of them stale, "
        f"{options.files * REGION_PROGRAMS} programs with regions, {len(failures)} failures"
    )
    return ExitCode.FINDINGS if failures else ExitCode.OK
