// What fixy/concurrent/PermissionedChannel.h and
// fixy/concurrent/WorkingSet.h claim, checked on the wire.
//
// The wire splits one whole permission into two linear halves, so
// single-producer-single-consumer is a fact about the token types.  The pool
// form makes each side a counted pool, and test_pool_channel checks its
// counts.  test_merge_channel checks a channel of many producers and one
// consumer.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/Linear.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace c = fixy::concurrent;
namespace perm = foundation::permissions;

namespace {

// The tag of a snapshot of a channel.  The test context holds Nondet.
constexpr ::foundation::effects::cap::Nondet kSnapshot = ::foundation::effects::testing::test().nondet;

struct TraceTag {};
struct OtherTag {};
struct PoolTag {};

// One root site for each channel.  The brand of a root names its site,
// and a channel type names that brand, so each channel below is the
// channel of one site.
auto trace_root() noexcept {
    return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, TraceTag>>();
}
auto other_root() noexcept {
    return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::wire, OtherTag>>();
}
auto pool_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::pool, PoolTag>>(); }

using Spsc = c::channel_t<int, 8, decltype(trace_root())>;
using Pool = c::channel_t<int, 8, decltype(pool_root())>;
// The lend of a producer gives the Option of the base: the result of the
// body, or Unit for a body that gives void.
static_assert(
    std::is_same_v<decltype(c::with_producer(std::declval<Pool&>(), std::declval<::foundation::effects::cap::Nondet>(),
                                             [](auto) noexcept { return 0; })),
                   ::foundation::core::Option<int>>);
static_assert(
    std::is_same_v<decltype(c::with_producer(std::declval<Pool&>(), std::declval<::foundation::effects::cap::Nondet>(),
                                             [](auto) noexcept {})),
                   ::foundation::core::Option<::foundation::core::Unit>>);
using OtherSpsc = c::channel_t<int, 8, decltype(other_root())>;

// ── Ownership is in the types ────────────────────────────────────────

// The ends of the roles.  The handles of a frame read the same in
// run_spsc_handles.
static_assert(!std::is_copy_constructible_v<Spsc::ProducerEnd>);
static_assert(!std::is_copy_assignable_v<Spsc::ProducerEnd>);
static_assert(std::is_move_constructible_v<Spsc::ProducerEnd>);
// A handle binds to one channel for life.  Rebinding would orphan the
// original permission and let a second producer coexist with it.
static_assert(!std::is_move_assignable_v<Spsc::ProducerEnd>);
static_assert(!std::is_move_assignable_v<Spsc::ConsumerEnd>);
static_assert(!std::is_copy_constructible_v<Pool::ProducerEnd>);
static_assert(std::is_move_constructible_v<Pool::ProducerEnd>);
static_assert(!std::is_move_assignable_v<Pool::ConsumerEnd>);

// The channel's identity is its address: the ring's atomics depend on a
// stable one.
static_assert(!std::is_move_constructible_v<Spsc>);
static_assert(!std::is_move_constructible_v<Pool>);

// Each channel's tags are distinct types, so two channels cannot trade
// endpoints even when their value type and capacity agree.
static_assert(!std::is_same_v<Spsc::producer_tag, OtherSpsc::producer_tag>);
static_assert(!std::is_same_v<Spsc::producer_tag, Pool::producer_tag>);

// The split relation admits exactly the channel's own triple, in that
// order: the whole states the two ends, and each end states the whole.
static_assert(perm::SplitsInto<Spsc::whole_tag, Spsc::producer_tag, Spsc::consumer_tag>);
static_assert(perm::SplitsInto<Pool::whole_tag, Pool::producer_tag, Pool::consumer_tag>);

