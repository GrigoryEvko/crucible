// Tests of foundation/core/BumpArena.h and foundation/alloc/EpochArena.h: the
// allocations, the brands and the epochs.  The model of the arrays of an epoch
// runs as a property of fixy/check/Property.h, which shrinks a failure to few
// small arrays.

#include <foundation/core/BumpArena.h>

#include <foundation/Platform.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Link.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>

#include "limited_child.h"
#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::Address;
using ::foundation::core::address_of;
using ::foundation::core::ArenaRun;
using ::foundation::core::ArenaWriteLease;
using ::foundation::alloc::Epoch;
using ::foundation::alloc::EpochArena;
using ::foundation::alloc::EpochOf;
using ::foundation::alloc::EpochSlot;
using ::foundation::core::BumpArena;
using ::foundation::core::ElementCount;
using ::foundation::core::Ref;
using ::foundation::core::RunStart;
using ::foundation::core::View;
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct Pair {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

// One cache line: a value in its first word and zero in its last word.
struct alignas(64) Wide {
    std::uint64_t first = 0;
    std::uint64_t middle = 0;
    std::uint64_t last = 0;
};

// The family of the arenas of the tests that keep an arena past one scope.
struct[[= ::foundation::brand::arena_family_brand{}]] TestFamily final {};

// The owner of one epoch arena.  Each test holds its own owner, and two
// owners share the brand of the arena.  The budget holds the largest epoch of
// the tests: the default retained limit and some pages more.
struct Scratch {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{std::size_t{128} << 20};
        }
    };

    explicit Scratch(::foundation::core::ArenaBlockSize block) noexcept
        : arena{::foundation::alloc::mint_epoch_arena<Arena>(block)} {}

    EpochArena<Arena> arena;
};

using ScratchEpoch = Epoch<EpochOf<Scratch::Arena>>;

// The address of the first element of a View that holds one.
template <class T>
[[nodiscard]] Address first_address(View<T> view) noexcept {
    return address_of(view.get(0).expect("the view holds an element"));
}

// count bytes of the arena or the epoch, as the address of the first one.  An
// epoch gives the run in an EpochSpend, and the budget of each test holds it.
template <class Arena>
[[nodiscard]] Address take(Arena& arena, std::size_t count) noexcept {
    auto spend = arena.array(::foundation::effects::testing::test().alloc, count, std::byte{0});
    if constexpr (requires { spend.is_err(); }) {
        auto const run = std::move(spend).expect("the budget of the test holds the run");
        return first_address(run.view());
    } else {
        return first_address(spend.view());
    }
}

void test_make_builds_the_object() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const pair = arena.template make<Pair>(alloc, Pair{.key = 7, .count = 3, .flags = 1});
        CRUCIBLE_FATAL_INVARIANT(pair->key == 7 && pair->count == 3 && pair->flags == 1);
        auto const zeroed = arena.template make<Pair>(alloc);
        CRUCIBLE_FATAL_INVARIANT(zeroed->key == 0 && zeroed->count == 0 && zeroed->flags == 0);
        zeroed->count = 9;
        CRUCIBLE_FATAL_INVARIANT((*zeroed).count == 9);
        CRUCIBLE_FATAL_INVARIANT(!(address_of(pair) == address_of(zeroed)));
        auto const wide = arena.template make<Wide>(alloc);
        CRUCIBLE_FATAL_INVARIANT(address_of(wide).template is_aligned<64>());
        CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() == 4096);
    });
}

// The class of the scope has one constructor, and it takes the build key of the
// arena.  So only the arena builds an object of it, and its brand_type proves
// the place of the object.  to() of the object gives the brand of the arena, and
// the arena keeps that Ref.  to() of an object of each other class that states the
// brand of the scope gives a ScopedObjectBrand, also when the object stands in the
// arena.
void test_ref_of_an_object_of_a_scope_has_the_brand_of_its_arena() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        using ScopeBrand = typename Arena::brand_type;
        class BuiltByScope final {
        public:
            using brand_type [[maybe_unused]] = ScopeBrand;

            BuiltByScope(::foundation::core::ArenaBuildKey<ScopeBrand, BuiltByScope> /*key*/,
                         std::uint32_t number) noexcept
                : number_{number} {}
            BuiltByScope(BuiltByScope const&) = delete("an object of the arena stays in it");
            BuiltByScope(BuiltByScope&&) = delete("an object of the arena stays in it");

            [[nodiscard]] std::uint32_t number() const noexcept { return number_; }

        private:
            std::uint32_t number_ = 0;
            [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
        };
        using Loan = Ref<BuiltByScope, ScopeBrand>;
        Loan const built = arena.template make<BuiltByScope>(alloc, 41U);
        static_assert(std::is_same_v<decltype(::foundation::core::to(*built)), Loan>);
        Ref<Loan, ScopeBrand> const kept = arena.template make<Loan>(alloc, ::foundation::core::to(*built));
        CRUCIBLE_FATAL_INVARIANT((*kept)->number() == 41);

        struct Plain final {
            using brand_type [[maybe_unused]] = ScopeBrand;
            std::uint32_t number = 0;
        };
        Ref<Plain, ScopeBrand> const plain = arena.template make<Plain>(alloc, Plain{.number = 43});
        static_assert(!std::is_same_v<decltype(::foundation::core::to(*plain)), Ref<Plain, ScopeBrand>>);
        CRUCIBLE_FATAL_INVARIANT(plain->number == 43);
    });
}

void test_array_fills_each_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto numbers_run = arena.template array<std::uint32_t>(alloc, 1000, 7);
        View<std::uint32_t> const numbers = numbers_run.view();
        CRUCIBLE_FATAL_INVARIANT(numbers.size() == 1000 && numbers_run.size() == 1000);
        std::uint64_t total = 0;
        for (std::uint32_t const element : numbers) {
            total += element;
        }
        CRUCIBLE_FATAL_INVARIANT(total == 7000);
        *numbers.get(999).expect("the position is below the count") = 1;
        CRUCIBLE_FATAL_INVARIANT(*numbers.get(999).expect("the position is below the count") == 1);

        auto const wide = arena.array(alloc, 3, Wide{});
        CRUCIBLE_FATAL_INVARIANT(first_address(wide.view()).template is_aligned<64>());
        auto const pairs = arena.array(alloc, 5, Pair{.key = 2});
        for (Pair const& element : pairs.view()) {
            CRUCIBLE_FATAL_INVARIANT(element.key == 2 && element.count == 0);
        }
    });
}

