// Tests of foundation/core/Atomic.h: Atomic, the word of a value, the cell of
// one writer, the cell of one filler, the swap of the sequentially consistent
// order, the seed of a count, the claim of a thread, CacheLine and Tally,
// alone and under contention.  The tsan preset runs the same binary, so each
// order that the names claim is checked by ThreadSanitizer too.  The test is
// a fixy test, because foundation starts no thread: the fork of
// fixy/concurrent/PermissionFork.h starts the four threads.  Each test under
// contention asserts an invariant of the values, and no test reads a clock.
// The models of one cell run as properties of fixy/check/Property.h, which
// shrink a failure to a short sequence of steps.

#include <foundation/core/Atomic.h>

#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/AtomicCells.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace worker_tags {
struct First;
struct Second;
struct Third;
struct Fourth;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<First, Second, Third, Fourth>;
};
struct First {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Second {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Third {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Fourth {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace worker_tags

// A seat number that is never zero.  The assignment is user-provided, so the
// seat is not trivially copyable, and no cast makes a seat from bytes.  Its
// class states the word of its cell with the members of the word protocol:
// the number, with zero as the empty word.  The member niche lets an Option
// of a seat copy.
class Seat {
    std::uint32_t number_ = 1;
    constexpr explicit Seat(std::uint32_t number) noexcept : number_{number} {}

public:
    // The seat of a number that is not zero.
    [[nodiscard]] static Seat of(std::uint32_t number) noexcept {
        CRUCIBLE_FATAL_INVARIANT(number != 0);
        return Seat{number};
    }
    constexpr Seat(Seat const&) noexcept = default;
    constexpr Seat& operator=(Seat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }
    [[nodiscard]] constexpr std::uint32_t number() const noexcept { return number_; }
    [[nodiscard]] static constexpr Seat niche_empty(::foundation::core::niche_key<Seat> const&) noexcept {
        return Seat{0};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<Seat> const&) const noexcept {
        return number_ == 0;
    }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr Seat from_atomic_word(::foundation::core::atomic_word_key<Seat> const&,
                                                         atomic_word_type word) noexcept {
        return Seat{word};
    }
};

// A seat of the same shape, whose protocol has a defect: to_atomic_word gives
// the empty word for the seat 1.
class LossySeat {
    std::uint32_t number_ = 1;
    constexpr explicit LossySeat(std::uint32_t number) noexcept : number_{number} {}

public:
    [[nodiscard]] static LossySeat of(std::uint32_t number) noexcept {
        CRUCIBLE_FATAL_INVARIANT(number != 0);
        return LossySeat{number};
    }
    constexpr LossySeat(LossySeat const&) noexcept = default;
    constexpr LossySeat& operator=(LossySeat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }
    [[nodiscard]] static constexpr LossySeat niche_empty(::foundation::core::niche_key<LossySeat> const&) noexcept {
        return LossySeat{0};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<LossySeat> const&) const noexcept {
        return number_ == 0;
    }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_ - 1; }
    [[nodiscard]] static constexpr LossySeat from_atomic_word(::foundation::core::atomic_word_key<LossySeat> const&,
                                                              atomic_word_type word) noexcept {
        return LossySeat{word + 1};
    }
};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::address_of;
using ::foundation::core::Atomic;
using ::foundation::core::CacheLine;
using ::foundation::core::Counter;
using ::foundation::core::mint_sole_writer;
using ::foundation::core::Tally;
using ::foundation::core::ThreadClaim;
using ::foundation::core::ThreadIdentity;
using ::foundation::core::to;

// The roles of the writers of the tests.
struct HeadRole {};
struct TailRole {};

// True when the address of the mint with a target type of the brand Held
// gives a function, as deduction from the target type would.  The result
// type holds the brand in a context that deduction cannot set, so a target
// type of a held brand gives no second writer of it.
template <class Held>
concept AddressTakesBrand = requires {
    static_cast<::foundation::core::SoleWriter<HeadRole, Held> (*)() noexcept>(&mint_sole_writer<HeadRole>);
};

namespace eff = ::foundation::effects;
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

enum class Phase : std::uint8_t {
    idle,
    busy,
    done
};

constexpr std::uint64_t steps_per_worker = 20000;

// A thread of a case with many waits for its peers spins for kWaitSpinNanos,
// and then parks on the event count that a peer notifies after its step.
// The spin is longer than a step when each thread has a core, so the threads
// race with no park.  A thread whose peer has no core parks, and its core
// runs the peer.
constexpr std::uint32_t kWaitSpinNanos = 20000;
using WaitPolicy = ::fixy::concurrent::SpinThenPark<kWaitSpinNanos>;

// The value that a compare-and-swap read: the value of its refusal, or the
// expected value of a swap that stored.
template <class T>
[[nodiscard]] T
observed_by(::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<T>> const& outcome,
            T expected) noexcept {
    return outcome.match([expected](::foundation::core::Unit) noexcept { return expected; },
                         [](::foundation::core::CasRefusal<T> refusal) noexcept { return refusal.observed; });
}

// Runs the same body on four threads at the same time, and returns after
// each thread joins.
template <class Body>
void run_on_four_threads(Body const& body) {
    auto whole = ::foundation::permissions::mint_permission_root<worker_tags::Whole>();
    using WholeBrand = ::foundation::brand::brand_of_t<decltype(whole)>;
    using ::foundation::permissions::WriteView;
    auto started = ::fixy::concurrent::mint_permission_fork<worker_tags::First, worker_tags::Second, worker_tags::Third,
                                                            worker_tags::Fourth>(
        WorkerCtx{eff::testing::bg()}, std::move(whole),
        [&body](WriteView<worker_tags::First, WholeBrand> const&, auto const&) noexcept { body(); },
        [&body](WriteView<worker_tags::Second, WholeBrand> const&, auto const&) noexcept { body(); },
        [&body](WriteView<worker_tags::Third, WholeBrand> const&, auto const&) noexcept { body(); },
        [&body](WriteView<worker_tags::Fourth, WholeBrand> const&, auto const&) noexcept { body(); });
    auto rebuilt = std::move(started).expect("the fork starts a thread for each child");
    ::foundation::linear::drop(std::move(rebuilt));
}

// Runs the same body on four threads at the same time, for a probe of the
// memory orders, and returns after each thread joins.  The body shares a
// plain payload that the orders of the probe publish, so it runs through the
// raw probe of the thread door (the raw probe of fixy/os/ThreadTasks.h).
template <class Body>
void probe_on_four_threads(Body const& body) {
    auto each = [&body]() noexcept { body(); };
    ::fixy::thread::run_joined_raw_probe(
        WorkerCtx{eff::testing::bg()}, ::fixy::TestRunnerCtx{eff::testing::test()},
        "a probe of the memory orders of an atomic: the body shares a plain payload that the orders publish",
        ::fixy::thread::ThreadOptions{}, auto{each}, auto{each}, auto{each}, std::move(each))
        .expect("the probe starts four threads with the default options");
}

void test_single_thread_operations() {
    Atomic<std::uint64_t> counter{5};
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 5);
    counter.store_release(9);
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 9);
    CRUCIBLE_FATAL_INVARIANT(counter.fetch_add_acq_rel(3) == 9);
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 12);

    auto const swapped = counter.cas_acq_rel(12, 20);
    CRUCIBLE_FATAL_INVARIANT(swapped.is_ok() && swapped.err().is_none());
    auto const refused = counter.cas_acq_rel(12, 30);
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && observed_by(refused, std::uint64_t{12}) == 20);
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 20);

    Atomic<std::uint8_t> small{255};
    CRUCIBLE_FATAL_INVARIANT(small.fetch_add_acq_rel(1) == 255);
    CRUCIBLE_FATAL_INVARIANT(small.load_acquire() == 0);

    Atomic<std::int32_t> signed_cell{-3};
    CRUCIBLE_FATAL_INVARIANT(signed_cell.fetch_add_acq_rel(5) == -3);
    CRUCIBLE_FATAL_INVARIANT(signed_cell.load_acquire() == 2);

    Atomic<Phase> phase{Phase::idle};
    CRUCIBLE_FATAL_INVARIANT(phase.cas_acq_rel(Phase::idle, Phase::busy).is_ok());
    CRUCIBLE_FATAL_INVARIANT(phase.load_acquire() == Phase::busy);
    phase.store_release(Phase::done);
    CRUCIBLE_FATAL_INVARIANT(phase.load_acquire() == Phase::done);

    Atomic<bool> flag{};
    CRUCIBLE_FATAL_INVARIANT(!flag.load_acquire());
    CRUCIBLE_FATAL_INVARIANT(flag.cas_acq_rel(false, true).is_ok());
    CRUCIBLE_FATAL_INVARIANT(flag.cas_acq_rel(false, true).is_err());

    Tally refusals{};
    refusals.add(2);
    refusals.add(5);
    CRUCIBLE_FATAL_INVARIANT(refusals.read() == 7);
}