// Nothing else splits.  Mixing two channels' tags, or reversing the
// halves, is not a relation edge.
static_assert(!perm::SplitsInto<Spsc::whole_tag, Spsc::consumer_tag, Spsc::producer_tag>);
static_assert(!perm::SplitsInto<Spsc::whole_tag, OtherSpsc::producer_tag, Spsc::consumer_tag>);
static_assert(!perm::SplitsInto<Spsc::whole_tag, Pool::producer_tag, Pool::consumer_tag>);
static_assert(!perm::SplitsInto<OtherSpsc::whole_tag, Spsc::producer_tag, Spsc::consumer_tag>);
static_assert(!perm::SplitsInto<Spsc::whole_tag, Spsc::producer_tag>);

// ── The declared footprint ───────────────────────────────────────────

static_assert(c::hot_path_cache_line_bytes == 64);
static_assert(c::conservative_l1d_per_core < c::conservative_l2_per_core);
static_assert(c::conservative_l2_per_core < c::conservative_l3_total);

static_assert(c::cell_line_footprint(0) == 0);
static_assert(c::cell_line_footprint(1) == 64);
static_assert(c::cell_line_footprint(64) == 64);
static_assert(c::cell_line_footprint(65) == 128);

// Two control lines for the SPSC ring, its head and the line of the end that
// holds the position of the producer, plus the cell.  A merge channel pushes into
// the ring of the lane of its producer, so it reads the same two lines and the cell.
struct MergeBrand {};
using Merge = c::MergeOf<int, c::LaneCells{8}, c::LaneCount{4}>::channel<MergeBrand>;
static_assert(Spsc::ProducerEnd::per_call_working_set == 2 * 64 + 64);
static_assert(Merge::ProducerEnd::per_call_working_set == 2 * 64 + 64);

// Unknown is the maximum, so a type that declares nothing reads as too
// big to parallelize blindly rather than as free.
struct DeclaresNothing {};
static_assert(c::HasStaticPerCallWorkingSet<Spsc::ProducerEnd>);
static_assert(!c::HasStaticPerCallWorkingSet<DeclaresNothing>);
static_assert(c::per_call_working_set_of_v<DeclaresNothing> == c::unknown_per_call_working_set);
static_assert(c::per_call_working_set_of_v<Spsc::ProducerEnd> == Spsc::ProducerEnd::per_call_working_set);

// The saturating add is what keeps a composed footprint from wrapping
// into a small number and reading as cache-resident.
static_assert(c::saturating_ws_add(64, 64) == 128);
static_assert(c::saturating_ws_add(c::unknown_per_call_working_set, 64) == c::unknown_per_call_working_set);
static_assert(c::saturating_ws_add(c::unknown_per_call_working_set - 1, 2) == c::unknown_per_call_working_set);

// ── Runtime: the SPSC split ──────────────────────────────────────────

// The channel reads its head and then its tail.  A reader on a third
// thread can see the producer push and the consumer pop past that head
// between the two loads, so the tail that it loads can be newer than its
// head.  The size clamps, so the reader never sees more than the capacity.
template <class Channel, class Producer, class Consumer>
[[nodiscard]] int size_on_a_third_thread(Channel const& channel, Producer&& producer, Consumer&& consumer) {
    constexpr int kReads = 1 << 20;
    fixy::Atomic<int> is_done{0};
    std::size_t largest = 0;

    {
        std::jthread pushes([handle = std::forward<Producer>(producer), &is_done]() mutable {
            while (is_done.load_acquire() == 0)
                static_cast<void>(handle.try_push(1));
        });
        std::jthread pops([handle = std::forward<Consumer>(consumer), &is_done]() mutable {
            while (is_done.load_acquire() == 0)
                static_cast<void>(handle.try_pop());
        });
        for (int read = 0; read < kReads; ++read) {
            const std::size_t size = channel.size_approx(kSnapshot);
            largest = size > largest ? size : largest;
        }
        is_done.store_release(1);
    }

    if (largest > Channel::capacity()) {
        fixy::report(fixy::Sink::Err, "a third thread read the size {} of a channel of {} cells\n", largest,
                     Channel::capacity());
        return 1;
    }
    return 0;
}