// A loan of an outer call leaves an inner call, because the outer call is still
// open.  The inner call is the scope of a second arena, the frame of an array, and
// the frame of an Option whose body captures nothing: there the loan comes from the
// value that the door lends.
void test_loan_of_an_outer_scope_leaves_an_inner_call() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& outer) noexcept {
        auto const loan = outer.template make<std::uint32_t>(alloc, 7U);
        using Loan = std::remove_const_t<decltype(loan)>;

        // The inner scope adds a number of its own arena to the object of the loan.
        Loan const given = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [loan, alloc](auto& inner) noexcept {
            *loan += *inner.template make<std::uint32_t>(alloc, 5U);
            return loan;
        });
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::same_object(given, loan) && *loan == 12);
        *loan = 7;

        // A run in an Option and a Ref in a Record leave too.
        auto const count_kept_run = [alloc]<class Brand>(ArenaRun<std::uint32_t, Brand> run) noexcept {
            ArenaRun<std::uint32_t const, Brand> const numbers = run;
            auto kept = ::foundation::core::with_bump_arena(
                alloc, Bytes{4096}, [numbers](auto&) noexcept { return ::foundation::core::some(numbers); });
            return std::move(kept).expect("the scope gives the run").size();
        };
        CRUCIBLE_FATAL_INVARIANT(count_kept_run(outer.template array<std::uint32_t>(alloc, 4, 11)) == 4);
        auto const [count, beside] = ::foundation::core::with_bump_arena(
            alloc, Bytes{4096}, [loan](auto&) noexcept { return ::foundation::core::Record{std::uint32_t{3}, loan}; });
        CRUCIBLE_FATAL_INVARIANT(count == 3 && *beside == 7);

        auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
        Loan const from_frame = holder.with_mut([loan](auto run) noexcept {
            for (int& element : run) {
                element = 1;
            }
            return loan;
        });
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::same_object(from_frame, loan));

        auto held = ::foundation::core::Option<Loan>::some(loan);
        Loan const from_value =
            held.with_mut([](auto lent) noexcept { return Loan{*lent}; }, [loan]() noexcept { return loan; });
        CRUCIBLE_FATAL_INVARIANT(::foundation::core::same_object(from_value, loan));
    });
}

// An object of the arena of an inner call keeps a loan of an outer call, because the
// body of the inner call captures a loan of that call: the object is the loan, and an
// array holds three of them.  Each arena keeps a loan of static storage too.
inline constexpr std::uint32_t kStaticNumber = 100;
void test_object_of_an_inner_scope_keeps_a_loan_of_an_outer_one() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    std::uint32_t const total =
        ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& outer) noexcept -> std::uint32_t {
            auto const loan = outer.template make<std::uint32_t>(alloc, 7U);
            using Loan = std::remove_const_t<decltype(loan)>;
            return ::foundation::core::with_bump_arena(
                alloc, Bytes{4096}, [loan, alloc](auto& inner) noexcept -> std::uint32_t {
                    auto const kept = inner.template make<Loan>(alloc, loan);
                    auto const loans = inner.template array<Loan>(alloc, 3, loan);
                    *loan = 8;
                    std::uint32_t sum = **kept;
                    for (Loan const& each : loans.view()) {
                        sum += *each;
                    }
                    return sum;
                });
        });
    CRUCIBLE_FATAL_INVARIANT(total == 32);

    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    using StaticLoan = Ref<std::uint32_t const, ::foundation::core::StaticStorageBrand>;
    Ref<StaticLoan, TestFamily> const constant =
        arena.make<StaticLoan>(alloc, ::foundation::core::ref_of_static<^^kStaticNumber>());
    CRUCIBLE_FATAL_INVARIANT(**constant == 100);
}

// A node of a caller that holds a loan of an arena.
template <class Brand>
struct CountedNode {
    ::foundation::core::Option<Ref<std::uint32_t, Brand>> number{};
    std::uint32_t count = 0;
};

// An object of the arena of an inner call holds a loan of the outer call in an Option, in a
// Record and in a node of the caller.  Each of them reads the object of the outer arena.
void test_holder_in_an_inner_scope_keeps_a_loan_of_an_outer_one() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    std::uint32_t const total = ::foundation::core::with_bump_arena(
        alloc, Bytes{4096}, [alloc]<class Outer>(Outer& outer) noexcept -> std::uint32_t {
            using Loan = Ref<std::uint32_t, typename Outer::brand_type>;
            using Node = CountedNode<typename Outer::brand_type>;
            Loan const loan = outer.template make<std::uint32_t>(alloc, 7U);
            return ::foundation::core::with_bump_arena(
                alloc, Bytes{4096}, [loan, alloc](auto& inner) noexcept -> std::uint32_t {
                    using MaybeLoan = ::foundation::core::Option<Loan>;
                    using CountedLoan = ::foundation::core::Record<std::uint32_t, Loan>;
                    auto const maybe = inner.template make<MaybeLoan>(alloc, MaybeLoan::some(loan));
                    auto const pair = inner.template make<CountedLoan>(alloc, CountedLoan{2U, loan});
                    auto const node =
                        inner.template make<Node>(alloc, Node{.number = MaybeLoan::some(loan), .count = 3});
                    *loan = 10;
                    auto const& [count, beside] = *pair;
                    auto const read = [](Loan const& held) noexcept { return *held; };
                    auto const none = []() noexcept { return std::uint32_t{0}; };
                    return maybe->match(read, none) + node->number.match(read, none) + *beside + count + node->count;
                });
        });
    CRUCIBLE_FATAL_INVARIANT(total == 35);
}

// A body with a name goes to the door as an lvalue, and its type is the body that the life
// of the call names.  So the arena keeps the loan that the body captures.
void test_named_body_shows_the_calls_of_its_captures() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    std::uint32_t const total =
        ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& outer) noexcept -> std::uint32_t {
            auto const loan = outer.template make<std::uint32_t>(alloc, 7U);
            auto const body = [loan, alloc](auto& inner) noexcept -> std::uint32_t {
                return **inner.template make<std::remove_const_t<decltype(loan)>>(alloc, loan);
            };
            return ::foundation::core::with_bump_arena(alloc, Bytes{4096}, body)
                 + ::foundation::core::with_bump_arena(alloc, Bytes{4096}, body);
        });
    CRUCIBLE_FATAL_INVARIANT(total == 14);
}

// A class outside the base with the mark of an epoch is a life that names no single run,
// because a local object of a class can state it as its brand.
struct[[= ::foundation::brand::epoch_brand{}]] StatedEpoch final {};
static_assert(::foundation::core::Life<StatedEpoch>);
static_assert(!::foundation::core::Outlives<StatedEpoch, StatedEpoch>);