void test_read_modify_write_operations() {
    Atomic<std::uint32_t> bits{0b0101u};
    CRUCIBLE_FATAL_INVARIANT(bits.exchange_acq_rel(0b1100u) == 0b0101u);
    CRUCIBLE_FATAL_INVARIANT(bits.fetch_or_acq_rel(0b0011u) == 0b1100u);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0b1111u);
    CRUCIBLE_FATAL_INVARIANT(bits.fetch_and_acq_rel(0b1010u) == 0b1111u);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0b1010u);
    CRUCIBLE_FATAL_INVARIANT(bits.fetch_sub_acq_rel(0b1011u) == 0b1010u);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0xFFFFFFFFu);

    Atomic<std::int64_t> signed_bound{-5};
    CRUCIBLE_FATAL_INVARIANT(signed_bound.fetch_max_acq_rel(-9) == -5);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.load_acquire() == -5);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.fetch_max_acq_rel(-2) == -5);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.load_acquire() == -2);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.fetch_min_acq_rel(-1) == -2);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.load_acquire() == -2);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.fetch_min_acq_rel(-40) == -2);
    CRUCIBLE_FATAL_INVARIANT(signed_bound.load_acquire() == -40);

    Atomic<std::uint8_t> unsigned_bound{200};
    CRUCIBLE_FATAL_INVARIANT(unsigned_bound.fetch_max_acq_rel(255) == 200);
    CRUCIBLE_FATAL_INVARIANT(unsigned_bound.fetch_min_acq_rel(0) == 255);
    CRUCIBLE_FATAL_INVARIANT(unsigned_bound.load_acquire() == 0);

    Atomic<std::int32_t> signed_count{std::int32_t{-2147483647 - 1}};
    CRUCIBLE_FATAL_INVARIANT(signed_count.fetch_sub_acq_rel(1) == -2147483647 - 1);
    CRUCIBLE_FATAL_INVARIANT(signed_count.load_acquire() == 2147483647);

    Atomic<Phase> phase{Phase::idle};
    CRUCIBLE_FATAL_INVARIANT(phase.exchange_acq_rel(Phase::done) == Phase::idle);
    CRUCIBLE_FATAL_INVARIANT(phase.load_acquire() == Phase::done);
}

// A weak compare-and-swap can fail when the cell holds the expected value, so
// the swap runs in a loop.  A refusal of a different value is never spurious,
// and it reads the value of the cell.
void test_weak_cas_and_xor() {
    Atomic<std::uint64_t> cell{4};
    std::uint64_t seen = 4;
    for (;;) {
        auto const outcome = cell.cas_weak_acq_rel(seen, 11);
        if (outcome.is_ok()) break;
        seen = observed_by(outcome, seen);
    }
    CRUCIBLE_FATAL_INVARIANT(seen == 4 && cell.load_acquire() == 11);
    auto const refused = cell.cas_weak_acq_rel(4, 30);
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && observed_by(refused, std::uint64_t{4}) == 11);
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire() == 11);

    Atomic<Phase> phase{Phase::idle};
    while (phase.cas_weak_acq_rel(Phase::idle, Phase::busy).is_err()) {}
    CRUCIBLE_FATAL_INVARIANT(phase.load_acquire() == Phase::busy);

    Atomic<std::uint32_t> bits{0b0110u};
    CRUCIBLE_FATAL_INVARIANT(bits.fetch_xor_acq_rel(0b0011u) == 0b0110u);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0b0101u);
    CRUCIBLE_FATAL_INVARIANT(bits.fetch_xor_acq_rel(0b0101u) == 0b0101u);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0u);
    Atomic<std::uint8_t> small{0xF0u};
    CRUCIBLE_FATAL_INVARIANT(small.fetch_xor_acq_rel(0xFFu) == 0xF0u);
    CRUCIBLE_FATAL_INVARIANT(small.load_acquire() == 0x0Fu);
}

// A count adds, subtracts and keeps a bound with relaxed order.  Unsigned
// and signed arithmetic wrap, as in the cell of each thread.
void test_count_single_thread() {
    Atomic<std::uint64_t, Counter> count{};
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_add_relaxed(5) == 0);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_sub_relaxed(2) == 5);
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 3);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_max_relaxed(2) == 3);
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 3);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_max_relaxed(9) == 3);
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 9);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_min_relaxed(10) == 9);
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 9);
    CRUCIBLE_FATAL_INVARIANT(count.fetch_min_relaxed(1) == 9);
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 1);

    Atomic<std::uint8_t, Counter> small{std::uint8_t{255}};
    CRUCIBLE_FATAL_INVARIANT(small.fetch_add_relaxed(1) == 255);
    CRUCIBLE_FATAL_INVARIANT(small.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(small.fetch_sub_relaxed(1) == 0);
    CRUCIBLE_FATAL_INVARIANT(small.load_acquire() == 255);

    Atomic<std::int32_t, Counter> signed_count{-3};
    CRUCIBLE_FATAL_INVARIANT(signed_count.fetch_add_relaxed(5) == -3);
    CRUCIBLE_FATAL_INVARIANT(signed_count.fetch_min_relaxed(-10) == 2);
    CRUCIBLE_FATAL_INVARIANT(signed_count.fetch_max_relaxed(-20) == -10);
    CRUCIBLE_FATAL_INVARIANT(signed_count.load_acquire() == -10);
}

// Two words with no padding, so a cell holds the pair as one word.
struct Pair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};

[[nodiscard]] bool same_pair(Pair left, Pair right) noexcept {
    return left.first == right.first && left.second == right.second;
}

void test_class_value() {
    Atomic<Pair> cell{};
    CRUCIBLE_FATAL_INVARIANT(same_pair(cell.load_acquire(), Pair{0, 0}));
    cell.store_release(Pair{1, 2});
    CRUCIBLE_FATAL_INVARIANT(same_pair(cell.load_acquire(), Pair{1, 2}));
    CRUCIBLE_FATAL_INVARIANT(same_pair(cell.exchange_acq_rel(Pair{3, 4}), Pair{1, 2}));

    auto const refused = cell.cas_acq_rel(Pair{3, 5}, Pair{7, 7});
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && same_pair(observed_by(refused, Pair{3, 5}), Pair{3, 4}));
    auto const swapped = cell.cas_acq_rel(Pair{3, 4}, Pair{8, 9});
    CRUCIBLE_FATAL_INVARIANT(swapped.is_ok() && same_pair(cell.load_acquire(), Pair{8, 9}));

    cell.store_release(Pair{10, 11});
    CRUCIBLE_FATAL_INVARIANT(same_pair(cell.load_acquire(), Pair{10, 11}));
}

// A slot number with a niche: the largest value is the empty value, and no
// slot holds it.  An Option of it has the four bytes of the slot and one bit
// pattern for each value, so a cell holds the Option as one word.
struct SlotNumber {
    std::uint32_t raw = 0;
    [[nodiscard]] static constexpr SlotNumber niche_empty(::foundation::core::niche_key<SlotNumber> const&) noexcept {
        return SlotNumber{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(::foundation::core::niche_key<SlotNumber> const&) const noexcept {
        return raw == 0xFFFFFFFFu;
    }
};

using SlotOption = ::foundation::core::Option<SlotNumber>;

// True when the Option holds the slot of the number raw.
[[nodiscard]] bool holds_slot(SlotOption option, std::uint32_t raw) noexcept {
    return std::move(option).match([raw](SlotNumber slot) noexcept { return slot.raw == raw; },
                                   []() noexcept { return false; });
}

// A cell of a niche Option: an empty cell, a full cell, and a
// compare-and-swap that compares the Option as one word.
void test_niche_option_cell() {
    Atomic<SlotOption> cell{};
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());
    cell.store_release(SlotOption::some(SlotNumber{7}));
    CRUCIBLE_FATAL_INVARIANT(holds_slot(cell.load_acquire(), 7));
    CRUCIBLE_FATAL_INVARIANT(holds_slot(cell.exchange_acq_rel(SlotOption{}), 7));
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());

    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(SlotOption{}, SlotOption::some(SlotNumber{3})).is_ok());
    auto const refused = cell.cas_acq_rel(SlotOption{}, SlotOption::some(SlotNumber{4}));
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && holds_slot(observed_by(refused, SlotOption{}), 3));
    // A full Option of a different slot is a different value.
    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(SlotOption::some(SlotNumber{4}), SlotOption{}).is_err());
    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(SlotOption::some(SlotNumber{3}), SlotOption{}).is_ok());
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());

    // The slot 0 has zero bytes, and its Option is full.
    cell.store_release(SlotOption::some(SlotNumber{0}));
    CRUCIBLE_FATAL_INVARIANT(holds_slot(cell.load_acquire(), 0));

    auto writer = mint_sole_writer<HeadRole>();
    Atomic<SlotOption, decltype(writer)> owned{writer};
    CRUCIBLE_FATAL_INVARIANT(owned.load_owned(writer).is_none());
    owned.store_release(writer, SlotOption::some(SlotNumber{9}));
    CRUCIBLE_FATAL_INVARIANT(holds_slot(owned.load_owned(writer), 9) && holds_slot(owned.load_acquire(), 9));
    ::foundation::linear::drop(std::move(writer));
}

using SeatOption = ::foundation::core::Option<Seat>;

