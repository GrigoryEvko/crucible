// The merge form of the parked channel (fixy/concurrent/ParkedChannel.h over a
// merge of fixy/concurrent/PermissionedChannel.h) at the scale of 64
// producers with 10^6 items each, under ThreadSanitizer.  The items divide into
// kParts races of their own, and CTest runs each one as a test.  So the open and
// the close of the channel race once in each part too.
//
//   - Each producer opens the frame of its handle on a thread of its own: the
//     pool lends a share, and the handle claims a lane.  Each producer waits
//     until each one opened, so no producer closes the stream before the last
//     one opened.  Then it pushes its own items in order, and it parks on the
//     room of its lane while the lane is full.
//   - The consumer receives until the receive gives no item, and it parks
//     while the channel is empty and open.  The items of each producer come
//     in the order of their pushes with no gap, and the count of the items is
//     the whole set.  So the consumer takes each item one time.  The receive
//     ends with NoItem::Closed, after the last item and the close of the last
//     producer.
//
// The test runs only in the tsan preset (test/fixy/CMakeLists.txt).  There, a
// missing order of a lane, a claim, a wake or the roster of the producers is
// a race that ThreadSanitizer reports.  The other presets run the smaller
// races of test_merge_ring and test_parked_merge_channel.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

using Item = std::uint64_t;

struct RaceTag {};

inline constexpr std::size_t kProducers = 64;
// The count of the parts, which test/fixy/CMakeLists.txt gives as the second argument.
inline constexpr std::uint32_t kParts = 4;
// The items of each producer in one part.
inline constexpr std::uint64_t kItemsEach = 1000000 / kParts;
inline constexpr std::size_t kLaneCells = 256;

// A side that finds its lane full or the channel empty spins for 2 us, and
// then parks (fixy/concurrent/EventCount.h).  So a thread whose peer does not
// run sleeps in the kernel, and the race does not grow with the load of the
// host.
using WaitPolicy = cc::SpinThenPark<2000>;

using ProducerCount = ::fixy::thread::BesideCount<kProducers>;
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

[[nodiscard]] eff::cap::Nondet nondet_of(auto const& ctx) noexcept {
    return eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
}

// The item of a producer: its index in the high word and its place in the low
// word.
[[nodiscard]] Item item_of(std::uint64_t producer, std::uint64_t place) noexcept { return (producer << 32) | place; }

// The open frames of the producers: their count, and the event count that the
// last producer to open notifies.  A producer that waits for the others parks
// there.  Under ThreadSanitizer each atomic op of one word takes the lock of
// that word, so 64 threads that spin on the count would starve the add of the
// last ones.
struct OpenFrames {
    ::fixy::Atomic<std::uint64_t> count{0};
    cc::EventCount opened{};
};

// Counts the frame of one producer, and waits until each producer opened its
// frame.
void open_and_wait(::fixy::BgLoadCtx const& bg, OpenFrames& frames) noexcept {
    if (frames.count.fetch_add_acq_rel(1) + 1 == kProducers) frames.opened.notify_all(bg);
    cc::wait_for<WaitPolicy>(bg, frames.opened,
                             [&frames]() noexcept { return frames.count.load_acquire() >= kProducers; });
}

// What the consumer saw: the items, the items that came out of the order of
// their producer, and whether the receive ended with NoItem::Closed.
struct RaceCount {
    std::uint64_t received = 0;
    std::uint64_t out_of_order = 0;
    bool is_closed = false;
};

// The next place of each producer, read by the index of the producer.
class NextPlaces {
    ::fixy::FixedArray<std::uint64_t, kProducers> next_{};

public:
    // True when item comes at the next place of its producer.  The place
    // after it is then the next one.
    [[nodiscard]] bool take(Item item) noexcept {
        std::uint64_t const place = item & 0xFFFFFFFFu;
        return ::fixy::Index<kProducers>::check(item >> 32)
            .match(
                [this, place](::fixy::Index<kProducers> producer) noexcept {
                    bool const is_next = place == next_.at(producer);
                    next_.set(producer, place + 1);
                    return is_next;
                },
                [] noexcept { return false; });
    }
};

// The lent value of a producer frame.  The race lends while the root is in
// the pool, so an empty lend ends the process.
template <class Value>
[[nodiscard]] Value expect_lent(::fixy::Option<Value>&& lent) noexcept {
    return std::move(lent).expect("the merge lends a producer while its root is in the pool");
}

// Runs the producers on threads of their own and the consumer on the calling
// thread, and gives what the consumer saw.
[[nodiscard]] RaceCount run_the_race() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::merge, RaceTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<Item, kLaneCells, decltype(root), cc::LaneCount{kProducers}>>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    Parked channel{std::move(producer_root)};
    OpenFrames frames{};
    return cc::with_consumer(channel, std::move(consumer_perm), [&channel, &frames](auto consumer) noexcept {
        RaceCount const count =
            ::fixy::thread::run_beside_each(
                WorkerCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                ProducerCount::check(kProducers).expect("the count of producers is at most the bound"),
                [&channel, &frames](::fixy::thread::BesideIndex index) noexcept {
                    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                    std::uint64_t const producer = index.raw();
                    static_cast<void>(expect_lent(
                        cc::with_producer(channel, nondet_of(bg), [&bg, &frames, producer](auto handle) noexcept {
                            open_and_wait(bg, frames);
                            for (std::uint64_t place = 0; place < kItemsEach; ++place) {
                                CRUCIBLE_FATAL_INVARIANT(
                                    handle.template push_waiting<WaitPolicy>(bg, item_of(producer, place)).is_ok());
                            }
                            std::move(handle).close(bg);
                        })));
                },
                [owned = std::move(consumer)]() mutable noexcept {
                    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                    RaceCount got{};
                    NextPlaces next{};
                    ::fixy::Result<Item, cc::NoItem> received = owned.template receive_waiting<WaitPolicy>(bg);
                    while (received.is_ok()) {
                        if (!next.take(std::move(received).expect("the test above found an item"))) ++got.out_of_order;
                        ++got.received;
                        received = owned.template receive_waiting<WaitPolicy>(bg);
                    }
                    got.is_closed = received.err().value_or(cc::NoItem::Empty) == cc::NoItem::Closed;
                    std::move(owned).close(bg);
                    return got;
                })
                .expect("the host starts the threads of the race");
        return count;
    });
}

// The decimal argument at a position of the command PART PARTS.
[[nodiscard]] std::uint32_t argument_at(std::size_t position) noexcept {
    return ::fixy::parse<std::uint32_t>(::fixy::os::args().get(position).expect("the command is: PART PARTS").view())
        .expect("PART and PARTS are decimal integers");
}

}  // namespace

int main() {
    CRUCIBLE_FATAL_INVARIANT(argument_at(2) == kParts);
    CRUCIBLE_FATAL_INVARIANT(argument_at(1) < kParts);
    RaceCount const count = run_the_race();
    CRUCIBLE_FATAL_INVARIANT(count.received == kProducers * kItemsEach);
    CRUCIBLE_FATAL_INVARIANT(count.out_of_order == 0);
    CRUCIBLE_FATAL_INVARIANT(count.is_closed);
    ::fixy::report(::fixy::Sink::Out, "test_merge_channel_race: PASSED for {} producers of {} items\n", kProducers,
                   kItemsEach);
    return 0;
}
