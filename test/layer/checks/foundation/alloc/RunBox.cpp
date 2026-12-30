// The compile-time checks of foundation/alloc/RunBox.h.

#include <foundation/alloc/RunBox.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The words of the turns take 12 bytes, and a run takes 8 bytes.  Each byte of the boxes has a name.
static_assert(sizeof(BoxTurns) == 12 && sizeof(BoxedRun) == 8);
static_assert(sizeof(RunBox) == 24 + kRunsOfBox * sizeof(BoxedRun) && ::foundation::reflect::NamedBytes<RunBox>);
static_assert(sizeof(HeapBoxes) == 832 && ::foundation::reflect::NamedBytes<HeapBoxes>);
// The zero bytes of a fresh slot of a heap are idle boxes with no run.
static_assert(::foundation::reflect::ZeroImage<HeapBoxes>);
// One call takes the runs of one box, so each box goes back whole.
static_assert(kPageSlice.pages <= kBoxCallPages && kRunsOfBox <= kMaxFreeRuns);

// A name keeps its heap and its place, and the default one names no box.
namespace box_name_check {
inline constexpr BoxName kLast{owner_entry_of(HeapId{7}),
                               BoxPlace{::foundation::core::StaticIndex<kBoxesOfHeap - 1>{}}};
}  // namespace box_name_check
static_assert(sizeof(BoxName) == 4 && BoxName{}.is_none() && !box_name_check::kLast.is_none());
static_assert(box_name_check::kLast.heap() == owner_entry_of(HeapId{7}));
static_assert(box_name_check::kLast.place().raw() == kBoxesOfHeap - 1);

// The boxes and the chain stay at their place, and only the root makes a batch.
static_assert(!std::is_copy_constructible_v<HeapBoxes>);
static_assert(!std::is_copy_constructible_v<RunBox> && !std::is_copy_constructible_v<BoxTurns>);
static_assert(!std::is_copy_constructible_v<BoxChain> && !std::is_copy_constructible_v<BoxBatch>);
static_assert(!std::is_default_constructible_v<BoxBatch> && !std::is_trivially_copyable_v<BoxBatch>);

// A span grows to the whole pages of the host.  With pages of 4 KiB it stays as it is, and the last page
// of a chunk stays in the chunk.
namespace page_span_check {
[[nodiscard]] consteval bool grows_to(std::size_t kibibytes, PageSpan span, std::size_t first, std::size_t last) {
    PageSpan const grown = span.widened(HostPage{::foundation::core::ByteCount{kibibytes << 10}});
    return grown.first.raw() == first && grown.last.raw() == last && grown.chunk.raw() == span.chunk.raw();
}
inline constexpr PageSpan kSpan{
    .chunk = ChunkIndex{3}, .first = ChunkPageIndex::mask(21), .last = ChunkPageIndex::mask(37)};
}  // namespace page_span_check
static_assert(page_span_check::grows_to(4, page_span_check::kSpan, 21, 37));
static_assert(page_span_check::grows_to(16, page_span_check::kSpan, 20, 39));
static_assert(page_span_check::grows_to(64, page_span_check::kSpan, 16, 47));
static_assert(page_span_check::grows_to(64, whole_chunk(ChunkIndex{3}), 0, kPagesPerChunk - 1));

}  // namespace foundation::alloc