// The number of a full Option, or zero for an empty Option.  No seat has the
// number zero.
[[nodiscard]] std::uint32_t number_or_zero(SeatOption option) noexcept {
    return std::move(option).match([](Seat seat) noexcept { return seat.number(); },
                                   []() noexcept { return std::uint32_t{0}; });
}

// The Option of a number of the model: empty for zero, and full for each
// other number.
[[nodiscard]] SeatOption option_of(std::uint32_t number) noexcept {
    return number == 0 ? SeatOption{} : SeatOption::some(Seat::of(number));
}

// A cell of a value with a word: the cell holds the number of the seat, and a
// compare-and-swap compares the numbers.
void test_word_cell() {
    Atomic<Seat> cell{Seat::of(3)};
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().number() == 3);
    cell.store_release(Seat::of(5));
    CRUCIBLE_FATAL_INVARIANT(cell.exchange_acq_rel(Seat::of(6)).number() == 5);
    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(Seat::of(6), Seat::of(7)).is_ok());
    auto const refused = cell.cas_acq_rel(Seat::of(6), Seat::of(8));
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && observed_by(refused, Seat::of(6)).number() == 7);
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().number() == 7);

    auto writer = mint_sole_writer<TailRole>();
    Atomic<Seat, decltype(writer)> owned{writer, Seat::of(2)};
    owned.store_release(writer, Seat::of(owned.load_owned(writer).number() + 1));
    CRUCIBLE_FATAL_INVARIANT(owned.load_owned(writer).number() == 3 && owned.load_acquire().number() == 3);
    ::foundation::linear::drop(std::move(writer));
}

// A cell of an Option of a value with a word: the empty word is the empty
// Option, and the cell makes no seat from it.
void test_word_option_cell() {
    Atomic<SeatOption> cell{};
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());
    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(SeatOption{}, option_of(4)).is_ok());
    auto const refused = cell.cas_acq_rel(SeatOption{}, option_of(9));
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && number_or_zero(observed_by(refused, SeatOption{})) == 4);
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(cell.exchange_acq_rel(SeatOption{})) == 4);
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());

    auto writer = mint_sole_writer<TailRole>();
    Atomic<SeatOption, decltype(writer)> owned{writer};
    CRUCIBLE_FATAL_INVARIANT(owned.load_owned(writer).is_none());
    owned.store_release(writer, option_of(2));
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(owned.load_owned(writer)) == 2);
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(owned.load_acquire()) == 2);
    ::foundation::linear::drop(std::move(writer));
}

// The owner of the slots of a stash: the one filler of each slot of the role
// StashRole.  Only this class makes the proof of the filler, and its fill is
// the one door that takes it.
struct StashRole {};
class StashOwner final {
public:
    using Slot = Atomic<Seat, ::foundation::core::SoleFiller<StashOwner, StashRole>>;

    // Fills slot with the seat of number, or gives the seat back when the
    // slot is full.
    [[nodiscard]] static SeatOption fill(Slot& slot, std::uint32_t number) noexcept {
        return slot.fill(::foundation::SoleWriterProof<StashOwner, StashRole>{}, Seat::of(number));
    }
};

// The cell of one filler: an empty slot takes a fill, a full slot gives the
// value of a fill back and keeps its own, and a take empties the slot once.
void test_filler_cell_single_thread() {
    StashOwner::Slot slot{};
    CRUCIBLE_FATAL_INVARIANT(slot.load_acquire().is_none() && slot.take().is_none());
    CRUCIBLE_FATAL_INVARIANT(StashOwner::fill(slot, 4).is_none());
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(slot.load_acquire()) == 4);
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(StashOwner::fill(slot, 9)) == 9);
    CRUCIBLE_FATAL_INVARIANT(number_or_zero(slot.take()) == 4);
    CRUCIBLE_FATAL_INVARIANT(slot.take().is_none() && slot.load_acquire().is_none());
    CRUCIBLE_FATAL_INVARIANT(StashOwner::fill(slot, 9).is_none() && number_or_zero(slot.take()) == 9);
}

// One filler fills a slot with the seats 1 to steps_per_worker, and three
// takers race to take them.  Each seat is taken once: the count of the takes
// and the sum of the seats agree with the seats of the filler.  The filler
// waits on room until its fill goes in, and then notifies seats.  Each taker
// waits on seats until its take gives a seat or each seat is taken, and then
// notifies room.  The taker of the last seat notifies each other taker, so
// each one reads the end.
void test_filler_cell_under_contention() {
    CacheLine<StashOwner::Slot> slot{};
    CacheLine<Tally> taken{};
    CacheLine<Tally> taken_sum{};
    ::fixy::concurrent::EventCount seats{};
    ::fixy::concurrent::EventCount room{};
    auto fill = [&slot, &seats, &room](auto const& thread_ctx) noexcept {
        for (std::uint32_t number = 1; number <= steps_per_worker; ++number) {
            ::fixy::concurrent::wait_for<WaitPolicy>(
                thread_ctx, room, [&slot, number]() noexcept { return StashOwner::fill(*slot, number).is_none(); });
            seats.notify_one(thread_ctx);
        }
    };
    auto take = [&slot, &taken, &taken_sum, &seats, &room](auto const& thread_ctx) noexcept {
        for (;;) {
            std::uint32_t number = 0;
            ::fixy::concurrent::wait_for<WaitPolicy>(thread_ctx, seats, [&slot, &taken, &number]() noexcept {
                number = number_or_zero(slot->take());
                return number != 0 || taken->read() >= steps_per_worker;
            });
            if (number == 0) return;
            room.notify_one(thread_ctx);
            taken_sum->add(number);
            taken->add(1);
            if (taken->read() >= steps_per_worker) seats.notify_all(thread_ctx);
        }
    };
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    auto take_on_three_threads = [&ctx, &take]() noexcept {
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, auto{take}, auto{take}, auto{take})
            .expect("the door starts the three takers with the default options");
    };
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(fill), take_on_three_threads)
        .expect("the door starts the filler with the default options");
    CRUCIBLE_FATAL_INVARIANT(taken->read() == steps_per_worker);
    CRUCIBLE_FATAL_INVARIANT(taken_sum->read() == steps_per_worker * (steps_per_worker + 1) / 2);
    CRUCIBLE_FATAL_INVARIANT(slot->load_acquire().is_none());
}

// The most steps of one run, and the count of the runs of each property of
// one cell: about 16384 steps, at 64 steps in a run on average.
inline constexpr std::size_t kMaxCellSteps = 128;
inline constexpr std::uint64_t kCellRuns = 256;

// One step of the property of a cell of an Option of a seat: the number of
// the seat, the operation (a store for 0, an exchange for 1, and else a
// compare-and-swap), and the number that a compare-and-swap expects.
struct OptionStep {
    std::uint32_t number = 0;
    std::uint32_t operation = 0;
    std::uint32_t expected = 0;
};

// The property: a random sequence of stores, exchanges and compare-and-swap
// operations on a cell of an Option of a seat agrees with a plain model, a
// number with zero for the empty Option.  A run draws its steps first, so a
// failure shrinks to a short sequence.
void test_word_option_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the Option cell of a seat agrees with a model", RunCount{kCellRuns}, [](Draw& draw) noexcept {
        ::foundation::core::FixedList<OptionStep, kMaxCellSteps> const steps =
            draw.list<kMaxCellSteps>([](Draw& inner) noexcept {
                std::uint32_t const number = inner.integer<std::uint32_t>(0, 3);
                std::uint32_t const operation = inner.integer<std::uint32_t>(0, 2);
                std::uint32_t const expected = inner.integer<std::uint32_t>(0, 3);
                return OptionStep{.number = number, .operation = operation, .expected = expected};
            });
        Atomic<SeatOption> cell{};
        std::uint32_t model = 0;
        for (OptionStep const& step : steps) {
            std::uint32_t const number = step.number;
            switch (step.operation) {
                case 0:
                    cell.store_release(option_of(number));
                    model = number;
                    break;
                case 1:
                    if (number_or_zero(cell.exchange_acq_rel(option_of(number))) != model) return false;
                    model = number;
                    break;
                default: {
                    std::uint32_t const expected = step.expected;
                    auto const outcome = cell.cas_acq_rel(option_of(expected), option_of(number));
                    if (outcome.is_ok() != (expected == model)) return false;
                    if (number_or_zero(observed_by(outcome, option_of(expected))) != model) return false;
                    if (outcome.is_ok()) model = number;
                    break;
                }
            }
            if (number_or_zero(cell.load_acquire()) != model) return false;
        }
        return true;
    });
}

// A protocol whose to_word gives the empty word for a value would make a full
// Option read back as empty.  The store of that Option ends the process.  It
// runs in a child through expect_dies of the Check family.
void test_word_option_store_of_empty_word_aborts() {
    using LossyOption = ::foundation::core::Option<LossySeat>;
    Atomic<LossyOption> cell{};
    ::fixy::check::expect_dies(
        ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
        [&cell] noexcept { cell.store_release(LossyOption::some(LossySeat::of(1))); },
        ::fixy::TextView{"foundation: fatal: atomic_word: to_word gave empty_word for the payload of a full Option, "
                         "and the cell would read the Option back as empty"});
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());
    cell.store_release(LossyOption::some(LossySeat::of(2)));
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_some());
}

