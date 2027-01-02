#pragma once

// The commit markers that reach the publish stage of the background thread while it packs a
// region (crucible/BackgroundThread.h).
//
// The drain stage sends about one batch in a millisecond, and each batch gives one marker.  The
// packing of a large region takes longer than the channel can hold its markers, and the build stage
// would then wait for room with the next graph.  So the publish stage takes the markers between two
// steps of the packing.  The ops of a marker count after the publish of each region in front of it.
// A flush returns at that count, and it promises those regions.
//
// The records of the metadata log do not wait for a publish (crucible/CopiedFloors.h).
//
//   take_markers(...)             takes the markers that the channel holds
//   take_packing_turn(...)        one turn of the stage with a packing in hand
//
// Before the build stage, the detect stage keeps one marker while that stage has some messages
// left, so the markers do not fill the channel between the two (BgGraphCommit).
//
// Each of the two stages joins its markers in one:
//
//   KeptMarker kept{}      no marker
//   kept.join(marker)      a marker joins the kept one
//   kept.sum()             a copy of the marker, for a message that the host can refuse
//   kept.take()            the marker that goes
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

// The marker that a stage keeps (BgGraphCommit of crucible/BackgroundThread.h): the sum of each
// marker that joined.  It has no floor, because a marker takes its floors when it goes.  The detect
// stage keeps one while the build stage has some messages left, and the publish stage keeps one for
// the publish of the region in hand.  A batch of an ask can hold no op, and its marker still brings
// a floor and the look at the marks, so a kept count of 0 is a marker.  The thread of the stage owns
// the object.
class KeptMarker final {
public:
    [[nodiscard]] bool is_none() const noexcept { return !has_marker_; }

    // Complexity: O(1).
    void join(BgGraphCommit const& later) noexcept {
        sum_ = sum_.joined_with(later);
        has_marker_ = true;
    }

    // A copy of the marker, or one that counts nothing.  The stage keeps the marker until its
    // message is there (take).
    [[nodiscard]] BgGraphCommit sum() const noexcept { return sum_; }

    // The marker, or one that counts nothing.  The stage keeps no marker after the call.
    [[nodiscard]] BgGraphCommit take() noexcept {
        BgGraphCommit const gone = sum_;
        sum_ = BgGraphCommit{};
        has_marker_ = false;
        return gone;
    }

private:
    BgGraphCommit sum_{};
    bool has_marker_ = false;
};

// The most receives of one turn.  It is the count of the messages that the channel holds, so a turn
// takes each marker that waits at its start, and a fast sender cannot hold the stage in a turn.
inline constexpr uint32_t kMarkersOfTurn = 64;

// Takes the markers that the input holds, up to the first region, the end of the stream or an empty
// channel.  Each one joins the waiting marker.  A region, an iteration that is equal
// to the region in hand, and the end go into the stash.  With a stash that holds one already, the call
// takes nothing.  The Box of the message is a parameter, so a test can send regions with no graph.
// Complexity: O(kMarkersOfTurn).
template <class Ctx, class Input, class Item>
void take_markers(Ctx const& ctx, Input& input, KeptMarker& waiting,
                  ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed) noexcept {
    using Received = ::fixy::concurrent::Received<Item>;
    for (uint32_t receive = 0; receive < kMarkersOfTurn && stashed.is_none(); ++receive) {
        bool const is_empty = input.try_receive(ctx).match(
            [&waiting, &stashed](Item item) noexcept {
                ::fixy::Option<BgGraphCommit> const came =
                    item->payload.match([](auto const& /*region*/) noexcept { return ::fixy::Option<BgGraphCommit>{}; },
                                        [](BgGraphCommit const& marker) noexcept { return ::fixy::some(marker); },
                                        [](RepeatedRegion) noexcept { return ::fixy::Option<BgGraphCommit>{}; });
                for (BgGraphCommit const& marker : came)
                    waiting.join(marker);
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
// packing goes on.  When it ends, the region is published, a reset made it stale, or the host refused a
// block of the packing.  The turn then gives the waiting marker to count, if one came.  True while the
// packing goes on.
template <class Ctx, class Input, class Item, class PackOn, class Count>
[[nodiscard]] bool take_packing_turn(Ctx const& ctx, Input& input, KeptMarker& waiting,
                                     ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed, PackOn const& pack_on,
                                     Count const& count) noexcept {
    take_markers(ctx, input, waiting, stashed);
    if (pack_on()) return true;
    if (!waiting.is_none()) count(waiting.take());
    return false;
}

}  // namespace crucible::detail
