"""The table of the later calls: programs in which a later call gets the holder of a View beside a second holder.

A first call stores a View of an owner in the object `first`.  A later call gets `first` and `second`, and its body
brings the View into `second`, or a plain pointer, or the address in two halves, or nothing.  Then the owner ends, and
the program reads `second`.  The plugin reads the bodies of the later call to tell if `second` has the View (carry.cpp).

Parts of a program
    way      how the body carries the View (WAYS).  A way with takes=False carries nothing.
    wrapper  what stands between the caller and the body, such as a lambda or a constructor (WRAPPERS)
    place    who calls the wrapper: the program itself or a callee of it (PLACES)
    store    how the first call stores the View (STORES)
    end      how the owner ends (ENDS)
    form     the order of the end and of the read (FORMS)
    The first row of each table is the plainest one.

Model
    A program is stale when its way takes the View and its form reads after the end.  The plugin must refuse each stale
    program.  It must accept a program that reads before the end, and one that gives `second` an empty value before the
    end.  With a way that takes nothing the proof of the plugin can fail, so the plugin may refuse such a program when
    it reads after the end.

Known gaps
    GAPS names each form of a stale program that the plugin accepts today, with its count in the share and in the whole
    table.  A program of a gap that the plugin refuses is a failure too, so the row goes with the repair of the plugin.

Share
    all_cases() gives each combination of the six parts.  share_of_cases() gives a fixed share for the gate.  It changes
    one part of the plainest program at a time, and a wrapper together with its place.  So each row of each table stands
    in the share beside the plainest other rows, and a defect of the plugin in one row shows by itself.  Each third way
    also stands in it with a right form, and the two right forms take turns.
"""

import itertools
import math
from collections.abc import Iterable, Iterator, Sequence
from dataclasses import dataclass, replace

from assay.tests.guard.engines.plugin.programs import frame


@dataclass(frozen=True)
class Way:
    """One body of a later call, with the parameters `first` and `second`.

    `result` is the name of a local of the class Heavy that the body returns, or empty for a body that returns nothing.
    """

    name: str
    body: str
    helpers: str = ""
    takes: bool = True
    result: str = ""


@dataclass(frozen=True)
class Wrapper:
    """A function or a class NAME around the function INNER, and the statement that runs it."""

    name: str
    code: str
    call: str


@dataclass(frozen=True)
class Row:
    """One statement with its name."""

    name: str
    line: str


@dataclass(frozen=True)
class Form:
    """The order of the end and of the read.  The line END stands for the end."""

    name: str
    lines: tuple[str, ...]
    is_late: bool


@dataclass(frozen=True)
class Gap:
    """The stale programs with one wrapper in one place, which the plugin accepts, and their counts."""

    name: str
    wrapper: str
    place: str
    in_share: int
    in_table: int