// The brand of the slots of the word test, and a slot that states it.  A Ref
// of a branded object takes the brand of the object, so to() of two slots
// gives one Ref type, and one cell holds the two Refs.
struct SlotBrand {};

struct BrandedSlot {
    using brand_type = SlotBrand;
    int value = 0;
};

using SlotRef = ::foundation::core::Ref<BrandedSlot, SlotBrand>;
using RefOption = ::foundation::core::Option<SlotRef>;
using RefWord = ::foundation::core::atomic_word<SlotRef>;

// True when a key of the type Key opens the from_word of a Ref, and from_word
// then gives a Ref with no throw.
template <class Key>
concept OpensRefWord = requires(Key const& key) {
    { RefWord::from_word(key, RefWord::empty_word) } noexcept -> std::same_as<SlotRef>;
};

// True when the Option holds a Ref of the slot.
[[nodiscard]] bool holds_object(RefOption option, BrandedSlot& slot) noexcept {
    return std::move(option).match(
        [&slot](SlotRef ref) noexcept { return ::foundation::core::same_object(ref, to(slot)); },
        []() noexcept { return false; });
}

// The word of a Ref: a cell of an Option of a Ref holds the pointer of the
// object, each read lends the object again with the brand of the Ref, and the
// empty Option is the null word.  The word protocol takes only the key of its
// cell, and the door of a Ref takes no key of the Atomic family.
void test_ref_word_round_trip() {
    static_assert(::foundation::core::AtomicWordProtocol<SlotRef>);
    static_assert(::foundation::core::AtomicValue<RefOption> && sizeof(Atomic<RefOption>) == sizeof(RefOption));
    static_assert(OpensRefWord<::foundation::core::atomic_word_key<SlotRef>>);
    static_assert(!OpensRefWord<::foundation::core::atomic_word_key<int>>);
    static_assert(!std::is_constructible_v<SlotRef, BrandedSlot&, ::foundation::core::atomic_word_key<SlotRef> const&>);

    BrandedSlot first{.value = 1};
    BrandedSlot second{.value = 2};
    static_assert(std::is_same_v<decltype(to(first)), SlotRef>);
    Atomic<RefOption> cell{};
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());
    cell.store_release(RefOption::some(to(first)));
    CRUCIBLE_FATAL_INVARIANT(holds_object(cell.load_acquire(), first));
    CRUCIBLE_FATAL_INVARIANT(holds_object(cell.exchange_acq_rel(RefOption::some(to(second))), first));
    CRUCIBLE_FATAL_INVARIANT(holds_object(cell.load_acquire(), second));

    auto const refused = cell.cas_acq_rel(RefOption::some(to(first)), RefOption{});
    CRUCIBLE_FATAL_INVARIANT(refused.is_err() && holds_object(observed_by(refused, RefOption{}), second));
    CRUCIBLE_FATAL_INVARIANT(cell.cas_acq_rel(RefOption::some(to(second)), RefOption{}).is_ok());
    CRUCIBLE_FATAL_INVARIANT(cell.load_acquire().is_none());

    // A cell of a Ref gives Refs of its brand, and each one reaches the
    // object of the Ref that the cell holds.
    Atomic<SlotRef> plain{to(first)};
    static_assert(std::is_same_v<decltype(plain.load_acquire()), SlotRef>);
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::same_object(plain.load_acquire(), to(first)));
    plain.load_acquire()->value = 5;
    CRUCIBLE_FATAL_INVARIANT(first.value == 5);
}

void test_cache_line() {
    CacheLine<Atomic<std::uint64_t>> head{std::uint64_t{4}};
    CacheLine<Tally> tally{};
    CRUCIBLE_FATAL_INVARIANT(head->load_acquire() == 4);
    (*head).store_release(8);
    CRUCIBLE_FATAL_INVARIANT((*head).load_acquire() == 8);
    tally->add(1);
    CRUCIBLE_FATAL_INVARIANT(tally->read() == 1);
    CacheLine<Atomic<std::uint64_t>> const& read_only = head;
    CRUCIBLE_FATAL_INVARIANT(read_only->load_acquire() == 8 && (*read_only).load_acquire() == 8);
    // Each line starts at the start of a cache line, and each borrow of the
    // cell starts at the start of its line.
    auto const line_address = address_of(to(head));
    CRUCIBLE_FATAL_INVARIANT(line_address.is_aligned<64>());
    CRUCIBLE_FATAL_INVARIANT(address_of(to(tally)).is_aligned<64>());
    CRUCIBLE_FATAL_INVARIANT(address_of(to(*head)) == line_address);
    CRUCIBLE_FATAL_INVARIANT(address_of(to(*head.operator->())) == line_address);
}

// One step of a property of a cell of a word: the operand and the operation.
struct WordStep {
    std::uint64_t operand = 0;
    std::uint64_t operation = 0;
};

// The property: a random sequence of operations on one cell agrees with
// a plain model that applies the same operations to an integer.  The
// operations 1 to 8 are an add, a compare-and-swap, an exchange, a subtract,
// an or, an and, a max and a min, and the operation 0 is a store.
void test_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "a cell of a word agrees with a plain model", RunCount{kCellRuns}, [](Draw& draw) noexcept {
        ::foundation::core::FixedList<WordStep, kMaxCellSteps> const steps =
            draw.list<kMaxCellSteps>([](Draw& inner) noexcept {
                std::uint64_t const operand = inner.word();
                std::uint64_t const operation = inner.integer<std::uint64_t>(0, 8);
                return WordStep{.operand = operand, .operation = operation};
            });
        Atomic<std::uint64_t> cell{};
        std::uint64_t model = 0;
        for (WordStep const& step : steps) {
            std::uint64_t const operand = step.operand;
            switch (step.operation) {
                case 1:
                    if (cell.fetch_add_acq_rel(operand) != model) return false;
                    model += operand;
                    break;
                case 2: {
                    std::uint64_t const expected = (operand & 1u) != 0 ? model : operand;
                    auto const outcome = cell.cas_acq_rel(expected, operand ^ 0x5555u);
                    if (observed_by(outcome, expected) != model || outcome.is_ok() != (expected == model)) return false;
                    if (outcome.is_ok()) model = operand ^ 0x5555u;
                    break;
                }
                case 3:
                    if (cell.exchange_acq_rel(operand) != model) return false;
                    model = operand;
                    break;
                case 4:
                    if (cell.fetch_sub_acq_rel(operand) != model) return false;
                    model -= operand;
                    break;
                case 5:
                    if (cell.fetch_or_acq_rel(operand) != model) return false;
                    model |= operand;
                    break;
                case 6:
                    if (cell.fetch_and_acq_rel(operand) != model) return false;
                    model &= operand;
                    break;
                case 7:
                    if (cell.fetch_max_acq_rel(operand) != model) return false;
                    model = operand > model ? operand : model;
                    break;
                case 8:
                    if (cell.fetch_min_acq_rel(operand) != model) return false;
                    model = operand < model ? operand : model;
                    break;
                default:
                    cell.store_release(operand);
                    model = operand;
                    break;
            }
            if (cell.load_acquire() != model) return false;
        }
        return true;
    });
}

// One step of the property of the signed bounds: the operand and the
// operation (a store for 0, a max for 1, and else a min).
struct SignedStep {
    std::int64_t operand = 0;
    std::uint64_t operation = 0;
};

// The same property for the signed bounds, where the order of the
// operands differs from the order of their bits.  An operand of each
// magnitude has each sign.
void test_signed_bounds_agree_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the signed bounds agree with a plain model", RunCount{kCellRuns}, [](Draw& draw) noexcept {
        ::foundation::core::FixedList<SignedStep, kMaxCellSteps> const steps =
            draw.list<kMaxCellSteps>([](Draw& inner) noexcept {
                std::int64_t const operand = inner.magnitude<std::int64_t>();
                std::uint64_t const operation = inner.integer<std::uint64_t>(0, 2);
                return SignedStep{.operand = operand, .operation = operation};
            });
        Atomic<std::int64_t> cell{};
        std::int64_t model = 0;
        for (SignedStep const& step : steps) {
            std::int64_t const operand = step.operand;
            switch (step.operation) {
                case 0:
                    cell.store_release(operand);
                    model = operand;
                    break;
                case 1:
                    if (cell.fetch_max_acq_rel(operand) != model) return false;
                    model = operand > model ? operand : model;
                    break;
                default:
                    if (cell.fetch_min_acq_rel(operand) != model) return false;
                    model = operand < model ? operand : model;
                    break;
            }
            if (cell.load_acquire() != model) return false;
        }
        return true;
    });
}

void test_fetch_add_under_contention() {
    Atomic<std::uint64_t> counter{};
    run_on_four_threads([&counter] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            static_cast<void>(counter.fetch_add_acq_rel(1));
        }
    });
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 4 * steps_per_worker);
}