// A window of a run names the elements of its part, with the brand of the
// run, and a window past the end gives no run.  A run of const reads the same
// elements.
void test_window_keeps_the_run() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    ArenaRun<std::uint32_t, TestFamily> numbers = arena.array<std::uint32_t>(alloc, 8, 0);
    std::uint32_t next = 0;
    for (std::uint32_t& element : numbers.view()) {
        element = next++;
    }
    ArenaRun<std::uint32_t, TestFamily> const part =
        numbers.window(RunStart{ElementCount{2}}, ElementCount{3}).expect("the window fits in the run");
    CRUCIBLE_FATAL_INVARIANT(part.size() == 3);
    CRUCIBLE_FATAL_INVARIANT(*part.view().get(0).expect("a window of three holds element 0") == 2);
    CRUCIBLE_FATAL_INVARIANT(*part.view().get(2).expect("a window of three holds element 2") == 4);
    CRUCIBLE_FATAL_INVARIANT(numbers.window(RunStart{ElementCount{6}}, ElementCount{3}).is_none());
    CRUCIBLE_FATAL_INVARIANT(numbers.window(RunStart{ElementCount{8}}, ElementCount{0}).is_some());
    ArenaRun<std::uint32_t const, TestFamily> const read = part;
    CRUCIBLE_FATAL_INVARIANT(address_of(::foundation::core::to(*read.view().get(1).expect("element 1")))
                             == address_of(::foundation::core::to(*part.view().get(1).expect("element 1"))));
}

// A count of zero gives the empty run and takes no block.
void test_empty_array_takes_no_bytes() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const empty = arena.template array<std::uint64_t>(alloc, 0, 5);
        CRUCIBLE_FATAL_INVARIANT(empty.size() == 0 && empty.view().size() == 0);
        CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() == 0);
    });
}

// An element that copies only from an element that is not const, as a class
// that holds a Link does.  array cannot fill a run with it.
struct Numbered {
    std::uint64_t position = 0;
    std::uint64_t order = 0;

    constexpr Numbered(std::uint64_t at, std::uint64_t made) noexcept : position{at}, order{made} {}
    Numbered(Numbered&) noexcept = default;
    Numbered(Numbered&&) noexcept = default;
    Numbered& operator=(Numbered&) noexcept = default;
    Numbered& operator=(Numbered&&) noexcept = default;
    ~Numbered() = default;
};

// An element that copies from a const object, which a write lease copies.
struct Leased {
    std::uint64_t position = 0;
    std::uint64_t order = 0;
};

// build_array builds each element in its place from the value that make
// gives for its position, from the first position to the last.  A count of
// zero calls make no time and takes no bytes.  An epoch builds its runs in
// the same way.
void test_build_array_builds_each_element() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    std::uint64_t calls = 0;
    ArenaRun<Numbered, TestFamily> run =
        arena.build_array<Numbered>(alloc, ElementCount{5}, [&calls](RunStart at) noexcept {
            std::uint64_t const made = calls++;
            return Numbered{at.value().raw(), made};
        });
    CRUCIBLE_FATAL_INVARIANT(run.size() == 5 && calls == 5);
    std::uint64_t expected = 0;
    for (Numbered const& element : run.view()) {
        CRUCIBLE_FATAL_INVARIANT(element.position == expected && element.order == expected);
        ++expected;
    }

    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc, &calls](auto& scoped) noexcept {
        auto const empty = scoped.template build_array<Numbered>(alloc, ElementCount{0}, [&calls](RunStart) noexcept {
            ++calls;
            return Numbered{0, 0};
        });
        CRUCIBLE_FATAL_INVARIANT(empty.size() == 0 && scoped.retained_bytes() == 0);
    });
    CRUCIBLE_FATAL_INVARIANT(calls == 5);

    Scratch scratch{Bytes{4096}};
    std::uint64_t const total = scratch.arena.with_epoch([alloc](ScratchEpoch& epoch) noexcept {
        auto const lines =
            epoch
                .build_array<Wide>(
                    alloc, ElementCount{3},
                    [](RunStart at) noexcept { return Wide{.first = at.value().raw() + 1, .middle = 0, .last = 0}; })
                .expect("the budget of the test holds the run");
        std::uint64_t sum = 0;
        for (Wide const& line : lines.view()) {
            sum += line.first;
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(total == 6);
}

// write_array gives the elements no fill, and the writer copies each one in
// order through the lease: with put, with put_run, and a run in two parts.  A
// count of zero takes no bytes and gives the writer a lease of no element.
void test_write_array_writes_each_element_one_time() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    ::foundation::core::FixedArray<Leased, 4> const source{Leased{10, 0}, Leased{11, 1}, Leased{12, 2}, Leased{13, 3}};
    ArenaRun<Leased, TestFamily> run =
        arena.write_array<Leased>(alloc, ElementCount{5}, [&source](ArenaWriteLease<Leased>& lease) noexcept {
            lease.put(Leased{9, 9});
            View<Leased const> const all = source.view();
            lease.put_run(all.window(0, 1).expect("the first part fits the source"));
            lease.put_run(all.window(1, 3).expect("the second part fits the source"));
        });
    CRUCIBLE_FATAL_INVARIANT(run.size() == 5);
    std::uint64_t expected = 9;
    for (Leased const& element : run.view()) {
        CRUCIBLE_FATAL_INVARIANT(element.position == expected);
        expected = expected == 9 ? 10 : expected + 1;
    }

    ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& scoped) noexcept {
        std::size_t remaining = 1;
        auto const empty = scoped.template write_array<Leased>(
            alloc, ElementCount{0},
            [&remaining](ArenaWriteLease<Leased>& lease) noexcept { remaining = lease.remaining(); });
        CRUCIBLE_FATAL_INVARIANT(empty.size() == 0 && remaining == 0 && scoped.retained_bytes() == 0);
    });
}

// A writer that leaves an element with no write, and a writer that writes
// past the last element, each end the process in a child, at the one check of
// the end of the lease.
void test_write_array_refuses_a_run_that_the_writer_did_not_fill(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
                static_cast<void>(arena.template write_array<Leased>(
                    alloc, ElementCount{3}, [](ArenaWriteLease<Leased>& lease) noexcept { lease.put(Leased{1, 1}); }));
            });
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of write_array left 2 of 3 elements with no write, and gave 0 elements "
            "past the last one"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
                static_cast<void>(arena.template write_array<Leased>(alloc, ElementCount{1},
                                                                     [](ArenaWriteLease<Leased>& lease) noexcept {
                                                                         lease.put(Leased{1, 1});
                                                                         lease.put(Leased{2, 2});
                                                                     }));
            });
        },
        ::foundation::core::TextView{
            "foundation: fatal: the writer of write_array left 0 of 1 elements with no write, and gave 1 elements "
            "past the last one"});
}