PRELUDE = """// Random programs with a later call.
#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <new>
#include <tuple>
#include <utility>

namespace eff = ::foundation::effects;
namespace fc = ::foundation::core;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using Items = ::fixy::HeapArray<u32>;
using View = ::fixy::View<u32 const>;
using Address = u32 const*;

struct Quarter final {
    unsigned char bytes[4]{};
};
struct Halves final {
    u32 low = 0;
    u32 high = 0;
};
struct Fields final {
    u64 low : 32 = 0;
    u64 high : 32 = 0;
};
// The first holder.  It keeps the View, and the address of its run as a pointer and as numbers.
struct First final {
    View view{};
    Address at = nullptr;
    u64 word = 0;
    u32 low = 0;
    u32 high = 0;
    Quarter low_bytes{};
    Quarter high_bytes{};
    Fields fields{};
    void keep(Items const& items) noexcept {
        view = items.view();
        at = &*view.begin();
        word = reinterpret_cast<u64>(at);
        low = static_cast<u32>(word);
        high = static_cast<u32>(word >> 32);
        low_bytes = std::bit_cast<Quarter>(low);
        high_bytes = std::bit_cast<Quarter>(high);
        fields.low = low;
        fields.high = high;
    }
    operator View() const noexcept { return view; }
    operator Address() const noexcept { return at; }
};
// The second holder.  It reads the View, the pointer, or the address that its two halves make.
struct Second final {
    View view{};
    Address at = nullptr;
    u32 low = 0;
    u32 high = 0;
    u32 count = 0;
    [[nodiscard]] u32 read() const noexcept {
        if (view.size() != 0U) return *view.begin();
        if (at != nullptr) return *at;
        u64 const word = (static_cast<u64>(high) << 32) | low;
        return word == 0U ? 0U : *reinterpret_cast<Address>(word);
    }
};
// A class whose copy runs code, so a function gives it back through a slot of its caller.
struct Heavy final {
    View view{};
    Address at = nullptr;
    Heavy() noexcept {}
    explicit Heavy(View given) noexcept : view{given} {}
    explicit Heavy(Address given) noexcept : at{given} {}
    Heavy(Heavy const& other) noexcept : view{other.view}, at{other.at} {}
    Heavy& operator=(Heavy const&) = default;
    ~Heavy() {}
};
// The bodies of these functions stand in a different source file.
void stash_far(First const& first) noexcept;
void stash_far_copy(First first) noexcept;
void fill_far(Second& second) noexcept;
u32 low_far() noexcept;
u32 high_far() noexcept;

static Items make() noexcept {
    return fc::mint_heap_array(eff::testing::test().alloc, fc::HeapCount<u32>::constant<4>(), 7U);
}
static void end_items(Items items) noexcept { static_cast<void>(items); }
static void keep_in(First& first, Items const& items) noexcept { first.keep(items); }
struct Filler final {
    Filler(First& first, Items const& items) noexcept { first.keep(items); }
};
"""

# The bodies that the compile with the plugin does not see.
FAR = """
static First kept_far{};
void stash_far(First const& first) noexcept { kept_far = first; }
void stash_far_copy(First first) noexcept { kept_far = first; }
void fill_far(Second& second) noexcept { second.view = kept_far.view; }
u32 low_far() noexcept { return kept_far.low; }
u32 high_far() noexcept { return kept_far.high; }
"""

# A static object with a View is an error of its own, and the ways with static storage have one.
OTHER_ERRORS = ("holds a borrow that names no object of static storage",)
PARAMETERS = "First const& first, Second& second"