// Two Views of the cells of one frame, from two calls of share_atomic_cells,
// add to each cell on four threads.  Each addition is one atomic operation, so
// each cell holds the sum of each addition.  The ViewMut of the frame then
// adds to one cell, and each View reads that addition.
void test_shared_cells_of_one_frame() {
    static_assert(::foundation::core::AtomicCell<Atomic<std::uint64_t, Counter>>);
    static_assert(!::foundation::core::AtomicCell<Atomic<std::uint64_t> const>);
    static_assert(!::foundation::core::AtomicCell<CacheLine<Atomic<std::uint64_t>>>);
    constexpr std::uint64_t sum_of_threads = 4 * steps_per_worker * 3;
    ::fixy::HeapArray<Atomic<std::uint64_t>> cells = ::fixy::mint_heap_array_with<Atomic<std::uint64_t>>(
        eff::testing::test().alloc, ::fixy::HeapCount<Atomic<std::uint64_t>>::constant<4>(),
        [](std::size_t) noexcept { return Atomic<std::uint64_t>{0}; });
    cells = ::fixy::with_mut(std::move(cells), [](auto run) noexcept {
        ::fixy::View<Atomic<std::uint64_t>> const first = ::foundation::core::share_atomic_cells(run);
        ::fixy::View<Atomic<std::uint64_t>> const second = ::foundation::core::share_atomic_cells(run);
        run_on_four_threads([first, second] {
            for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
                for (Atomic<std::uint64_t>& cell : first) {
                    static_cast<void>(cell.fetch_add_acq_rel(1));
                }
                for (Atomic<std::uint64_t>& cell : second) {
                    static_cast<void>(cell.fetch_add_acq_rel(2));
                }
            }
        });
        for (Atomic<std::uint64_t> const& cell : run) {
            CRUCIBLE_FATAL_INVARIANT(cell.load_acquire() == sum_of_threads);
        }
        auto element = run.get_mut(0).expect("the run holds four cells");
        static_cast<void>(element->fetch_add_acq_rel(5));
        Atomic<std::uint64_t> const& first_cell = *first.get(0).expect("the run holds four cells");
        Atomic<std::uint64_t> const& second_cell = *second.get(0).expect("the run holds four cells");
        CRUCIBLE_FATAL_INVARIANT(first_cell.load_acquire() == sum_of_threads + 5);
        CRUCIBLE_FATAL_INVARIANT(second_cell.load_acquire() == sum_of_threads + 5);
    });
    std::uint64_t total = 0;
    for (Atomic<std::uint64_t> const& cell : cells) {
        total += cell.load_acquire();
    }
    CRUCIBLE_FATAL_INVARIANT(total == 4 * sum_of_threads + 5);

    // The run of a FixedArray gives a shared View of its fixed extent.
    auto fixed = ::fixy::mint_keyed(::fixy::fixed_array_owner<Atomic<std::uint64_t>, 4>);
    std::uint64_t const fixed_total = fixed.with_mut([](auto run) noexcept {
        ::fixy::View<Atomic<std::uint64_t>, 4> const shared = ::foundation::core::share_atomic_cells(run);
        for (Atomic<std::uint64_t>& cell : shared) {
            static_cast<void>(cell.fetch_add_acq_rel(3));
        }
        std::uint64_t sum = 0;
        for (Atomic<std::uint64_t> const& cell : run) {
            sum += cell.load_acquire();
        }
        return sum;
    });
    CRUCIBLE_FATAL_INVARIANT(fixed_total == 12);
}

void test_cas_under_contention() {
    Atomic<std::uint64_t> counter{};
    run_on_four_threads([&counter] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            std::uint64_t seen = counter.load_acquire();
            for (;;) {
                auto const outcome = counter.cas_acq_rel(seen, seen + 1);
                if (outcome.is_ok()) break;
                seen = observed_by(outcome, seen);
            }
        }
    });
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 4 * steps_per_worker);
}

// Each thread takes a number from 0 to 3, and works on its own share.
void test_read_modify_write_under_contention() {
    Atomic<std::uint64_t> next_worker{};
    Atomic<std::uint64_t> remaining{4 * steps_per_worker};
    Atomic<std::uint64_t> bits{};
    Atomic<std::int64_t> highest{std::int64_t{-1}};
    Atomic<std::int64_t> lowest{std::int64_t{1}};
    Atomic<std::uint64_t> token{};
    CacheLine<Tally> token_sum{};
    run_on_four_threads([&] {
        std::uint64_t const worker = next_worker.fetch_add_acq_rel(1);
        std::int64_t const signed_worker = static_cast<std::int64_t>(worker);
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            static_cast<void>(remaining.fetch_sub_acq_rel(1));
            static_cast<void>(bits.fetch_or_acq_rel(std::uint64_t{1} << (worker * 16 + step % 16)));
            std::int64_t const signed_step = static_cast<std::int64_t>(step);
            static_cast<void>(highest.fetch_max_acq_rel(signed_step * 4 + signed_worker));
            static_cast<void>(lowest.fetch_min_acq_rel(-(signed_step * 4 + signed_worker)));
            // Each token goes into the cell one time and comes out one time,
            // so the sum of the tokens that came out, with the last one in
            // the cell, is the sum of all the tokens.
            token_sum->add(token.exchange_acq_rel(worker * steps_per_worker + step + 1));
        }
    });
    CRUCIBLE_FATAL_INVARIANT(remaining.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == ~std::uint64_t{0});
    std::int64_t const last_signed_step = static_cast<std::int64_t>(steps_per_worker - 1);
    CRUCIBLE_FATAL_INVARIANT(highest.load_acquire() == last_signed_step * 4 + 3);
    CRUCIBLE_FATAL_INVARIANT(lowest.load_acquire() == -(last_signed_step * 4 + 3));
    std::uint64_t const token_count = 4 * steps_per_worker;
    CRUCIBLE_FATAL_INVARIANT(token_sum->read() + token.load_acquire() == token_count * (token_count + 1) / 2);
}

void test_tally_under_contention() {
    CacheLine<Tally> tally{};
    run_on_four_threads([&tally] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            tally->add(1);
        }
    });
    CRUCIBLE_FATAL_INVARIANT(tally->read() == 4 * steps_per_worker);
}

// Each change of a count is one atomic operation, so no change is lost with
// the relaxed order.  The join of the threads orders each change before the
// reads of the test.
void test_count_under_contention() {
    CacheLine<Atomic<std::uint64_t, Counter>> added{};
    CacheLine<Atomic<std::uint64_t, Counter>> remaining{std::uint64_t{4 * steps_per_worker}};
    CacheLine<Atomic<std::int64_t, Counter>> highest{std::int64_t{-1}};
    CacheLine<Atomic<std::int64_t, Counter>> lowest{std::int64_t{1}};
    Atomic<std::uint64_t> next_worker{};
    run_on_four_threads([&] {
        std::int64_t const signed_worker = static_cast<std::int64_t>(next_worker.fetch_add_acq_rel(1));
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            static_cast<void>(added->fetch_add_relaxed(1));
            static_cast<void>(remaining->fetch_sub_relaxed(1));
            std::int64_t const signed_step = static_cast<std::int64_t>(step);
            static_cast<void>(highest->fetch_max_relaxed(signed_step * 4 + signed_worker));
            static_cast<void>(lowest->fetch_min_relaxed(-(signed_step * 4 + signed_worker)));
        }
    });
    CRUCIBLE_FATAL_INVARIANT(added->load_acquire() == 4 * steps_per_worker);
    CRUCIBLE_FATAL_INVARIANT(remaining->load_acquire() == 0);
    std::int64_t const last_signed_step = static_cast<std::int64_t>(steps_per_worker - 1);
    CRUCIBLE_FATAL_INVARIANT(highest->load_acquire() == last_signed_step * 4 + 3);
    CRUCIBLE_FATAL_INVARIANT(lowest->load_acquire() == -(last_signed_step * 4 + 3));
}

// Each worker flips its own bits of one shared word two times in each step,
// so each flip finds the bit that the last flip of the same worker left.
void test_fetch_xor_under_contention() {
    Atomic<std::uint64_t> bits{};
    Atomic<std::uint64_t> next_worker{};
    CacheLine<Tally> wrong_bits{};
    run_on_four_threads([&] {
        std::uint64_t const worker = next_worker.fetch_add_acq_rel(1);
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            std::uint64_t const own_bit = std::uint64_t{1} << (worker * 16 + step % 16);
            if ((bits.fetch_xor_acq_rel(own_bit) & own_bit) != 0) wrong_bits->add(1);
            if ((bits.fetch_xor_acq_rel(own_bit) & own_bit) == 0) wrong_bits->add(1);
        }
    });
    CRUCIBLE_FATAL_INVARIANT(wrong_bits->read() == 0);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0);
}

// A weak compare-and-swap in a loop gives each worker its own steps, as the
// strong form does.
void test_weak_cas_under_contention() {
    Atomic<std::uint64_t> counter{};
    run_on_four_threads([&counter] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            std::uint64_t seen = counter.load_acquire();
            for (;;) {
                auto const outcome = counter.cas_weak_acq_rel(seen, seen + 1);
                if (outcome.is_ok()) break;
                seen = observed_by(outcome, seen);
            }
        }
    });
    CRUCIBLE_FATAL_INVARIANT(counter.load_acquire() == 4 * steps_per_worker);
}