// A request larger than a block takes a block of its own size, and the arena
// then serves from that block.
void test_large_request_takes_its_own_block() {
    ::foundation::core::with_bump_arena(::foundation::effects::testing::test().alloc, Bytes{4096},
                                        [](auto& arena) noexcept {
                                            static_cast<void>(take(arena, 1000));
                                            static_cast<void>(take(arena, 20000));
                                            CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() >= 4096 + 20000);
                                        });
}

// An arena of a family tag lives past one scope, alone and in a Box.  Each
// Ref and each run carries the tag, and the Box builds the arena in its own
// storage, so an object of the boxed arena stays after a move of the Box.
// The frames of the Box make the object, keep its position, and find it again
// after the move.
void test_family_arena_lives_in_a_box() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    Ref<int, TestFamily> const seven = arena.make<int>(alloc, 7);
    ArenaRun<std::uint32_t, TestFamily> const run = arena.array(alloc, std::size_t{4}, std::uint32_t{3});
    CRUCIBLE_FATAL_INVARIANT(*seven == 7 && run.size() == 4);

    ::foundation::core::Box<BumpArena<TestFamily>> boxed =
        ::foundation::core::mint_box<BumpArena<TestFamily>>(alloc, Bytes{4096});
    auto [eight_at, made] =
        ::foundation::core::with_mut(std::move(boxed), [alloc](BumpArena<TestFamily>& held) noexcept {
            Ref<int, TestFamily> const eight = held.make<int>(alloc, 8);
            return held.position_of(eight).expect("the arena made the object");
        });
    ::foundation::core::Box<BumpArena<TestFamily>> moved = std::move(made);
    [[maybe_unused]] auto [is_kept, kept] =
        ::foundation::core::with_mut(std::move(moved), [eight_at](BumpArena<TestFamily>& held) noexcept {
            return held.retained_bytes() == 4096 && *held.at(eight_at).expect("the position is of this arena") == 8;
        });
    CRUCIBLE_FATAL_INVARIANT(is_kept);
}

// An arena holds its first block from the early take on, for a thread that fills it now and that can wait, at
// a size of a slot and at a size of more than 2 MiB.  Its objects go into that block, and a later block comes
// as in each other arena.
template <std::size_t Size>
void test_first_block_for_a_fill_now() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    ::foundation::effects::Alloc const alloc = test.alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{Size});
    CRUCIBLE_FATAL_INVARIANT(arena.try_take_block(alloc, test.block, Bytes{Size / 2}).is_ok());
    CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() == Size);
    ArenaRun<std::uint8_t, TestFamily> const run = arena.array(alloc, Size / 2, std::uint8_t{3});
    CRUCIBLE_FATAL_INVARIANT(run.size() == Size / 2 && arena.retained_bytes() == Size);
    static_cast<void>(arena.array(alloc, Size, std::uint8_t{4}));
    CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() > Size);
}

// A position of an object names the same object in its arena, in the first
// block and in a later block.  A position gives no object in another arena
// of the same family, and an object of another arena has no position in
// this arena.
void test_position_names_its_object_in_its_arena() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::Box<BumpArena<TestFamily>> held =
        ::foundation::core::mint_box<BumpArena<TestFamily>>(alloc, Bytes{4096});
    BumpArena<TestFamily> other = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});

    // The boxed arena makes its objects in its frame.  The frame gives the
    // positions and the addresses of the objects.  The second arena is no Box,
    // so the arm reaches no writer of a Box of the type of the frame.
    using Position = ::foundation::core::ArenaPosition<Pair, TestFamily>;
    using Made = ::foundation::core::Record<Position, Position, Address, Address>;
    auto [made, made_in] =
        ::foundation::core::with_mut(std::move(held), [alloc, &other](BumpArena<TestFamily>& arena) noexcept {
            Ref<Pair, TestFamily> const first = arena.make<Pair>(alloc, Pair{.key = 7, .count = 3, .flags = 1});
            static_cast<void>(take(arena, 20000));
            Ref<Pair, TestFamily> const later = arena.make<Pair>(alloc, Pair{.key = 9, .count = 4, .flags = 2});
            Ref<Pair, TestFamily> const stranger = other.make<Pair>(alloc, Pair{.key = 5, .count = 1, .flags = 0});
            CRUCIBLE_FATAL_INVARIANT(arena.position_of(stranger).is_none());
            return Made{arena.position_of(first).expect("the arena made the first object"),
                        arena.position_of(later).expect("the arena made the later object"), address_of(first),
                        address_of(later)};
        });
    auto const& [first_at, later_at, first_address, later_address] = made;
    CRUCIBLE_FATAL_INVARIANT(!(first_at == later_at));

    // The Box moves, and the position names the same object, because the
    // arena keeps its blocks and its identity.
    ::foundation::core::Box<BumpArena<TestFamily>> moved = std::move(made_in);
    [[maybe_unused]] auto [is_found, found_in] =
        ::foundation::core::with_mut(std::move(moved), [&first_at, &later_at, &first_address,
                                                        &later_address](BumpArena<TestFamily>& arena) noexcept {
            Ref<Pair, TestFamily> const first_again = arena.at(first_at).expect("the position is of this arena");
            Ref<Pair, TestFamily> const later_again = arena.at(later_at).expect("the position is of this arena");
            return address_of(first_again) == first_address && first_again->key == 7
                && address_of(later_again) == later_address && later_again->key == 9;
        });
    CRUCIBLE_FATAL_INVARIANT(is_found);
    CRUCIBLE_FATAL_INVARIANT(other.at(first_at).is_none());
}

// An object of an arena that holds a run and a link of the arena, each in a slot
// of a frame.
struct Copied {
    ::foundation::core::FrameRunSlot<std::uint32_t const, TestFamily> elements{};
    ::foundation::core::FrameLink<Pair, TestFamily> summary{};
};