// The pushes and pops of the two handles of the SPSC frame, and then the
// read of the size on a third thread.
template <class Producer, class Consumer>
[[nodiscard]] int run_spsc_handles(Spsc const& channel, Producer&& producer, Consumer&& consumer) {
    // The handles of the frame keep the ownership of their ends.
    static_assert(!std::is_copy_constructible_v<Producer>);
    static_assert(!std::is_copy_assignable_v<Producer>);
    static_assert(std::is_move_constructible_v<Producer>);
    static_assert(!std::is_move_assignable_v<Producer>);
    static_assert(!std::is_move_assignable_v<Consumer>);
    static_assert(c::per_call_working_set_of_v<Producer> == Spsc::ProducerEnd::per_call_working_set);

    // An empty pop gives the value -1, which no push gave.
    if (consumer.try_pop().value_or(-1) != 100) {
        std::fprintf(stderr, "the body of with_recombined_access did not reach the ring\n");
        return 1;
    }

    for (int i = 0; i < 8; ++i) {
        if (!producer.try_push(i)) {
            std::fprintf(stderr, "SPSC producer was refused below capacity\n");
            return 1;
        }
    }
    if (producer.try_push(8)) {
        std::fprintf(stderr, "SPSC producer pushed past capacity\n");
        return 1;
    }
    if (producer.size_approx(kSnapshot) != 8 || consumer.size_approx(kSnapshot) != 8
        || channel.size_approx(kSnapshot) != 8) {
        std::fprintf(stderr, "the three size views disagreed\n");
        return 1;
    }

    for (int i = 0; i < 8; ++i) {
        if (consumer.try_pop().value_or(-1) != i) {
            std::fprintf(stderr, "SPSC consumer got item %d out of order\n", i);
            return 1;
        }
    }
    if (consumer.try_pop().is_some()) {
        std::fprintf(stderr, "SPSC consumer popped from an empty channel\n");
        return 1;
    }
    return size_on_a_third_thread(channel, std::move(producer), std::move(consumer));
}

[[nodiscard]] int spsc_split_and_run() {
    Spsc channel{};

    // The split of the root makes the two endpoint tokens, and no other
    // path gives a token of this brand.
    auto whole = trace_root();

    // The whole permission is the proof that no handle is alive, so the
    // body reaches the ring itself.  Here it leaves one value behind.
    auto returned =
        channel.with_recombined_access(std::move(whole), [](auto& ring) noexcept { (void)ring.try_push(100); });
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Spsc::producer_tag, Spsc::consumer_tag>(std::move(returned));

    // Always false by construction: there is no refcount to drain, and
    // the accessor exists only so this channel matches the shape of the
    // pool-backed ones.  Surrendering the recombined whole permission
    // is what proves no endpoint handle is alive here.
    static_assert(!Spsc::is_exclusive_active());
    return c::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                        [&channel](auto producer, auto consumer) noexcept {
                            return run_spsc_handles(channel, std::move(producer), std::move(consumer));
                        });
}

// The release door gives the consumer role and its token back, and the
// released handle names no channel.  The token opens a new consumer
// handle with no second claim.
[[nodiscard]] int release_unbinds_the_consumer() noexcept {
    Spsc channel{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Spsc::producer_tag, Spsc::consumer_tag>(trace_root());
    ::foundation::linear::drop(std::move(producer_perm));
    bool is_released_bound = true;
    auto token = c::with_consumer(channel, std::move(consumer_perm), [&is_released_bound](auto consumer) noexcept {
        auto given = std::move(consumer).release();
        is_released_bound = consumer.channel_identity().is_bound();
        return given;
    });
    bool is_second_bound = false;
    auto second_token = c::with_consumer(channel, std::move(token), [&is_second_bound](auto second) noexcept {
        is_second_bound = second.channel_identity().is_bound();
        return std::move(second).release();
    });
    ::foundation::linear::drop(std::move(second_token));
    if (is_released_bound || !is_second_bound) {
        fixy::report(fixy::Sink::Err, "a released consumer names its channel, or its token opened no consumer\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    if (const int rc = spsc_split_and_run(); rc != 0) return rc;
    if (const int rc = release_unbinds_the_consumer(); rc != 0) return rc;
    return 0;
}
