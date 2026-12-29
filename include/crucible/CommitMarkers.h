#pragma once

// The commit markers that reach the publish stage of the background thread while it packs a
// region (crucible/BackgroundThread.h).
//
// A marker stands behind each region that the build stage sent before it.  So the publish stage
// commits a marker only after the publish of those regions.  The drain stage sends about one
// batch in a millisecond, and each batch gives one marker.  The packing of a large region takes
// longer than the channel can hold its markers, and the build stage would then wait for room with
// the next graph.  So the publish stage takes the markers between two steps of the packing, and it
// joins them into one marker.  It commits that marker after the publish of the region in hand.
//
//   CommitMarkers markers{}       no marker waits
//   markers.join(later)           a marker that came after each one before it
//   markers.take()                the one marker in the place of all of them, or none
//   take_markers(...)             takes the markers that the channel holds
//   take_packing_turn(...)        one turn of the stage with a packing in hand
//
// The stage handles no region and no end of the stream before the packing in hand ends.  The one that
// comes stays in the stash of the stage, and the markers after it stay in the channel.  So the
// regions and the markers keep their order.

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/concurrent/ChannelEnd.h>

#include <cstdint>
#include <utility>

namespace crucible::detail {

// The markers that wait for the publish of the region in hand, as one marker.  The thread of the
// publish stage owns the object.
class CommitMarkers final {
public:
    // Joins a marker to the ones before it.  Its count adds to their counts.  Its floors take the
    // place of theirs, because the floors of a stream do not go back.  Complexity: O(1).
    void join(BgGraphCommit const& later) noexcept {
        uint32_t const count_before =
            joined_.match([](BgGraphCommit const& joined) noexcept { return joined.commit_count; },
                          [] noexcept { return uint32_t{0}; });
        joined_ = ::fixy::some(BgGraphCommit{.commit_count = ::fixy::strict_add(count_before, later.commit_count),
                                             .meta_floor = later.meta_floor,
                                             .tail_floor = later.tail_floor});
    }

    // The one marker, and no marker waits after the call.  None when no marker came.
    [[nodiscard]] ::fixy::Option<BgGraphCommit> take() noexcept { return joined_.take(); }

private:
    ::fixy::Option<BgGraphCommit> joined_{};
};

// The most receives of one turn.  It is the count of the messages that the channel holds, so a turn
// takes each marker that waits at its start, and a fast sender cannot hold the stage in a turn.
inline constexpr uint32_t kMarkersOfTurn = 64;

// Takes the markers that the input holds, up to the first region, the end of the stream or an empty
// channel.  A region and the end go into the stash.  With a stash that holds one already, the call
// takes nothing.  The Box of the message is a parameter, so a test can send regions with no graph.
// Complexity: O(kMarkersOfTurn).
template <class Ctx, class Input, class Item>
void take_markers(Ctx const& ctx, Input& input, CommitMarkers& markers,
                  ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed) noexcept {
    using Received = ::fixy::concurrent::Received<Item>;
    for (uint32_t receive = 0; receive < kMarkersOfTurn && stashed.is_none(); ++receive) {
        bool const is_empty = input.try_receive(ctx).match(
            [&markers, &stashed](Item item) noexcept {
                bool const is_marker = item->payload.match([](auto const& /*region*/) noexcept { return false; },
                                                           [&markers](BgGraphCommit const& marker) noexcept {
                                                               markers.join(marker);
                                                               return true;
                                                           });
                if (!is_marker) stashed.fill(Received{std::move(item)});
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
// gives the one marker to commit.  True while the packing goes on.
template <class Ctx, class Input, class Item, class PackOn, class Commit>
[[nodiscard]] bool take_packing_turn(Ctx const& ctx, Input& input, CommitMarkers& markers,
                                     ::fixy::Option<::fixy::concurrent::Received<Item>>& stashed, PackOn const& pack_on,
                                     Commit const& commit) noexcept {
    take_markers(ctx, input, markers, stashed);
    if (pack_on()) return true;
    for (BgGraphCommit const& marker : markers.take())
        commit(marker);
    return false;
}

}  // namespace crucible::detail
