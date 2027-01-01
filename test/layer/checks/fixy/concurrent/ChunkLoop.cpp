// The compile-time checks of fixy/concurrent/ChunkLoop.h.

#include <fixy/concurrent/ChunkLoop.h>

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Demand.h>
#include <foundation/alloc/PlaceFacts.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::chunk_loop_checks {

struct CheckBrand final {};
struct OtherBrand final {};
constexpr ChunkBytes kChunk{std::size_t{64} << 10};
constexpr MostChunks kMost{64};
using Shape = ChunksOf<std::uint64_t, kChunk, kMost>;
using Loop = Shape::channel<CheckBrand>;
using OtherLoop = Shape::channel<OtherBrand>;
using Writer = Loop::WriterEnd;
using Reader = Loop::ReaderEnd;

// Each end is linear and owes a consume, the drop door does not end it, and a thread can own it.
// Only an end that the caller gives up closes, and it gives its proof.
template <class End>
concept Closes = requires(End end, ::fixy::BgLoadCtx const& ctx) {
    { static_cast<End>(end).close(ctx) } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<End>>>;
};
template <class End>
inline constexpr bool ends_only_at_its_close =
    ::foundation::linear::is_linear_v<End> && ::foundation::linear::owes_consume_at_end(^^End)
    && !::foundation::linear::DroppableLinear<End> && ::fixy::thread::ThreadRight<End> && !Closes<End&> && Closes<End&&>
    && !std::is_copy_constructible_v<End> && !std::is_move_assignable_v<End>;
static_assert(ends_only_at_its_close<Writer> && ends_only_at_its_close<Reader>);

// The ends of two loops have two types.
static_assert(!std::is_constructible_v<Reader, OtherLoop::ReaderEnd>);
static_assert(!std::is_constructible_v<Loop::writer_position, OtherLoop::writer_position>);

// Only the scope mint builds a loop.  Two threads can write it, because each door of it that writes
// takes the key of an end.
static_assert(!std::is_default_constructible_v<Loop> && !std::is_move_constructible_v<Loop>);
static_assert(::foundation::transfer::Synchronized<Loop>);

// The compiler knows the most memory of a loop: the blocks of its most chunks, and no byte more.
static_assert(::foundation::alloc::StatesPlaces<Loop>);
constexpr ::foundation::alloc::PartBound kBound = ::foundation::alloc::bound_part<Loop>();
static_assert(kBound.contents.raw() == static_cast<std::size_t>(kMost));
static_assert(kBound.memory.heap.raw()
              == static_cast<std::size_t>(kMost) * ::foundation::alloc::most_memory_of<Loop::box_type>().heap.raw());
static_assert(kBound.memory.heap.raw() == static_cast<std::size_t>(kMost) * static_cast<std::size_t>(kChunk));

// The count of the chunks follows the second cache of the host, inside of the bounds of the shape.
consteval std::int64_t chunks_of(std::size_t l2_bytes) {
    return count_chunks_for<kChunk, kMost>(HostFacts{.l2_bytes = l2_bytes}).raw();
}
static_assert(chunks_of(std::size_t{1} << 20) == 32 && chunks_of(std::size_t{256} << 10) == 8);
static_assert(chunks_of(0) == 2 && chunks_of(~std::size_t{0}) == 64);

}  // namespace fixy::concurrent::detail::chunk_loop_checks