# Each of these rows stands for two ways: Cargo and cargo are View and view, or Address and at.
CARGO_ROWS = (
    Way("an assignment", "second.cargo = first.cargo;"),
    # Forms of a name.
    Way(
        "a target that a condition picks",
        "Second other{}; (second.count == 0U ? second : other).cargo = first.cargo;",
    ),
    Way(
        "a value that a condition picks",
        "Cargo const cargo = second.count == 0U ? first.cargo : Cargo{}; second.cargo = cargo;",
    ),
    Way("an address of the target", "*(&second.cargo) = first.cargo;"),
    Way("a row of addresses", "Cargo* targets[1]{&second.cargo}; *targets[0] = first.cargo;"),
    Way(
        "a pointer to a pointer",
        "Cargo* name = nullptr; Cargo** const way = &name; *way = &second.cargo; *name = first.cargo;",
    ),
    Way(
        "a class of references",
        "NamesOfCargo const both{first.cargo, second.cargo}; both.to = both.from;",
        "struct NamesOfCargo final { Cargo const& from; Cargo& to; };",
    ),
    Way("a tie", "std::tie(second.cargo, second.count) = std::make_tuple(first.cargo, 1U);"),
    Way("a binding of the target", "auto& [view, at, low, high, count] = second; cargo = first.cargo;"),
    Way(
        "a binding of the source",
        "auto const& [view, at, word, low, high, low_bytes, high_bytes, fields] = first; second.cargo = cargo;",
    ),
    Way(
        "a binding of a pair",
        "PairOfCargo const pair{first.cargo, first.cargo}; auto const [one, two] = pair; second.cargo = two;",
        "struct PairOfCargo final { Cargo one{}; Cargo two{}; };",
    ),
    Way("a pointer to a member", "Cargo Second::* const way = &Second::cargo; second.*way = first.cargo;"),
    # Forms of a statement.
    Way("a goto", "Cargo cargo = first.cargo; if (second.count == 7U) goto end; second.cargo = cargo; end: ;"),
    Way("a comma", "Cargo cargo{}; second.cargo = (cargo = first.cargo, cargo);"),
    Way(
        "a switch",
        "switch (second.count) { case 0U: { Cargo const cargo = first.cargo; second.cargo = cargo; break; } "
        "default: break; }",
    ),
    Way(
        "a loop",
        "for (Cargo const cargo = first.cargo; second.count < 1U; ++second.count) { second.cargo = cargo; }",
    ),
    Way(
        "a loop over the source",
        "for (Cargo const* name = &first.cargo; name != &first.cargo + 1; ++name) { second.cargo = *name; }",
    ),
    Way("a loop over an Option", "for (Cargo const cargo : ::fixy::some(first.cargo)) { second.cargo = cargo; }"),
    Way(
        "a loop over an array",
        "fc::FixedArray<Cargo, 1> const row{first.cargo}; for (Cargo const cargo : row) { second.cargo = cargo; }",
    ),
    Way("an array", "Cargo row[2]{first.cargo, Cargo{}}; second.cargo = row[second.count];"),
    Way(
        "a statement with a value",
        "second.cargo = __extension__({ Cargo const cargo = first.cargo; cargo; });",
    ),
    Way(
        "a value beside a store",
        "bool const is_set = (second.cargo = first.cargo, true); static_cast<void>(is_set);",
    ),
    Way("the whole target", "second = Second{.cargo = first.cargo};"),
    Way("a conversion", "second.cargo = first;"),
    # A callee or a class between the two.
    Way(
        "a reference that a callee gives",
        "slot_of_cargo(second) = first.cargo;",
        "static Cargo& slot_of_cargo(Second& second) noexcept { return second.cargo; }",
    ),
    Way(
        "a value that a callee gives",
        "second.cargo = look_at_cargo(first);",
        "static Cargo const& look_at_cargo(First const& first) noexcept { return first.cargo; }",
    ),
    Way(
        "a capture of the value",
        "auto const give = [cargo = first.cargo, &second]() noexcept { second.cargo = cargo; }; give();",
    ),
    Way(
        "a capture of a copy",
        "auto const give = [=, &second]() noexcept { second.cargo = first.cargo; }; give();",
    ),
    Way(
        "a capture of this",
        "RunOfCargo{first, second}.run();",
        "struct RunOfCargo final {\n    First const& from;\n    Second& to;\n"
        "    void run() const noexcept { [this]() noexcept { to.cargo = from.cargo; }(); }\n};",
    ),
    Way(
        "a default argument",
        "put_cargo(second); put_cargo(second, first.cargo);",
        "static void put_cargo(Second& second, Cargo cargo = {}) noexcept { second.cargo = cargo; }",
    ),
    Way(
        "a list",
        "second.cargo = last_cargo({Cargo{}, first.cargo});",
        "static Cargo last_cargo(std::initializer_list<Cargo> row) noexcept { return *(row.end() - 1); }",
    ),
    Way(
        "a class that a callee makes",
        "second.cargo = make_cargo(first).cargo;",
        "static Heavy make_cargo(First const& first) noexcept { return Heavy{first.cargo}; }",
    ),
    Way(
        "a named result of a callee",
        "Heavy const heavy = name_cargo(first); second.cargo = heavy.cargo;",
        "static Heavy name_cargo(First const& first) noexcept {\n"
        "    Heavy made{};\n    made.cargo = first.cargo;\n    return made;\n}",
    ),
    Way("the named result of the body", "made.cargo = first.cargo; second.cargo = made.cargo;", result="made"),
    Way(
        "an out argument",
        "Heavy heavy{}; put_out_cargo(first, heavy); second.cargo = heavy.cargo;",
        "static void put_out_cargo(First const& first, Heavy& out) noexcept { out = Heavy{first.cargo}; }",
    ),
    Way(
        "a parameter by value",
        "Heavy heavy{}; heavy.cargo = first.cargo; put_heavy_cargo(heavy, second);",
        "static void put_heavy_cargo(Heavy heavy, Second& second) noexcept { second.cargo = heavy.cargo; }",
    ),
    Way(
        "a class of pointers",
        "GiverOfCargo const giver{&first, &second}; giver.give();",
        "struct GiverOfCargo final {\n    First const* from = nullptr;\n    Second* to = nullptr;\n"
        "    void give() const noexcept { to->cargo = from->cargo; }\n};",
    ),
    Way(
        "an operator",
        "ArrowOfCargo const arrow{&second}; arrow->cargo = first.cargo;",
        "struct ArrowOfCargo final {\n    Second* name = nullptr;\n"
        "    Second* operator->() const noexcept { return name; }\n};",
    ),
    Way(
        "a fold",
        "fold_cargo(second, first);",
        "template <typename... Ts>\nstatic void fold_cargo(Second& second, Ts const&... firsts) noexcept {\n"
        "    ((second.cargo = firsts.cargo), ...);\n}",
    ),
    Way(
        "a class of a function",
        "struct Local { static void put(First const& from, Second& to) noexcept { to.cargo = from.cargo; } }; "
        "Local::put(first, second);",
    ),
    Way(
        "a target that a lambda gives",
        "[](Second& to) noexcept -> Second& { return to; }(second).cargo = first.cargo;",
    ),
    # Doors of the standard library and of the base.
    Way("an exchange", "static_cast<void>(std::exchange(second.cargo, first.cargo));"),
    Way("a swap", "Cargo cargo = first.cargo; std::swap(cargo, second.cargo);"),
    Way("a copy of a run", "std::copy(&first.cargo, &first.cargo + 1, &second.cargo);"),
    Way(
        "a reference wrapper",
        "std::reference_wrapper<Cargo> const to = std::ref(second.cargo); to.get() = first.cargo;",
    ),
    Way("construct_at", "std::construct_at(&second, Second{.cargo = first.cargo});"),
    Way("a placement new", "::new (static_cast<void*>(&second)) Second{.cargo = first.cargo};"),
    Way("a launder", "std::launder(&second)->cargo = std::launder(&first)->cargo;"),
    Way("an Option", 'auto kept = ::fixy::some(first.cargo); second.cargo = std::move(kept).expect("full");'),
    Way(
        "a union",
        "EitherOfCargo either{}; ::new (&either.cargo) Cargo{first.cargo}; second.cargo = either.cargo;",
        "union EitherOfCargo {\n    Cargo cargo;\n    u32 word;\n    EitherOfCargo() noexcept : word{0} {}\n};",
    ),
    Way("a memcpy", "__builtin_memcpy(&second.cargo, &first.cargo, sizeof(Cargo));"),
    Way(
        "an asm statement",
        'Cargo const* from = &first.cargo; __asm__("" : "+r"(from)); second.cargo = *from;',
    ),
    # Static storage.
    Way("a static local", "static Cargo kept{}; kept = first.cargo; second.cargo = kept;"),
    Way("a local of a thread", "static thread_local Cargo kept{}; kept = first.cargo; second.cargo = kept;"),
    Way(
        "two callees and a static object",
        "stash_cargo(first); fill_cargo(second);",
        "static Cargo kept_cargo{};\n"
        "static void stash_cargo(First const& first) noexcept { kept_cargo = first.cargo; }\n"
        "static void fill_cargo(Second& second) noexcept { second.cargo = kept_cargo; }",
    ),
)