// A release store publishes the plain writes before it, and an acquire
// load that reads the stored value sees them.  ThreadSanitizer reports a
// race on the plain payload if either order is missing.  One thread
// publishes; the other three read, and each payload must be complete.
void test_release_publishes_to_acquire() {
    CacheLine<Atomic<std::uint64_t>> published{std::uint64_t{0}};
    std::uint64_t payload_first = 0;
    std::uint64_t payload_second = 0;
    CacheLine<Atomic<std::uint64_t>> role{std::uint64_t{0}};
    CacheLine<Tally> complete_reads{};
    probe_on_four_threads([&] {
        bool const is_writer = role->fetch_add_acq_rel(1) == 0;
        if (is_writer) {
            payload_first = 0x1111;
            payload_second = 0x2222;
            published->store_release(1);
            return;
        }
        while (published->load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        if (payload_first == 0x1111 && payload_second == 0x2222) complete_reads->add(1);
    });
    CRUCIBLE_FATAL_INVARIANT(complete_reads->read() == 3);
}

// The fence gives the store-load order.  In each round, two threads each
// store the number of the round into their own cell, run the fence, and load
// the cell of the other thread.  At least one of the two loads reads the store
// of the round, so no round gives two old values.  With no fence, an x86-64
// core can run each load before the store of its own thread, and some rounds
// then give two old values.  The two threads meet at a barrier before and
// after each round, so their stores come at almost the same time.  On the
// dev host, 3 to 4 rounds of each 100 give two old values with no fence, so
// 4000 rounds find a missing fence.  A thread at the barrier waits by
// WaitPolicy on the event count that the last thread to arrive notifies.
// The fence of a notify or of a wait comes before the store of a round or
// after its load, so it hides no missing fence.
void test_fence_orders_a_store_before_a_load() {
    constexpr std::uint64_t kRounds = 4000;
    CacheLine<Atomic<std::uint64_t>> first_cell{std::uint64_t{0}};
    CacheLine<Atomic<std::uint64_t>> second_cell{std::uint64_t{0}};
    CacheLine<Atomic<std::uint64_t>> second_read{std::uint64_t{0}};
    CacheLine<Atomic<std::uint64_t>> arrivals{std::uint64_t{0}};
    CacheLine<Tally> old_rounds{};
    ::fixy::concurrent::EventCount met{};
    auto meet = [&arrivals, &met](auto const& thread_ctx, std::uint64_t barrier) noexcept {
        static_cast<void>(arrivals->fetch_add_acq_rel(1));
        met.notify_all(thread_ctx);
        ::fixy::concurrent::wait_for<WaitPolicy>(
            thread_ctx, met, [&arrivals, barrier]() noexcept { return arrivals->load_acquire() >= 2 * (barrier + 1); });
    };
    auto run_rounds = [&first_cell, &second_cell, &second_read, &old_rounds, meet](auto const& thread_ctx,
                                                                                   bool is_first) noexcept {
        Atomic<std::uint64_t>& own_cell = is_first ? *first_cell : *second_cell;
        Atomic<std::uint64_t> const& other_cell = is_first ? *second_cell : *first_cell;
        for (std::uint64_t round = 0; round < kRounds; ++round) {
            meet(thread_ctx, 2 * round);
            own_cell.store_release(round + 1);
            ::foundation::core::fence_seq_cst();
            std::uint64_t const seen = other_cell.load_acquire();
            if (!is_first) second_read->store_release(seen);
            meet(thread_ctx, 2 * round + 1);
            if (is_first && seen <= round && second_read->load_acquire() <= round) old_rounds->add(1);
        }
    };
    ::fixy::thread::run_joined(
        ::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
        [run_rounds](auto const& thread_ctx) noexcept { run_rounds(thread_ctx, true); },
        [run_rounds](auto const& thread_ctx) noexcept { run_rounds(thread_ctx, false); })
        .expect("the door starts the two threads of the race with the default options");
    CRUCIBLE_FATAL_INVARIANT(old_rounds->read() == 0);
}

// Each worker sets and clears its own bits of one shared word.  Only the
// worker touches its bits, so each fetch_or finds its bit clear and each
// fetch_and finds it set, whatever the other workers do to the word.
void test_fetch_and_under_contention() {
    Atomic<std::uint64_t> bits{};
    Atomic<std::uint64_t> next_worker{};
    CacheLine<Tally> wrong_bits{};
    run_on_four_threads([&] {
        std::uint64_t const worker = next_worker.fetch_add_acq_rel(1);
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            std::uint64_t const own_bit = std::uint64_t{1} << (worker * 16 + step % 16);
            if ((bits.fetch_or_acq_rel(own_bit) & own_bit) != 0) wrong_bits->add(1);
            if ((bits.fetch_and_acq_rel(~own_bit) & own_bit) == 0) wrong_bits->add(1);
        }
    });
    CRUCIBLE_FATAL_INVARIANT(wrong_bits->read() == 0);
    CRUCIBLE_FATAL_INVARIANT(bits.load_acquire() == 0);
}

// Four threads take turns to own a cell of a niche Option.  A thread claims
// the empty cell with a compare-and-swap, adds one to a plain count while it
// holds the claim, and gives the cell back.  A refusal reads the slot of a
// different thread.  ThreadSanitizer reports a race on the plain count if an
// order is missing.
void test_niche_option_claim_under_contention() {
    constexpr std::uint64_t claims_per_worker = 2000;
    CacheLine<Atomic<SlotOption>> owner{};
    CacheLine<Atomic<std::uint64_t>> next_worker{std::uint64_t{0}};
    CacheLine<Tally> wrong_reads{};
    std::uint64_t claims = 0;
    probe_on_four_threads([&] {
        auto const worker = static_cast<std::uint32_t>(next_worker->fetch_add_acq_rel(1));
        for (std::uint64_t claim = 0; claim < claims_per_worker; ++claim) {
            for (;;) {
                auto const outcome = owner->cas_acq_rel(SlotOption{}, SlotOption::some(SlotNumber{worker}));
                if (outcome.is_ok()) break;
                SlotOption const seen = observed_by(outcome, SlotOption{});
                if (seen.is_none() || holds_slot(seen, worker)) wrong_reads->add(1);
                CRUCIBLE_SPIN_PAUSE;
            }
            ++claims;
            if (owner->cas_acq_rel(SlotOption::some(SlotNumber{worker}), SlotOption{}).is_err()) wrong_reads->add(1);
        }
    });
    CRUCIBLE_FATAL_INVARIANT(wrong_reads->read() == 0 && claims == 4 * claims_per_worker);
    CRUCIBLE_FATAL_INVARIANT(owner->load_acquire().is_none());
}

// One thread stores a full Option of a seat after it writes a plain payload,
// and the other three wait for it with acquire loads.  ThreadSanitizer reports
// a race on the payload if an order is missing.
void test_word_option_publishes_to_acquire() {
    CacheLine<Atomic<SeatOption>> published{};
    std::uint64_t payload = 0;
    CacheLine<Atomic<std::uint64_t>> next_worker{std::uint64_t{0}};
    CacheLine<Tally> complete_reads{};
    probe_on_four_threads([&] {
        if (next_worker->fetch_add_acq_rel(1) == 0) {
            payload = 0x4444;
            published->store_release(option_of(11));
            return;
        }
        while (published->load_acquire().is_none()) {
            CRUCIBLE_SPIN_PAUSE;
        }
        if (payload == 0x4444 && number_or_zero(published->load_acquire()) == 11) complete_reads->add(1);
    });
    CRUCIBLE_FATAL_INVARIANT(complete_reads->read() == 3);
}

// The cell of one writer, on one thread: the writer reads its own value
// with load_owned, and each read agrees with load_acquire.
void test_sole_writer_single_thread() {
    auto writer = mint_sole_writer<HeadRole>();
    static_assert(!AddressTakesBrand<decltype(writer)::brand_type>,
                  "the address of the mint with a target type of the held brand gives no second writer of it");
    using Writer = decltype(writer);
    static_assert(::foundation::transfer::Sendable<Writer> && ::foundation::transfer::SendableBeside<Writer>,
                  "a writer moves to another thread, and its holder there is the one writer");
    static_assert(!::foundation::transfer::Shareable<Writer> && !::foundation::transfer::Synchronized<Writer>
                      && !::foundation::transfer::Sendable<Writer const&>,
                  "two threads do not share one writer, so a reference to it moves to no other thread");
    Atomic<std::uint64_t, decltype(writer)> head{writer, std::uint64_t{3}};
    CRUCIBLE_FATAL_INVARIANT(head.load_owned(writer) == 3 && head.load_acquire() == 3);
    head.store_release(writer, head.load_owned(writer) + 4);
    CRUCIBLE_FATAL_INVARIANT(head.load_owned(writer) == 7 && head.load_acquire() == 7);

    // One writer can own more than one cell, also a cell of a class value.
    Atomic<Pair, decltype(writer)> pair_cell{writer};
    CRUCIBLE_FATAL_INVARIANT(same_pair(pair_cell.load_owned(writer), Pair{0, 0}));
    pair_cell.store_release(writer, Pair{5, 6});
    CRUCIBLE_FATAL_INVARIANT(same_pair(pair_cell.load_owned(writer), Pair{5, 6}));
    CRUCIBLE_FATAL_INVARIANT(same_pair(pair_cell.load_acquire(), Pair{5, 6}));

    auto tail_writer = mint_sole_writer<TailRole>();
    Atomic<Phase, decltype(tail_writer)> phase{tail_writer, Phase::idle};
    phase.store_release(tail_writer, Phase::done);
    CRUCIBLE_FATAL_INVARIANT(phase.load_owned(tail_writer) == Phase::done);

    ::foundation::linear::drop(std::move(tail_writer));
    ::foundation::linear::drop(std::move(writer));
}

