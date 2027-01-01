// The compile-time checks of foundation/alloc/Window.h.

#include <foundation/alloc/Window.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/core/Index.h>

#include <concepts>
#include <cstddef>
#include <type_traits>

namespace foundation::alloc {

// A window owns its two reservations: it moves out of the reserve door, and
// it has no copy and no assignment.
static_assert(std::is_nothrow_move_constructible_v<Window>);
static_assert(!std::is_copy_constructible_v<Window> && !std::is_copy_assignable_v<Window>);
static_assert(!std::is_move_assignable_v<Window>);

// A source holds atomic words at one address, and it takes its window only
// by move.
static_assert(!std::is_copy_constructible_v<ChunkSource> && !std::is_move_constructible_v<ChunkSource>);
static_assert(std::is_constructible_v<ChunkSource, Window&&> && !std::is_constructible_v<ChunkSource, Window const&>);

// The heaps read the counts of the news and of the asked flips from one cache line, which a step of the purge writes only
// for news.
static_assert(RestWords::keeps_counts_of_heaps_apart());

// The source holds one state word for each extent of a window of 1 TiB, and
// the number of an extent is an index below that count.
static_assert(kMostExtents == 1024);
static_assert(std::is_same_v<ExtentIndex, ::foundation::core::Index<kMostExtents>>);

// The writers of an entry: no caller writes the map through a Window, and
// the source gives a chunk to another heap only with the OwnedChunk of the
// chunk, not with its index.
template <class W>
concept WritesTheMap = requires(W& window) { window.write_owner_(ChunkIndex{0}, ChunkOwner::none); };
static_assert(!WritesTheMap<Window>);

template <class Chunk>
concept GivesTheChunk = requires(ChunkSource& source, Chunk chunk) { source.set_owner(chunk, ChunkOwner::none); };
static_assert(GivesTheChunk<OwnedChunk> && !GivesTheChunk<ChunkIndex> && !GivesTheChunk<ClaimedChunk>);

// The writers of a table: the proof of an owner does not copy or move, so no
// holder keeps it past its call, and only the owner of the proof makes one.
// The fixtures neg_alloc_window_publish_with_no_writer and
// neg_alloc_window_table_writer_outside_its_owner refuse a publish with no
// proof and a proof outside its owner.
struct SampleTableOwner final {};
static_assert(!std::is_copy_constructible_v<WindowTableWriter<SampleTableOwner>>);
static_assert(!std::is_move_constructible_v<WindowTableWriter<SampleTableOwner>>);
static_assert(!std::is_default_constructible_v<WindowTableWriter<SampleTableOwner>>);

// The purger of a source: the purge takes the proof of the one purger, and
// a source with no proof does not purge.  The fixtures
// neg_alloc_purge_with_no_writer and neg_alloc_purge_writer_outside_its_owner
// refuse a purge with no proof and a proof outside its owner.
struct SamplePurgeOwner final {};
static_assert(!std::is_copy_constructible_v<ChunkPurgeWriter<SamplePurgeOwner>>);
static_assert(!std::is_move_constructible_v<ChunkPurgeWriter<SamplePurgeOwner>>);
static_assert(!std::is_default_constructible_v<ChunkPurgeWriter<SamplePurgeOwner>>);
template <class S>
concept PurgesWithNoWriter = requires(S& source) { source.purge_step(); };
template <class S, class Owner>
concept PurgesWithWriter = requires(S& source, ChunkPurgeWriter<Owner> const& writer) {
    { source.purge_step(writer) } -> std::same_as<PurgeStep>;
};
static_assert(!PurgesWithNoWriter<ChunkSource> && PurgesWithWriter<ChunkSource, SamplePurgeOwner>);

// The diagnostic gives its text only to a caller that holds it.
template <class D>
concept ReadsTheText = requires(D&& diagnostic) { static_cast<D&&>(diagnostic).text(); };
static_assert(ReadsTheText<WindowDiagnostic const&> && !ReadsTheText<WindowDiagnostic const&&>);

}  // namespace foundation::alloc