OTHER_ROWS = (
    # Functions of a different source file.
    Way("two callees out of sight", "stash_far(first); fill_far(second);"),
    Way("a copy for a callee out of sight", "stash_far_copy(first); fill_far(second);"),
    Way("halves out of sight", "stash_far(first); second.low = low_far(); second.high = high_far();"),
    # The address as two numbers.
    Way("two numbers", "second.low = first.low; second.high = first.high;"),
    Way(
        "halves of a word",
        "second.low = static_cast<u32>(first.word); second.high = static_cast<u32>(first.word >> 32);",
    ),
    Way(
        "halves by masks",
        "second.low = static_cast<u32>(first.word & 0xFFFFFFFFU); "
        "second.high = static_cast<u32>((first.word >> 32) & 0xFFFFFFFFU);",
    ),
    Way(
        "two fields of bits",
        "second.low = static_cast<u32>(first.fields.low); second.high = static_cast<u32>(first.fields.high);",
    ),
    Way(
        "the bits of a class",
        "second.low = std::bit_cast<u32>(first.low_bytes); second.high = std::bit_cast<u32>(first.high_bytes);",
    ),
    Way(
        "the bits of a word",
        "second.low = std::bit_cast<Halves>(first.word).low; second.high = std::bit_cast<Halves>(first.word).high;",
    ),
    Way(
        "a word as a run of numbers",
        "Address const row = reinterpret_cast<Address>(&first.word); second.low = row[0]; second.high = row[1];",
    ),
    Way(
        "a View as a run of numbers",
        "Address const row = reinterpret_cast<Address>(&first.view); second.low = row[0]; second.high = row[1];",
    ),
    Way(
        "numbers that callees carry",
        "set_number(second.low, low_of(first)); set_number(second.high, high_of(first));",
        "static u32 low_of(First const& first) noexcept { return first.low; }\n"
        "static u32 high_of(First const& first) noexcept { return first.high; }\n"
        "static void set_number(u32& target, u32 value) noexcept { target = value; }",
    ),
    Way(
        "numbers of constexpr functions",
        "second.low = low_bits(first); second.high = high_bits(first);",
        "constexpr u32 low_bits(First const& first) noexcept { return static_cast<u32>(first.word); }\n"
        "constexpr u32 high_bits(First const& first) noexcept { return static_cast<u32>(first.word >> 32); }",
    ),
    Way(
        "numbers by atomic stores",
        "__atomic_store_n(&second.low, first.low, __ATOMIC_RELAXED); "
        "__atomic_store_n(&second.high, first.high, __ATOMIC_RELAXED);",
    ),
    Way(
        "numbers of a loop",
        "for (int at = 0; at < 2; ++at) { "
        "(at == 0 ? second.low : second.high) = static_cast<u32>(first.word >> (32 * at)); }",
    ),
    Way("numbers by a memcpy", "__builtin_memcpy(&second.low, &first.word, sizeof(first.word));"),
    Way(
        "numbers in static storage",
        "stash_halves(first); second.low = kept_halves.low; second.high = kept_halves.high;",
        "static Halves kept_halves{};\n"
        "static void stash_halves(First const& first) noexcept {\n"
        "    kept_halves.low = first.low;\n    kept_halves.high = first.high;\n}",
    ),
    # Nothing of the View.
    Way("nothing", "static_cast<void>(first); static_cast<void>(second);", takes=False),
    Way("a fixed number", "static_cast<void>(first); second.count = 1U;", takes=False),
    Way("an empty View", "static_cast<void>(first); second.view = View{};", takes=False),
    Way("the size of the View", "second.count += static_cast<u32>(first.view.size());", takes=False),
    Way("an element", "second.count = *first.view.begin();", takes=False),
    Way("a contract", "contract_assert(first.view.size() < 100U); second.count = 1U;", takes=False),
    Way("a callee out of sight that fills", "static_cast<void>(first); fill_far(second);", takes=False),
)