// A body of a frame door copies the elements of the frame into an arena that
// it captures, and it keeps the position of the object that names the copy.
// The caller reads the copy and the link through the arena after the list of
// the frame ends.
void test_object_of_a_frame_body_outlives_the_frame() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    BumpArena<TestFamily> arena = ::foundation::core::mint_bump_arena<TestFamily>(Bytes{4096});
    ::foundation::core::Option<::foundation::core::ArenaPosition<Copied, TestFamily>> position{
        ::foundation::core::none};
    {
        auto list = ::foundation::core::mint_small_list<std::uint32_t, 2>(
            ::foundation::core::Quantity<::foundation::core::unit::Element, std::size_t>{4});
        for (std::uint32_t value = 1; value <= 3; ++value)
            CRUCIBLE_FATAL_INVARIANT(list.append(alloc, value).is_ok());
        list.with_view([&arena, &position, alloc](View<std::uint32_t const> run) noexcept {
            Ref<Copied, TestFamily> const made =
                ::foundation::core::with_arena_frame(arena, [run, alloc](auto& frame) noexcept {
                    auto const copied = frame.template make<Copied>(alloc);
                    auto elements = frame.template build_array<std::uint32_t>(
                        alloc, ElementCount{run.size()}, [run](RunStart at) noexcept -> std::uint32_t {
                            return *run.get(at.value().raw()).expect("the position is below the count of the run");
                        });
                    frame.store(copied, &Copied::elements, elements);
                    frame.store(copied, &Copied::summary, frame.template make<Pair>(alloc, Pair{.key = run.size()}));
                    return copied.weaken();
                });
            position = arena.position_of(made);
        });
    }
    auto const held = std::move(position).expect("the body kept the position of its object");
    Ref<Copied, TestFamily> const copied = arena.at(held).expect("the position is of this arena");
    std::uint32_t total = 0;
    for (std::uint32_t const& element : copied->elements.view())
        total += element;
    CRUCIBLE_FATAL_INVARIANT(copied->elements.size() == 3 && total == 6);
    CRUCIBLE_FATAL_INVARIANT(copied->summary.expect("the object links its summary")->key == 3);
}

// The second epoch gets the addresses of the first epoch, and the arena
// commits no step for it.
void test_end_keeps_the_addresses() {
    Scratch scratch{Bytes{4096}};
    struct Addresses {
        Address small;
        Address large;
        Address after;
    };
    auto const fill = [](ScratchEpoch& epoch) noexcept {
        return Addresses{take(epoch, 1000), take(epoch, 20000), take(epoch, 1000)};
    };
    Addresses const first = scratch.arena.with_epoch(fill);
    std::size_t const retained = scratch.arena.retained_bytes();
    std::size_t const committed = scratch.arena.committed_bytes();
    Addresses const second = scratch.arena.with_epoch(fill);
    CRUCIBLE_FATAL_INVARIANT(first.small == second.small);
    CRUCIBLE_FATAL_INVARIANT(first.large == second.large);
    CRUCIBLE_FATAL_INVARIANT(first.after == second.after);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.retained_bytes() == retained);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.committed_bytes() == committed);
}

// An end above the limit gives back the frames of the touched pages past the
// limit, and the arena then serves the next epoch from the same bytes.  The
// pages keep their access, so the committed bytes stay.  The body reads the
// arena through a const reference, which opens no epoch.
void test_end_above_the_limit_gives_back_the_tail() {
    constexpr std::size_t limit = EpochArena<Scratch::Arena>::default_retained_bytes_limit;
    Scratch scratch{Bytes{std::size_t{1} << 20}};
    scratch.arena.with_epoch([&arena = std::as_const(scratch.arena)](ScratchEpoch& epoch) noexcept {
        static_cast<void>(take(epoch, 64));
        static_cast<void>(take(epoch, limit));
        CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() > limit);
    });
    std::size_t const committed = scratch.arena.committed_bytes();
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.retained_bytes() == limit && committed > limit);
    scratch.arena.with_epoch([](ScratchEpoch& epoch) noexcept { static_cast<void>(take(epoch, 64)); });
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.retained_bytes() == limit);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.committed_bytes() == committed && scratch.arena.refused_decommits() == 0);
}

// The mint commits the first step, rounded up to whole pages.  A spend past
// the committed bytes commits at least twice the committed bytes, and at
// least the end of the spend.  The committed bytes stay a whole count of
// pages and stay inside the reservation, which holds the budget of the tag.
void test_commits_double_from_the_first_step() {
    Scratch scratch{Bytes{4096}};
    std::size_t const reserved = scratch.arena.reserved_bytes();
    std::size_t const first = scratch.arena.committed_bytes();
    CRUCIBLE_FATAL_INVARIANT(reserved >= Scratch::Arena::epoch_budget().raw() && first >= 4096 && first < reserved);
    scratch.arena.with_epoch([&arena = std::as_const(scratch.arena), first](ScratchEpoch& epoch) noexcept {
        static_cast<void>(take(epoch, first + 1));
        std::size_t const doubled = arena.committed_bytes();
        CRUCIBLE_FATAL_INVARIANT(doubled >= 2 * first && doubled % first == 0);
        static_cast<void>(take(epoch, 8 * doubled));
        CRUCIBLE_FATAL_INVARIANT(arena.committed_bytes() >= first + 1 + 8 * doubled);
    });
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.committed_bytes() <= reserved);
}

// A retained limit that set_retained_limit sets gives back the frames of the
// touched pages above it at the end of an epoch.  The same epoch under the
// default limit keeps each touched page.  A limit of zero gives back each
// touched page.
void test_set_limit_gives_back_the_pages_above_it() {
    Scratch kept{Bytes{4096}};
    CRUCIBLE_FATAL_INVARIANT(kept.arena.retained_limit()
                             == Bytes{EpochArena<Scratch::Arena>::default_retained_bytes_limit});
    kept.arena.with_epoch([](ScratchEpoch& epoch) noexcept { static_cast<void>(take(epoch, 20000)); });
    CRUCIBLE_FATAL_INVARIANT(kept.arena.retained_bytes() > 4096);

    Scratch limited{Bytes{4096}};
    limited.arena.set_retained_limit(Bytes{4096});
    CRUCIBLE_FATAL_INVARIANT(limited.arena.retained_limit() == Bytes{4096});
    limited.arena.with_epoch([&arena = std::as_const(limited.arena)](ScratchEpoch& epoch) noexcept {
        static_cast<void>(take(epoch, 1000));
        static_cast<void>(take(epoch, 20000));
        CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() > 4096);
    });
    CRUCIBLE_FATAL_INVARIANT(limited.arena.retained_bytes() == 4096);

    Scratch zero{Bytes{4096}};
    zero.arena.set_retained_limit(Bytes{0});
    zero.arena.with_epoch([](ScratchEpoch& epoch) noexcept { static_cast<void>(take(epoch, 64)); });
    CRUCIBLE_FATAL_INVARIANT(zero.arena.retained_bytes() == 0);
}