// Two runs of one mint site.  The mint call names no template parameter, so
// GCC resolves it one time for the template, and each instantiation of
// run_of_mint_site mints a writer of one type, as two turns of a loop do.  A
// plain loop cannot keep the cell of its first turn for its second turn:
// only a return type, a static object or a container could carry the brand
// out of the turn, and the rule brand-escape refuses each of them.  A
// template argument carries the cell of the first run into a later run.
// The writer of a later run has the type of the writer of the cell and a
// different run-time id, so its read and its write end the process.  Each
// later run runs in a child through expect_dies of the Check family.
enum class LaterRun : std::uint8_t {
    first,
    writes,
    reads
};

template <LaterRun Run, class FirstCell>
void run_of_mint_site(FirstCell& first_cell) noexcept {
    auto writer = mint_sole_writer<HeadRole>();
    if constexpr (Run == LaterRun::first) {
        Atomic<std::uint64_t, decltype(writer)> cell{writer, std::uint64_t{1}};
        ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
        ::fixy::check::expect_dies(
            test, [&cell] noexcept { run_of_mint_site<LaterRun::writes>(cell); },
            ::fixy::TextView{"foundation: fatal: Atomic<T, SoleWriter<Role, Brand>>: a writer of a different run of "
                             "the mint site used the cell"});
        ::fixy::check::expect_dies(
            test, [&cell] noexcept { run_of_mint_site<LaterRun::reads>(cell); },
            ::fixy::TextView{"foundation: fatal: Atomic<T, SoleWriter<Role, Brand>>: a writer of a different run of "
                             "the mint site used the cell"});
        CRUCIBLE_FATAL_INVARIANT(cell.load_owned(writer) == 1 && cell.load_acquire() == 1);
        static_cast<void>(first_cell);
    } else {
        static_assert(std::is_same_v<FirstCell, Atomic<std::uint64_t, decltype(writer)>>,
                      "two runs of one mint site give one writer type");
        if constexpr (Run == LaterRun::writes) {
            first_cell.store_release(writer, std::uint64_t{2});
        } else {
            static_cast<void>(first_cell.load_owned(writer));
        }
    }
    ::foundation::linear::drop(std::move(writer));
}

void test_sole_writer_of_a_different_run_aborts() {
    int no_first_cell = 0;
    run_of_mint_site<LaterRun::first>(no_first_cell);
}

// The property: a random sequence of the writes of the writer agrees with a
// plain model, and each read of the writer and each acquire read give the
// value of the model.  The operation 0 is a store, and the operation 1 an add
// through a read of the writer.  A run draws its steps before it mints the
// writer, and it ends the writer on each path.
void test_sole_writer_agrees_with_plain_model(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "a sole writer cell agrees with a plain model", RunCount{kCellRuns}, [](Draw& draw) noexcept {
        ::foundation::core::FixedList<WordStep, kMaxCellSteps> const steps =
            draw.list<kMaxCellSteps>([](Draw& inner) noexcept {
                std::uint64_t const operand = inner.word();
                std::uint64_t const operation = inner.integer<std::uint64_t>(0, 1);
                return WordStep{.operand = operand, .operation = operation};
            });
        auto writer = mint_sole_writer<HeadRole>();
        Atomic<std::uint64_t, decltype(writer)> cell{writer};
        std::uint64_t model = 0;
        bool is_agreed = true;
        for (WordStep const& step : steps) {
            if (step.operation == 0) {
                cell.store_release(writer, step.operand);
                model = step.operand;
            } else {
                cell.store_release(writer, cell.load_owned(writer) + step.operand);
                model += step.operand;
            }
            is_agreed = is_agreed && cell.load_owned(writer) == model && cell.load_acquire() == model;
        }
        ::foundation::linear::drop(std::move(writer));
        return is_agreed;
    });
}

// One thread writes the cell, and the other three read it.  Each read of
// the writer gives the value that the writer stored last, and each reader
// sees values that never decrease.  The thread of the writer owns the
// writer, because two threads do not share one writer, and the body ends it
// after its last store.  The three readers run beside it.
void test_sole_writer_under_contention() {
    auto writer = mint_sole_writer<HeadRole>();
    CacheLine<Atomic<std::uint64_t, decltype(writer)>> head{writer, std::uint64_t{0}};
    CacheLine<Tally> wrong_owned_reads{};
    CacheLine<Tally> backward_reads{};
    auto write = [&head, &wrong_owned_reads, owned = std::move(writer)]() mutable noexcept {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            std::uint64_t const own = head->load_owned(owned);
            if (own != step) wrong_owned_reads->add(1);
            head->store_release(owned, own + 1);
        }
        ::foundation::linear::drop(std::move(owned));
    };
    auto read = [&head, &backward_reads]() noexcept {
        std::uint64_t last = 0;
        while (last < steps_per_worker) {
            std::uint64_t const seen = head->load_acquire();
            if (seen < last) backward_reads->add(1);
            last = seen;
            CRUCIBLE_SPIN_PAUSE;
        }
    };
    WorkerCtx const ctx{eff::testing::bg()};
    // Each reader is a copy of one body, so each thread runs its own object.
    auto read_on_three_threads = [&ctx, &read]() noexcept {
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, auto{read}, auto{read}, auto{read})
            .expect("the door starts the three readers with the default options");
    };
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(write), read_on_three_threads)
        .expect("the door starts the writer with the default options");
    CRUCIBLE_FATAL_INVARIANT(wrong_owned_reads->read() == 0 && backward_reads->read() == 0);
    CRUCIBLE_FATAL_INVARIANT(head->load_acquire() == steps_per_worker);
}

// The store of the writer publishes the plain writes before it, as the
// release store of a shared cell does.  ThreadSanitizer reports a race on
// the payload if an order is missing.
void test_sole_writer_release_publishes_to_acquire() {
    auto writer = mint_sole_writer<HeadRole>();
    decltype(writer) const& shared_writer = writer;
    auto const lent_writer = to(shared_writer);
    CacheLine<Atomic<std::uint64_t, decltype(writer)>> published{writer, std::uint64_t{0}};
    std::uint64_t payload = 0;
    CacheLine<Atomic<std::uint64_t>> next_worker{std::uint64_t{0}};
    CacheLine<Tally> complete_reads{};
    probe_on_four_threads([&, lent_writer] {
        if (next_worker->fetch_add_acq_rel(1) == 0) {
            payload = 0x3333;
            published->store_release(*lent_writer, 1);
            return;
        }
        while (published->load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        if (payload == 0x3333) complete_reads->add(1);
    });
    CRUCIBLE_FATAL_INVARIANT(complete_reads->read() == 3);
    ::foundation::linear::drop(std::move(writer));
}

// The writer changes thread through the start of a thread, and its stores
// reach the caller through the join.  The caller writes the cell, and then a
// body that owns the writer reads the value of the caller with load_owned and
// writes the steps.  The caller reads the last step after the join.  The body
// ends the writer after its last store.
void test_sole_writer_moves_through_a_join() {
    auto writer = mint_sole_writer<HeadRole>();
    CacheLine<Atomic<std::uint64_t, decltype(writer)>> head{writer, std::uint64_t{0}};
    head->store_release(writer, 5);
    CacheLine<Tally> wrong_owned_reads{};
    WorkerCtx const ctx{eff::testing::bg()};
    auto write_steps = [&head, &wrong_owned_reads, owned = std::move(writer)]() mutable noexcept {
        if (head->load_owned(owned) != 5) wrong_owned_reads->add(1);
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            head->store_release(owned, head->load_owned(owned) + 1);
        }
        ::foundation::linear::drop(std::move(owned));
    };
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(write_steps), []() noexcept {
    }).expect("the door starts the writer with the default options");
    CRUCIBLE_FATAL_INVARIANT(wrong_owned_reads->read() == 0 && head->load_acquire() == 5 + steps_per_worker);
}