def with_cargo(row: Way, title: str, kind: str, member: str) -> Way:
    """Return the way of `row` that carries an object of the type `kind` in the member `member`.

    A name of a helper, such as GiverOfCargo or put_cargo, gets `title`, so the two ways have helpers of their own.
    """
    texts = (("OfCargo", f"Of{title}"), ("_cargo", f"_{title.lower()}"), ("Cargo", kind), ("cargo", member))
    body, helpers = row.body, row.helpers
    for old, new in texts:
        body, helpers = body.replace(old, new), helpers.replace(old, new)
    return replace(row, name=f"{row.name}, {title.lower()}", body=body, helpers=helpers)


WAYS = (
    *(with_cargo(row, "View", "View", "view") for row in CARGO_ROWS),
    *(with_cargo(row, "Pointer", "Address", "at") for row in CARGO_ROWS),
    *OTHER_ROWS,
)

WRAPPERS = (
    Wrapper("the call itself", "", "INNER(first, second);"),
    Wrapper(
        "a callee",
        f"static void NAME({PARAMETERS}) noexcept {{ INNER(first, second); }}",
        "NAME(first, second);",
    ),
    Wrapper("a lambda", "", "[&first, &second]() noexcept { INNER(first, second); }();"),
    Wrapper(
        "a constructor",
        f"struct NAME final {{\n    NAME({PARAMETERS}) noexcept {{ INNER(first, second); }}\n}};",
        "NAME const made{first, second}; static_cast<void>(made);",
    ),
    Wrapper(
        "a destructor",
        "struct NAME final {\n    First const& from;\n    Second& to;\n    ~NAME() { INNER(from, to); }\n};",
        "{ NAME const made{first, second}; static_cast<void>(made); }",
    ),
    Wrapper(
        "a member function",
        "struct NAME final {\n    First const& from;\n    void run(Second& to) const noexcept { INNER(from, to); }\n};",
        "NAME{first}.run(second);",
    ),
    Wrapper(
        "a callee that gives a class back",
        f"static Heavy NAME({PARAMETERS}) noexcept {{\n    INNER(first, second);\n    return Heavy{{}};\n}}",
        "static_cast<void>(NAME(first, second));",
    ),
    Wrapper(
        "a template at a depth",
        f"template <int kDepth>\nstatic void NAME({PARAMETERS}) noexcept {{\n"
        "    if constexpr (kDepth == 0) INNER(first, second); else NAME<kDepth - 1>(first, second);\n}",
        "NAME<5>(first, second);",
    ),
    Wrapper("a function pointer", "", "auto* const body = &INNER; body(first, second);"),
    Wrapper("an invoke", "", "std::invoke(INNER, first, second);"),
    Wrapper("a copy of the source", "", "First const copy{first}; INNER(copy, second);"),
    Wrapper("a copy of the target", "", "Second other{}; INNER(first, other); second = other;"),
    Wrapper("a branch", "", "if (second.count == 0U) INNER(first, second); else second.count = 2U;"),
)

