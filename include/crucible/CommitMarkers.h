#pragma once

// The commit markers that reach the publish stage of the background thread while it packs a
// region (crucible/BackgroundThread.h).
//
// The drain stage sends about one batch in a millisecond, and each batch gives one marker.  The
// packing of a large region takes longer than the channel can hold its markers, and the build stage
// would then wait for room with the next graph.  So the publish stage takes the markers between two
// steps of the packing.  The two parts of a marker have two times:
//
//   The floors of the metadata log count when the marker comes.  The build stage copied the records
//   of each work in front of the marker before it sent the marker on, and the channel is FIFO.  A
//   region in hand or in the stash holds those copies and no record of the log.  So nobody reads a
//   record below the floors any more, and the producer gets its room back at once.
//
//   The ops count after the publish of each region in front of the marker.  A flush returns at that
//   count, and it promises those regions.
//
//   WaitingOps waiting{}          no op waits
//   waiting.add(marker)           the ops of a marker that came
//   waiting.take()                the ops of all of them, or 0
//   take_markers(...)             takes the markers that the channel holds
//   take_packing_turn(...)        one turn of the stage with a packing in hand
//
// Before the build stage, the detect stage keeps one marker while that stage has work, so the
// markers do not fill the channel between the two (BgGraphCommit):
//
//   KeptMarker kept{}      no marker
//   kept.join(ops)         the ops of a batch join the kept marker
//   kept.take()            the ops of the marker that goes
//
// The stage handles no region and no end of the stream before the packing in hand ends.  The one that
// comes stays in the stash of the stage, and the markers after it stay in the channel.  So the
// regions and the counts keep their order.

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/concurrent/ChannelEnd.h>

#include <cstdint>
#include <utility>

namespace crucible::detail {

// The ops of the markers that wait for the publish of the region in hand.  The thread of the publish
// stage owns the object.
class WaitingOps final {
public:
    // Complexity: O(1).
    void add(BgGraphCommit const& marker) noexcept { ops_ = ::fixy::strict_add(ops_, marker.commit_count); }

    // The ops of each marker since the call before.  No op waits after the call.
    [[nodiscard]] uint32_t take() noexcept {
        uint32_t const ops = ops_;
        ops_ = 0;
        return ops;
    }

private:
    uint32_t ops_ = 0;
};

// The marker that the detect stage keeps while the build stage has a message left
// (BgGraphCommit of crucible/BackgroundThread.h): the count of the ops of each batch that
// joined, and no floor, because a marker takes its floors when it goes.  A batch of an ask
// can hold no op, and its marker still brings a floor, so a kept count of 0 is a marker.
// The thread of the detect stage owns the object.
class KeptMarker final {
public:
    [[nodiscard]] bool is_none() const noexcept { return ops_.is_none(); }

    // Complexity: O(1).
    void join(uint32_t ops) noexcept { ops_ = ::fixy::some(::fixy::strict_add(take(), ops)); }

    // The ops of the marker, or 0 with no marker.  The stage keeps no marker after the call.
    [[nodiscard]] uint32_t take() noexcept { return ops_.take().value_or(0u); }

private:
    ::fixy::Option<uint32_t> ops_{};
};

// The most receives of one turn.  It is the count of the messages that the channel holds, so a turn
// takes each marker that waits at its start, and a fast sender cannot hold the stage in a turn.
inline constexpr uint32_t kMarkersOfTurn = 64;

// Takes the markers that the input holds, up to the first region, the end of the stream or an empty
// channel.  It gives each marker to release, which gives the records below its floors back, and it
// adds the ops of the marker to the waiting ones.  A region and the end go into the stash.  With a
// stash that holds one already, the call takes nothing.  The Box of the message is a parameter, so a
// test can send regions with no graph.  Complexity: O(kMarkersOfTurn).
template <class Ctx, class Input, class Item, class Release>
void take_markers(Ctx const& ctx, Input& input, WaitingOps& waiting,
                  ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed, Release const& release) noexcept {
    using Received = ::fixy::concurrent::Received<Item>;
    for (uint32_t receive = 0; receive < kMarkersOfTurn && stashed.is_none(); ++receive) {
        bool const is_empty = input.try_receive(ctx).match(
            [&waiting, &stashed, &release](Item item) noexcept {
                ::fixy::Option<BgGraphCommit> const came =
                    item->payload.match([](auto const& /*region*/) noexcept { return ::fixy::Option<BgGraphCommit>{}; },
                                        [](BgGraphCommit const& marker) noexcept { return ::fixy::some(marker); });
                for (BgGraphCommit const& marker : came) {
                    release(marker);
                    waiting.add(marker);
                }
                if (came.is_none()) stashed.fill(Received{std::move(item)});
                return false;
            },
            [](::fixy::concurrent::RingEmpty) noexcept { return true; },
            [&stashed](::fixy::concurrent::StreamEnded ended) noexcept {
                stashed.fill(Received{ended});
                return false;
            });
        if (is_empty) return;
    }
}

// One turn of the publish stage with a packing in hand.  The stage takes the markers that came since
// the turn before, and then one step of the packing.  pack_on takes that step, and it is true while the
// packing goes on.  When it ends, the region is published, or a reset made it stale.  The turn then
// gives the waiting ops to count.  True while the packing goes on.
template <class Ctx, class Input, class Item, class PackOn, class Release, class Count>
[[nodiscard]] bool take_packing_turn(Ctx const& ctx, Input& input, WaitingOps& waiting,
                                     ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed, PackOn const& pack_on,
                                     Release const& release, Count const& count) noexcept {
    take_markers(ctx, input, waiting, stashed, release);
    if (pack_on()) return true;
    uint32_t const ops = waiting.take();
    if (ops != 0) count(ops);
    return false;
}

}  // namespace crucible::detail