// The bytes that can hold a frame after count epochs of so many bytes each.
[[nodiscard]] std::size_t retained_after(Scratch& scratch, std::size_t bytes, std::uint32_t count) noexcept {
    for (std::uint32_t turn = 0; turn < count; ++turn)
        scratch.arena.with_epoch([bytes](ScratchEpoch& epoch) noexcept { static_cast<void>(take(epoch, bytes)); });
    return scratch.arena.retained_bytes();
}

// The end of a row gives back each page that no epoch of the row touched, and the row with a large
// epoch keeps the pages of that epoch.  The floor of a row stays.
void test_row_gives_back_the_pages_that_it_did_not_touch() {
    constexpr std::uint32_t row = ::foundation::alloc::kEpochRow;
    constexpr std::size_t floor = ::foundation::alloc::kEpochRowFloor.raw();
    constexpr std::size_t large = 8 * floor;
    Scratch scratch{Bytes{4096}};
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 4096, row) == 4096);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, large, 1) == large);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 4096, row - 1) == large);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 4096, row - 1) == large);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 4096, 1) == floor);

    // A large epoch in each row keeps its pages.
    for (std::uint32_t turn = 0; turn < 3; ++turn) {
        CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, large, 1) == large);
        CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 4096, row - 1) == large);
    }
    // A row of middle epochs keeps the pages of the largest one.
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 2 * floor, 1) == large);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 3 * floor, 1) == large);
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, 2 * floor, row - 2) == 3 * floor);
    // The limit holds also in the middle of a row.
    scratch.arena.set_retained_limit(Bytes{4096});
    CRUCIBLE_FATAL_INVARIANT(retained_after(scratch, large, 1) == 4096);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.refused_decommits() == 0);
}

// A long run of epochs with a mix of sizes commits its steps in its first
// period, and no later epoch commits a step or keeps more pages.  The sizes
// repeat with a period of 3000 turns, because 7919 and 3000 have no common
// factor.
void test_long_run_keeps_its_steps() {
    constexpr std::uint32_t period = 3000;
    Scratch scratch{Bytes{4096}};
    std::size_t retained_after_one_period = 0;
    std::size_t committed_after_one_period = 0;
    for (std::uint32_t turn = 0; turn < 2 * period; ++turn) {
        std::size_t const count = 1 + (std::size_t{turn} * 7919) % period;
        scratch.arena.with_epoch([count](ScratchEpoch& epoch) noexcept {
            for (std::uint32_t index = 0; index < 8; ++index) {
                static_cast<void>(take(epoch, count + std::size_t{index} * 512));
            }
        });
        if (turn == period - 1) {
            retained_after_one_period = scratch.arena.retained_bytes();
            committed_after_one_period = scratch.arena.committed_bytes();
        }
    }
    CRUCIBLE_FATAL_INVARIANT(retained_after_one_period > 0);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.retained_bytes() == retained_after_one_period);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.committed_bytes() == committed_after_one_period);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.retained_bytes()
                             <= EpochArena<Scratch::Arena>::default_retained_bytes_limit);
}

// The value, through a call that the optimizer cannot read, so the code that
// takes it runs at run time.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

// A block size above zero stays above zero after each plus, and a sum past
// the largest size_t saturates there.  A block size of zero does not compile
// (neg_core_arena_block_size_zero).
void test_block_size_stays_above_zero() {
    constexpr ::foundation::core::ArenaBlockSize floor{Bytes{16}};
    static_assert(floor.bytes() == Bytes{16});
    static_assert(floor.plus(Bytes{0}).bytes() == Bytes{16});
    static_assert(floor.plus(Bytes{48}).bytes() == Bytes{64});
    static_assert(floor.plus(Bytes{~std::size_t{0}}).bytes() == Bytes{~std::size_t{0}});
    // A count that the compiler cannot fold.
    Bytes const counted{opaque(std::size_t{240})};
    ::foundation::core::ArenaBlockSize const block = floor.plus(counted);
    CRUCIBLE_FATAL_INVARIANT(block.bytes() == Bytes{256});
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(alloc, block, [alloc](auto& arena) noexcept {
        auto const pair = arena.template make<Pair>(alloc, Pair{.key = 7});
        CRUCIBLE_FATAL_INVARIANT(pair->key == 7);
        CRUCIBLE_FATAL_INVARIANT(arena.retained_bytes() == 256);
    });
}

// The slots of a plan take the first bytes of each epoch: the first slot
// stands at the first byte that an epoch with no plan gives.  Each epoch gives
// each slot the same address, a slot stands at the alignment of its type, a
// type that stands two times in a plan gives two objects, and a run of the
// body comes after the slots.
void test_plan_takes_the_first_bytes_of_each_epoch() {
    using Brand = EpochOf<Scratch::Arena>;
    using Plan = ::foundation::alloc::EpochPlan<std::uint8_t, std::uint64_t, std::uint64_t>;
    struct Places {
        Address byte;
        Address first;
        Address second;
        Address run;
        std::uint64_t sum = 0;
    };
    Scratch scratch{Bytes{4096}};
    Address const base = scratch.arena.with_epoch([](ScratchEpoch& epoch) noexcept { return take(epoch, 1); });
    auto const fill = [](ScratchEpoch& epoch, EpochSlot<std::uint8_t, Brand> byte_slot,
                         EpochSlot<std::uint64_t, Brand> first_slot,
                         EpochSlot<std::uint64_t, Brand> second_slot) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        Ref<std::uint8_t, Brand> const byte = std::move(byte_slot).make(alloc, std::uint8_t{3});
        Ref<std::uint64_t, Brand> const first = std::move(first_slot).make(alloc, std::uint64_t{5});
        Ref<std::uint64_t, Brand> const second = std::move(second_slot).make(alloc, std::uint64_t{7});
        *first += 10;
        return Places{.byte = address_of(byte),
                      .first = address_of(first),
                      .second = address_of(second),
                      .run = take(epoch, 8),
                      .sum = *byte + *first + *second};
    };
    Places const one = scratch.arena.with_epoch<Plan>(fill);
    Places const two = scratch.arena.with_epoch<Plan>(fill);
    CRUCIBLE_FATAL_INVARIANT(one.byte == base && one.sum == 25 && two.sum == 25);
    CRUCIBLE_FATAL_INVARIANT(one.byte == two.byte && one.first == two.first && one.second == two.second);
    CRUCIBLE_FATAL_INVARIANT(one.run == two.run);
    CRUCIBLE_FATAL_INVARIANT(one.first.is_aligned<alignof(std::uint64_t)>()
                             && one.second.is_aligned<alignof(std::uint64_t)>());
    CRUCIBLE_FATAL_INVARIANT(!(one.first == one.second) && !(one.byte == one.first));
    CRUCIBLE_FATAL_INVARIANT(!(one.run == one.byte) && !(one.run == one.first) && !(one.run == one.second));
}