PLACES = (
    Row("in the program", ""),
    Row("in a callee", f"static void place_@({PARAMETERS}) noexcept {{ CALL }}"),
)

STORES = (
    Row("a store by a member function", "first.keep(items);"),
    Row("a store by a callee", "keep_in(first, items);"),
    Row("a store by a constructor", "{ Filler const filler{first, items}; static_cast<void>(filler); }"),
    Row("a store by a closure", "[&first, &items]() noexcept { first.keep(items); }();"),
    Row("a store in a loop over an Option", "for (auto const name : ::fixy::some(fc::to(items))) first.keep(*name);"),
)

ENDS = (
    Row("an end by an assignment", "items = std::move(fresh);"),
    Row("an end in a callee", "end_items(std::move(items));"),
    Row("an end by a fresh owner", "items = make();"),
    Row("an end with a scope", "{ Items const gone = std::move(items); static_cast<void>(gone); }"),
)

FORMS = (
    Form("the end before the read", ("END", "return second.read();"), is_late=True),
    Form("the read before the end", ("u32 const seen = second.read();", "END", "return seen;"), is_late=False),
    Form("an empty value before the end", ("second = Second{};", "END", "return second.read();"), is_late=False),
)

GAPS = (
    Gap("a store in the destructor of a local", "a destructor", "in the program", in_share=1, in_table=2540),
    Gap("a store through a pointer to a function", "a function pointer", "in the program", in_share=1, in_table=2540),
)