// The writer of the caller writes on another thread and comes back through the
// join.  One body of run_joined borrows the writer while the caller waits, so
// the body is its one user.  The caller then reads the last store of the body
// with load_owned, and writes again.  A linear writer cannot be the value of a
// body, so the body borrows it.
void test_sole_writer_comes_back_through_a_join() {
    auto writer = mint_sole_writer<HeadRole>();
    CacheLine<Atomic<std::uint64_t, decltype(writer)>> head{writer, std::uint64_t{0}};
    WorkerCtx const ctx{eff::testing::bg()};
    auto write_steps = [&head, &writer]() noexcept {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            head->store_release(writer, head->load_owned(writer) + 1);
        }
    };
    ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(write_steps))
        .expect("the door starts the writer with the default options");
    CRUCIBLE_FATAL_INVARIANT(head->load_owned(writer) == steps_per_worker);
    head->store_release(writer, 9);
    CRUCIBLE_FATAL_INVARIANT(head->load_owned(writer) == 9 && head->load_acquire() == 9);
    ::foundation::linear::drop(std::move(writer));
}

// The compare-and-swap of the sequentially consistent order stores when the
// cell holds the expected value, and its failure holds no value.
void test_cas_seq_cst_single_thread() {
    static_assert(std::is_same_v<decltype(std::declval<Atomic<std::uint64_t>&>().cas_seq_cst(0, 1)),
                                 ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasLost>>,
                  "the failure of a swap of relaxed failure order gives no value");
    Atomic<std::int64_t> top{5};
    CRUCIBLE_FATAL_INVARIANT(top.cas_seq_cst(5, 6).is_ok());
    CRUCIBLE_FATAL_INVARIANT(top.load_acquire() == 6);
    CRUCIBLE_FATAL_INVARIANT(top.cas_seq_cst(5, 7).is_err());
    CRUCIBLE_FATAL_INVARIANT(top.load_acquire() == 6);

    Atomic<Phase> phase{Phase::idle};
    CRUCIBLE_FATAL_INVARIANT(phase.cas_seq_cst(Phase::idle, Phase::busy).is_ok());
    CRUCIBLE_FATAL_INVARIANT(phase.cas_seq_cst(Phase::idle, Phase::done).is_err());
    CRUCIBLE_FATAL_INVARIANT(phase.load_acquire() == Phase::busy);
}

// Four workers take each step of one counter with the swap of the
// sequentially consistent order, and no step is lost or taken twice.
void test_cas_seq_cst_under_contention() {
    CacheLine<Atomic<std::uint64_t>> counter{std::uint64_t{0}};
    run_on_four_threads([&counter] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            for (;;) {
                std::uint64_t const seen = counter->load_acquire();
                if (counter->cas_seq_cst(seen, seen + 1).is_ok()) break;
            }
        }
    });
    CRUCIBLE_FATAL_INVARIANT(counter->load_acquire() == 4 * steps_per_worker);
}

// The seed of a count: its value, a swap that stores, a failure that reads the
// count into the seed, and a reload.
void test_count_seed_single_thread() {
    Atomic<std::uint64_t, Counter> count{std::uint64_t{7}};
    auto seed = count.load_seed();
    CRUCIBLE_FATAL_INVARIANT(seed.value() == 7);
    while (!seed.cas_weak_relaxed(seed.value() + 1)) {}
    CRUCIBLE_FATAL_INVARIANT(count.load_acquire() == 8);
    // The seed holds 7 and the count holds 8, so the swap fails, and the
    // failure reads 8 into the seed.
    CRUCIBLE_FATAL_INVARIANT(!seed.cas_weak_relaxed(20));
    CRUCIBLE_FATAL_INVARIANT(seed.value() == 8 && count.load_acquire() == 8);
    static_cast<void>(count.fetch_add_relaxed(4));
    seed.reload();
    CRUCIBLE_FATAL_INVARIANT(seed.value() == 12);

    Atomic<std::uint8_t, Counter> small{std::uint8_t{255}};
    auto small_seed = small.load_seed();
    while (!small_seed.cas_weak_relaxed(::foundation::core::wrapping_narrow<std::uint8_t>(small_seed.value() + 1))) {}
    CRUCIBLE_FATAL_INVARIANT(small.load_acquire() == 0);
}

// Four workers claim tickets of one count with the loop of a seed, as the
// producers of a ring of many producers do.  Each ticket goes to one worker:
// the sum of the claimed tickets is the sum of each ticket below the count.
void test_count_seed_claims_each_ticket_once() {
    CacheLine<Atomic<std::uint64_t, Counter>> head{};
    CacheLine<Tally> ticket_sum{};
    run_on_four_threads([&head, &ticket_sum] {
        for (std::uint64_t step = 0; step < steps_per_worker; ++step) {
            auto seed = head->load_seed();
            while (!seed.cas_weak_relaxed(seed.value() + 1)) {}
            ticket_sum->add(seed.value());
        }
    });
    std::uint64_t const tickets = 4 * steps_per_worker;
    CRUCIBLE_FATAL_INVARIANT(head->load_acquire() == tickets);
    CRUCIBLE_FATAL_INVARIANT(ticket_sum->read() == tickets * (tickets - 1) / 2);
}

// The claim of a thread on one thread: a claim, a second claim that the
// holder refuses, and a release.
void test_claim_single_thread() {
    Atomic<ThreadIdentity, ThreadClaim> claim{};
    CRUCIBLE_FATAL_INVARIANT(!claim.is_held_by_caller() && claim.load_acquire() == ThreadIdentity::no_thread);
    CRUCIBLE_FATAL_INVARIANT(claim.try_claim_by_caller());
    CRUCIBLE_FATAL_INVARIANT(claim.is_held_by_caller());
    CRUCIBLE_FATAL_INVARIANT(claim.load_acquire() == ::foundation::core::calling_thread_identity());
    CRUCIBLE_FATAL_INVARIANT(!claim.try_claim_by_caller());
    claim.release_by_caller();
    CRUCIBLE_FATAL_INVARIANT(!claim.is_held_by_caller() && claim.load_acquire() == ThreadIdentity::no_thread);
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::calling_thread_identity() != ThreadIdentity::no_thread);
}

// A release by a thread that does not hold the claim ends the process.
void test_claim_release_of_a_free_claim_aborts() {
    Atomic<ThreadIdentity, ThreadClaim> claim{};
    ::fixy::check::expect_dies(
        ::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, [&claim] noexcept { claim.release_by_caller(); },
        ::fixy::TextView{"foundation: fatal: Atomic<ThreadIdentity, ThreadClaim>: a thread released a claim that "
                         "it does not hold"});
    CRUCIBLE_FATAL_INVARIANT(claim.load_acquire() == ThreadIdentity::no_thread);
}

// Four threads take turns to hold one claim.  A holder adds one to a plain
// count, so ThreadSanitizer reports a race on the count if the claim does not
// acquire the release of the last holder.  A thread that does not hold the
// claim never reads that it holds it.
void test_claim_under_contention() {
    constexpr std::uint64_t claims_per_worker = 2000;
    CacheLine<Atomic<ThreadIdentity, ThreadClaim>> claim{};
    CacheLine<Tally> wrong_reads{};
    std::uint64_t claims = 0;
    probe_on_four_threads([&] {
        for (std::uint64_t turn = 0; turn < claims_per_worker; ++turn) {
            while (!claim->try_claim_by_caller()) {
                if (claim->is_held_by_caller()) wrong_reads->add(1);
                CRUCIBLE_SPIN_PAUSE;
            }
            if (!claim->is_held_by_caller()) wrong_reads->add(1);
            ++claims;
            claim->release_by_caller();
        }
    });
    CRUCIBLE_FATAL_INVARIANT(wrong_reads->read() == 0 && claims == 4 * claims_per_worker);
    CRUCIBLE_FATAL_INVARIANT(claim->load_acquire() == ThreadIdentity::no_thread);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    test_single_thread_operations();
    test_read_modify_write_operations();
    test_weak_cas_and_xor();
    test_count_single_thread();
    test_class_value();
    test_niche_option_cell();
    test_word_cell();
    test_word_option_cell();
    test_filler_cell_single_thread();
    test_word_option_agrees_with_plain_model(test, plan);
    test_word_option_store_of_empty_word_aborts();
    test_ref_word_round_trip();
    test_cache_line();
    test_agrees_with_plain_model(test, plan);
    test_signed_bounds_agree_with_plain_model(test, plan);
    test_fetch_add_under_contention();
    test_shared_cells_of_one_frame();
    test_cas_under_contention();
    test_read_modify_write_under_contention();
    test_tally_under_contention();
    test_count_under_contention();
    test_fetch_xor_under_contention();
    test_weak_cas_under_contention();
    test_release_publishes_to_acquire();
    test_fence_orders_a_store_before_a_load();
    test_fetch_and_under_contention();
    test_niche_option_claim_under_contention();
    test_word_option_publishes_to_acquire();
    test_sole_writer_single_thread();
    test_sole_writer_of_a_different_run_aborts();
    test_sole_writer_agrees_with_plain_model(test, plan);
    test_sole_writer_under_contention();
    test_filler_cell_under_contention();
    test_sole_writer_release_publishes_to_acquire();
    test_sole_writer_moves_through_a_join();
    test_sole_writer_comes_back_through_a_join();
    test_cas_seq_cst_single_thread();
    test_cas_seq_cst_under_contention();
    test_count_seed_single_thread();
    test_count_seed_claims_each_ticket_once();
    test_claim_single_thread();
    test_claim_release_of_a_free_claim_aborts();
    test_claim_under_contention();
    return 0;
}