// Builds the objects of two names of one slot, the second after the first
// took the slot.  The two names are two parameters, so no rule sees one name.
template <class Slot>
void make_twice(Slot& first, Slot& second) noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    static_cast<void>(std::move(first).make(alloc, std::uint64_t{1}));
    static_cast<void>(std::move(second).make(alloc, std::uint64_t{2}));
}

// The owner of an epoch arena of a budget of one page of 4 KiB.  The
// reservation rounds it up to a whole page of the host.
struct PageScratch {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    EpochArena<Arena> arena = ::foundation::alloc::mint_epoch_arena<Arena>(Bytes{4096});
};

// The owner of an epoch arena that takes its memory first.  The budget is more than the
// room of a child with a limit.
struct LargeScratch {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4 * ::crucible::test::kChildMargin};
        }
    };
    EpochArena<Arena> arena;

    explicit LargeScratch(::foundation::alloc::EpochBacking<Arena>&& backing) noexcept
        : arena{::foundation::alloc::mint_epoch_arena(std::move(backing))} {}
};

// An arena of memory that its owner took first gives runs as each other arena.  A host
// that refuses the memory gives its error to the owner, and the process goes on.
void test_epoch_arena_of_a_backing(::fixy::TestRunnerCtx const& test) {
    using LargeEpoch = Epoch<EpochOf<LargeScratch::Arena>>;
    LargeScratch scratch{
        ::foundation::alloc::try_back_epoch_arena<LargeScratch::Arena>(Bytes{4096}).expect("the host has the room")};
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.committed_bytes() != 0);
    CRUCIBLE_FATAL_INVARIANT(scratch.arena.reserved_bytes() >= LargeScratch::Arena::epoch_budget().raw());
    bool const is_run = scratch.arena.with_epoch([](LargeEpoch& epoch) noexcept {
        return epoch.array(::foundation::effects::testing::test().alloc, 1, std::byte{0}).is_ok();
    });
    CRUCIBLE_FATAL_INVARIANT(is_run);
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, [&test] noexcept {
            CRUCIBLE_TEST_ASSERT(test, ::foundation::alloc::try_back_epoch_arena<LargeScratch::Arena>(Bytes{4096})
                                           .err()
                                           .is_some_and([](::foundation::os::Errno error) noexcept {
                                               return error == ::foundation::os::Errno::enomem;
                                           }));
        }));
}

// Makes the arenas of two names of one memory.  The two names are two parameters, so no
// rule sees one name.
void make_two_arenas(::foundation::alloc::EpochBacking<LargeScratch::Arena>& first,
                     ::foundation::alloc::EpochBacking<LargeScratch::Arena>& second) noexcept {
    LargeScratch const kept{std::move(first)};
    LargeScratch const refused{std::move(second)};
}

// Memory that a move emptied makes no arena.
void test_epoch_arena_refuses_an_emptied_backing(::fixy::TestRunnerCtx const& test) {
    constexpr ::foundation::core::TextView kText = "an epoch arena takes memory that an EpochBacking holds";
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto backing = ::foundation::alloc::try_back_epoch_arena<LargeScratch::Arena>(Bytes{4096})
                               .expect("the host has the room");
            make_two_arenas(backing, backing);
        },
        kText);
}

// A run past the budget of the tag gives EpochFull with the bytes of the run
// and the bytes that the epoch gave out, and it takes no byte.  So the run
// after the refusals stands where the second run of a plain epoch stands.  A
// count past the largest View passes the budget too.  Each door refuses so:
// array, build_array, which calls its make no time, and write_array, which
// calls its writer no time.  The spend of 1 MiB passes each page size of the
// host.
void test_run_past_the_budget_gives_epoch_full() {
    using PageEpoch = Epoch<EpochOf<PageScratch::Arena>>;
    struct Places {
        Address first;
        Address second;
    };
    struct Refusals {
        ::foundation::alloc::EpochFull full;
        bool is_past_view_full = false;
        bool is_build_full = false;
        bool is_write_full = false;
        Address first;
        Address second;
    };
    PageScratch scratch{};
    Places const plain = scratch.arena.with_epoch(
        [](PageEpoch& epoch) noexcept { return Places{.first = take(epoch, 8), .second = take(epoch, 8)}; });
    Refusals const seen = scratch.arena.with_epoch([](PageEpoch& epoch) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        Address const first = take(epoch, 8);
        auto const full = epoch.array(alloc, std::size_t{1} << 20, std::byte{0});
        bool const is_past_view_full = epoch.array<std::uint64_t>(alloc, ~std::size_t{0} / 4, 0).is_err();
        bool const is_build_full = epoch
                                       .build_array<std::uint64_t>(alloc, ElementCount{std::size_t{1} << 20},
                                                                   [](RunStart) noexcept -> std::uint64_t {
                                                                       ::foundation::core::fatal("a refused run "
                                                                                                 "calls its make");
                                                                   })
                                       .is_err();
        bool const is_write_full = epoch
                                       .write_array<std::uint64_t>(alloc, ElementCount{std::size_t{1} << 20},
                                                                   [](ArenaWriteLease<std::uint64_t>&) noexcept {
                                                                       ::foundation::core::fatal("a refused run "
                                                                                                 "calls its writer");
                                                                   })
                                       .is_err();
        return Refusals{.full = full.err().expect("a run of 1 MiB passes the budget of one page"),
                        .is_past_view_full = is_past_view_full,
                        .is_build_full = is_build_full,
                        .is_write_full = is_write_full,
                        .first = first,
                        .second = take(epoch, 8)};
    });
    CRUCIBLE_FATAL_INVARIANT(seen.full.spend.raw() == (std::size_t{1} << 20) && seen.full.spent.raw() == 8);
    CRUCIBLE_FATAL_INVARIANT(seen.is_past_view_full && seen.is_build_full && seen.is_write_full);
    CRUCIBLE_FATAL_INVARIANT(seen.first == plain.first && seen.second == plain.second);
}

