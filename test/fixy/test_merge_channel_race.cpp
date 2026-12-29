// The parked merge channel (fixy/concurrent/ParkedMergeChannel.h) at the scale of 64 producers
// with 10^6 items each, under ThreadSanitizer.  The items divide into kParts races of their own,
// and CTest runs each one as a test.  So the close of the channel races once in each part too.
//
//   - Each producer owns its end on a thread of its own.  It sends its own items in order, and it
//     parks on the room of its lane while the lane is full.  Then it closes.
//   - The consumer receives to the end of the stream, and it parks while the channel is empty and
//     open.  The items of each producer come in the order of their sends with no gap, and the
//     count of the items is the whole set.  So the consumer takes each item one time.
//
// The test runs only in the tsan preset (test/fixy/CMakeLists.txt).  There, a missing order of a
// lane, a wake or the ends of the producers is a race that ThreadSanitizer reports.  The other
// presets run the smaller races of test_merge_channel and test_parked_merge_channel.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include "slot_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;

inline constexpr std::size_t kProducers = 64;
// The count of the parts, which test/fixy/CMakeLists.txt gives as the second argument.
inline constexpr std::uint32_t kParts = 4;
// The items of each producer in one part.
inline constexpr std::uint64_t kItemsEach = 1000000 / kParts;
using Shape = cc::ParkedMergeOf<Item, cc::LaneCells{256}, cc::LaneCount{kProducers}>;

// A side that finds its lane full or the channel empty spins for 2 us, and then parks
// (fixy/concurrent/EventCount.h).  So a thread whose peer does not run sleeps in the kernel, and
// the race does not grow with the load of the host.
using cc::operator""_us;
using WaitPolicy = cc::SpinFor<2_us>;

// What the consumer saw: the items, and those that came out of the order of their producer.
struct RaceCount {
    std::uint64_t received = 0;
    std::uint64_t out_of_order = 0;
};

// Counts each item, whose producer stands in the high word and whose place in the low word.
class ItemCounter final {
    ::fixy::FixedArray<std::uint64_t, kProducers> next_{};
    RaceCount count_{};

public:
    void take(Item item) noexcept {
        auto const producer = ::fixy::Index<kProducers>::check(item >> 32).expect("an item names its producer");
        std::uint64_t const place = item & 0xFFFFFFFFu;
        if (place != next_.at(producer)) ++count_.out_of_order;
        next_.set(producer, place + 1);
        ++count_.received;
    }
    [[nodiscard]] RaceCount count() const noexcept { return count_; }
};

template <class Consumer>
[[nodiscard]] RaceCount receive_each_item(WorkerCtx const& ctx, Consumer consumer) noexcept {
    ItemCounter counter{};
    for (bool has_ended = false; !has_ended;)
        consumer.template receive_waiting<WaitPolicy>(ctx).match(
            [&counter](Item item) noexcept { counter.take(item); },
            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    static_cast<void>(std::move(consumer).close(ctx));
    return counter.count();
}

// Runs the producers on threads of their own and the consumer on the calling thread, and gives
// what the consumer saw.
[[nodiscard]] RaceCount run_the_race() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    auto const send = [](::fixy::thread::BesideIndex index, auto producer, auto const& own_ctx) noexcept {
        for (std::uint64_t place = 0; place < kItemsEach; ++place) {
            Item const item = std::uint64_t{index.raw()} << 32 | place;
            CRUCIBLE_FATAL_INVARIANT(
                producer.template send_waiting<WaitPolicy>(own_ctx, item).template is<cc::ItemTaken>());
        }
        return std::move(producer).close(own_ctx);
    };
    auto body = [&ctx, &send](auto&, auto consumer, auto producers) noexcept {
        auto receive = [&ctx, own = std::move(consumer)]() mutable noexcept {
            return receive_each_item(ctx, std::move(own));
        };
        return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers), send,
                                                 std::move(receive))
            .match([](RaceCount count) noexcept { return count; },
                   [](auto /*refusal*/) noexcept -> RaceCount { ::fixy::fatal("the host starts each producer"); });
    };
    return cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<kProducers>(), body);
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
    ::fixy::report(::fixy::Sink::Out, "test_merge_channel_race: PASSED for {} producers of {} items\n", kProducers,
                   kItemsEach);
    return 0;
}