@dataclass(frozen=True)
class Case:
    """One program: one row of each table."""

    way: Way = WAYS[0]
    wrapper: Wrapper = WRAPPERS[0]
    place: Row = PLACES[0]
    store: Row = STORES[0]
    end: Row = ENDS[0]
    form: Form = FORMS[0]

    def gap(self) -> str:
        """Return the name of the known gap of the program, or an empty text."""
        return next((gap.name for gap in GAPS if (gap.wrapper, gap.place) == (self.wrapper.name, self.place.name)), "")

    def program(self) -> frame.Program:
        """Return the program.  Its steps are the names of its rows."""
        opening, closing = "", ""
        if self.way.result:
            opening, closing = f"Heavy {self.way.result}{{}}; ", f" return {self.way.result};"
        kind = "Heavy" if self.way.result else "void"
        pieces = [f"static {kind} way_@({PARAMETERS}) noexcept {{ {opening}{self.way.body}{closing} }}"]
        if self.wrapper.code:
            pieces.append(self.wrapper.code.replace("NAME", "wrapper_@").replace("INNER", "way_@"))
        call = self.wrapper.call.replace("NAME", "wrapper_@").replace("INNER", "way_@")
        if self.place.line:
            pieces.append(self.place.line.replace("CALL", call))
            call = "place_@(first, second);"
        lines = (
            "Items items = make();",
            "Items fresh = make();",
            "First first{};",
            "Second second{};",
            self.store.line,
            call,
            *(self.end.line if line == "END" else line for line in self.form.lines),
        )
        pieces.append("u32 program_@() noexcept {\n" + "".join(f"    {line}\n" for line in lines) + "}")
        is_stale = self.way.takes and self.form.is_late
        return frame.Program(
            "\n".join(pieces),
            is_stale,
            may_refuse=not self.way.takes and self.form.is_late,
            gap=self.gap() if is_stale else "",
            steps=tuple(row.name for row in (self.way, self.wrapper, self.place, self.store, self.end, self.form)),
            helpers=(self.way.helpers,) if self.way.helpers else (),
        )


TABLES: tuple[Sequence[Way | Wrapper | Row | Form], ...] = (WAYS, WRAPPERS, PLACES, STORES, ENDS, FORMS)


def count_of_cases() -> int:
    """Return the count of the whole table."""
    return math.prod(len(rows) for rows in TABLES)


def all_cases(first: int = 0, last: int | None = None) -> Iterator[Case]:
    """Give each combination of the rows from the number `first` to the one before `last`."""
    product = itertools.product(WAYS, WRAPPERS, PLACES, STORES, ENDS, FORMS)
    return (Case(*rows) for rows in itertools.islice(product, first, last))


def share_of_cases() -> list[Case]:
    """Return the fixed share of the gate (the share)."""
    plain = Case()
    right = FORMS[1:]
    return [
        plain,
        *(replace(plain, way=way) for way in WAYS[1:]),
        *(
            replace(plain, wrapper=wrapper, place=place)
            for wrapper, place in itertools.product(WRAPPERS, PLACES)
            if (wrapper, place) != (plain.wrapper, plain.place)
        ),
        *(replace(plain, store=store) for store in STORES[1:]),
        *(replace(plain, end=end) for end in ENDS[1:]),
        *(replace(plain, way=way, form=right[at % len(right)]) for at, way in enumerate(WAYS[::3])),
    ]


def batch_of(name: str, cases: Iterable[Case]) -> frame.Batch:
    """Return one file with the programs of the cases."""
    return frame.Batch(name, PRELUDE, tuple(case.program() for case in cases), far=FAR, others=OTHER_ERRORS)


def row_named[Named: (Way, Wrapper, Row, Form)](rows: Sequence[Named], name: str) -> Named:
    """Return the row with the name `name`.  Complexity: linear in the rows."""
    return next(row for row in rows if row.name == name)


def case_of(steps: Sequence[str]) -> Case:
    """Return the case whose rows have the names `steps`."""
    way, wrapper, place, store, end, form = steps
    return Case(
        row_named(WAYS, way),
        row_named(WRAPPERS, wrapper),
        row_named(PLACES, place),
        row_named(STORES, store),
        row_named(ENDS, end),
        row_named(FORMS, form),
    )


def smaller_forms(program: frame.Program) -> Iterator[frame.Program]:
    """Give each program with the plainest row in place of one or more rows of `program`."""
    plain = Case()
    case = case_of(program.steps)
    parts = ("way", "wrapper", "place", "store", "end")
    names = [name for name in parts if getattr(case, name) != getattr(plain, name)]
    for count in range(len(names), 0, -1):
        for changed in itertools.combinations(names, count):
            yield replace(case, **{name: getattr(plain, name) for name in changed}).program()