// The mint of a partition plan in an epoch keeps the kind of its refusal.  A
// plan of three indexes takes 48 bytes.  It fits the first bytes of the epoch.
// After a run that leaves fewer bytes than the plan, the mint gives
// PartitionRefusal::ScratchFull, and it calls the counter no time.  The run
// that fills the epoch reads the reservation, so the test holds on each page
// size of the host.
void test_partition_plan_in_an_epoch_keeps_its_refusal() {
    using PageEpoch = Epoch<EpochOf<PageScratch::Arena>>;
    PageScratch scratch{};
    std::size_t const reserved = scratch.arena.reserved_bytes();
    ::foundation::core::FixedArray<std::uint32_t, 3> const counts{2u, 0u, 3u};
    bool const is_kept = scratch.arena.with_epoch([&counts, reserved](PageEpoch& epoch) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        return ::foundation::core::mint_branded_scope(counts.view(), [alloc, &epoch, reserved](auto scope) noexcept {
            std::uint32_t calls = 0;
            auto const count_of = [scope, &calls](auto index) noexcept {
                ++calls;
                return ElementCount{scope.at(index)};
            };
            using Shape = ::foundation::core::PartShape<0>;
            bool const is_planned =
                ::foundation::core::mint_partition_plan<Shape>(scope, count_of, alloc, epoch).is_ok();
            std::uint32_t const planned_calls = calls;
            static_cast<void>(take(epoch, reserved - 48 - 8));
            auto const refused = ::foundation::core::mint_partition_plan<Shape>(scope, count_of, alloc, epoch);
            return is_planned && planned_calls == 3 && calls == 3
                && refused.err().expect("the run of the plan passes the budget")
                       == ::foundation::core::PartitionRefusal::ScratchFull;
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_kept);
}

// Each wrong use that a type cannot refuse ends the process: an array of a
// BumpArena past the largest View, and a make of a slot that a make took.
// Each wrong use runs in a child through expect_dies of the Check family.
void test_wrong_uses_end_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
            ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
                static_cast<void>(arena.template array<std::uint64_t>(alloc, ~std::size_t{0} / 4, 0));
            });
        },
        ::foundation::core::TextView{
            "foundation: fatal: an array of 4611686018427387903 elements of 8 bytes in an arena is longer than "
            "the largest View"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            using Brand = EpochOf<PageScratch::Arena>;
            PageScratch scratch{};
            scratch.arena.with_epoch<::foundation::alloc::EpochPlan<std::uint64_t>>(
                [](Epoch<Brand>& /*epoch*/, EpochSlot<std::uint64_t, Brand> slot) noexcept { make_twice(slot, slot); });
        },
        ::foundation::core::TextView{"foundation: fatal: a make of an empty slot of an epoch"});
}

// The property: arrays of random counts and alignments in random epochs sit
// at their alignment and never overlap.  Each array holds its own fill after
// each later array of the epoch, so a later array wrote none of its bytes.
// The fills of the epoch are the model.  A run draws the count of each array
// and the gate of a small odd array before it opens the epoch, because a
// frame door refuses a body that holds the Draw.
struct EpochRequest {
    std::size_t count = 0;
    // An odd array of one word comes before the array when the gate is 0.
    std::uint64_t odd_gate = 0;
};

void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the arrays of an epoch keep their alignment and their fill", RunCount{64},
             [](Draw& draw) noexcept {
                 ::foundation::core::FixedArray<EpochRequest, 32> requests{};
                 for (auto const position : requests.indices()) {
                     std::size_t const count = draw.integer<std::size_t>(1, 40);
                     requests.set(position, EpochRequest{count, draw.integer<std::uint64_t>(0, 1)});
                 }
                 Scratch scratch{Bytes{512}};
                 bool is_right = true;
                 scratch.arena.with_epoch([&requests, &is_right](ScratchEpoch& epoch) noexcept {
                     ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
                     ::foundation::core::FixedArray<View<Wide const>, 32> arrays{};
                     for (auto const position : arrays.indices()) {
                         EpochRequest const request = requests.at(position);
                         std::uint64_t const fill = position.raw() + 1;
                         if (request.odd_gate == 0) {
                             auto const odd =
                                 epoch.array<std::uint32_t>(alloc, 1, 0).expect("the budget holds the run");
                             is_right = is_right && first_address(odd.view()).is_aligned<alignof(std::uint32_t)>();
                         }
                         auto const lines_run =
                             epoch.array(alloc, request.count, Wide{.first = fill}).expect("the budget holds the run");
                         View<Wide const> const lines = lines_run.view();
                         arrays.set(position, lines);
                         is_right = is_right && first_address(arrays.at(position)).is_aligned<64>();
                     }
                     for (auto [position, slot] : arrays.enumerate()) {
                         for (Wide const& line : *slot) {
                             is_right = is_right && line.first == position.raw() + 1 && line.last == 0;
                         }
                     }
                 });
                 return is_right;
             });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_make_builds_the_object();
    test_ref_of_an_object_of_a_scope_has_the_brand_of_its_arena();
    test_array_fills_each_element();
    test_loan_of_an_outer_scope_leaves_an_inner_call();
    test_object_of_an_inner_scope_keeps_a_loan_of_an_outer_one();
    test_holder_in_an_inner_scope_keeps_a_loan_of_an_outer_one();
    test_named_body_shows_the_calls_of_its_captures();
    test_window_keeps_the_run();
    test_empty_array_takes_no_bytes();
    test_build_array_builds_each_element();
    test_write_array_writes_each_element_one_time();
    test_write_array_refuses_a_run_that_the_writer_did_not_fill(test);
    test_large_request_takes_its_own_block();
    test_family_arena_lives_in_a_box();
    test_first_block_for_a_fill_now<4096>();
    test_first_block_for_a_fill_now<std::size_t{5} << 20>();
    test_position_names_its_object_in_its_arena();
    test_object_of_a_frame_body_outlives_the_frame();
    test_end_keeps_the_addresses();
    test_end_above_the_limit_gives_back_the_tail();
    test_commits_double_from_the_first_step();
    test_set_limit_gives_back_the_pages_above_it();
    test_row_gives_back_the_pages_that_it_did_not_touch();
    test_long_run_keeps_its_steps();
    test_plan_takes_the_first_bytes_of_each_epoch();
    test_epoch_arena_of_a_backing(test);
    test_epoch_arena_refuses_an_emptied_backing(test);
    test_run_past_the_budget_gives_epoch_full();
    test_partition_plan_in_an_epoch_keeps_its_refusal();
    test_block_size_stays_above_zero();
    test_wrong_uses_end_the_process(test);
    test_agrees_with_plain_model(test, plan);
    return 0;
}
