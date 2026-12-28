// The compile-time checks of foundation/core/ChunkQueue.h.

#include <foundation/core/ChunkQueue.h>

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::chunk_queue_checks {

using Queue = ChunkQueue<8, std::uint64_t, std::uint32_t>;

// A queue holds the directory, which is a pointer and a mask, and two positions.
static_assert(sizeof(Queue) == 4 * sizeof(std::uint64_t));

// The empty queue holds no row, and its first row has the position 0.
static_assert(Queue{}.size() == 0 && Queue{}.first() == 0 && Queue{}.end() == 0 && !Queue{}.holds(0));
static_assert(Queue{}.chunk_count() == 0);

// A queue stays in its place, so one name reaches its chunks.
static_assert(!std::is_copy_constructible_v<Queue> && !std::is_copy_assignable_v<Queue>);
static_assert(!std::is_move_constructible_v<Queue> && !std::is_move_assignable_v<Queue>);

// The rows of a chunk are a power of two.  A column copies by its bytes and
// starts with no throw.
struct NoDefault final {
    int value;
    explicit NoDefault(int from) noexcept : value{from} {}
};
template <std::size_t N, class... Ts>
concept HasChunkQueue = requires { typename ChunkQueue<N, Ts...>; };
static_assert(HasChunkQueue<1, int> && HasChunkQueue<1024, std::uint64_t, std::uint64_t, std::uint32_t>);
static_assert(!HasChunkQueue<0, int> && !HasChunkQueue<12, int>);
static_assert(!HasChunkQueue<8>);
static_assert(!HasChunkQueue<8, int const> && !HasChunkQueue<8, int&> && !HasChunkQueue<8, int[2]>);
static_assert(!HasChunkQueue<8, NoDefault> && !HasChunkQueue<8, int, Box<int>>);

// The writers take a queue that is not const and the allocation capability.
template <class Target, class Capability>
concept TakesRow = requires(Target& queue, Capability capability) {
    queue.append(capability, std::uint64_t{1}, std::uint32_t{2});
    queue.append_chunk(capability);
};
static_assert(TakesRow<Queue, ::foundation::effects::Alloc>);
static_assert(!TakesRow<Queue, ::foundation::effects::IO> && !TakesRow<Queue const, ::foundation::effects::Alloc>);
template <class Target>
concept WritesRows = requires(Target& queue) { queue.template write<1>(std::uint64_t{0}, std::uint32_t{2}); };
template <class Target>
concept DropsRows = requires(Target& queue) { queue.drop_before(std::uint64_t{0}); };
template <class Target>
concept ClearsRows = requires(Target& queue) { queue.clear(); };
template <class Target, class Capability>
concept TakesFront =
    requires(Target queue, Capability capability) { static_cast<Target&&>(queue).take_front(capability, 0u); };
static_assert(WritesRows<Queue> && DropsRows<Queue> && ClearsRows<Queue>);
static_assert(!WritesRows<Queue const> && !DropsRows<Queue const> && !ClearsRows<Queue const>);

// Only a named queue that is not const gives its front, with the allocation
// capability.  The rows of a temporary queue would end with the statement.
static_assert(TakesFront<Queue&, ::foundation::effects::Alloc> && !TakesFront<Queue&, ::foundation::effects::IO>);
static_assert(!TakesFront<Queue const&, ::foundation::effects::Alloc>);
static_assert(!TakesFront<Queue&&, ::foundation::effects::Alloc>);

// A read gives a value, and it names a column of the queue.
static_assert(NamesChunkColumn<0, int, int> && NamesChunkColumn<1, int, int> && !NamesChunkColumn<2, int, int>);
static_assert(std::is_same_v<decltype(static_cast<Queue const*>(nullptr)->read<1>(std::uint64_t{0})), std::uint32_t>);

// A hint reads the queue alone, and it names a column of the queue.
template <class Target, std::size_t I>
concept HintsRow = requires(Target& queue) { queue.template prefetch_row<I, PrefetchAccess::read>(std::uint64_t{0}); };
static_assert(HintsRow<Queue const, 0> && HintsRow<Queue const, 1> && !HintsRow<Queue const, 2>);

// The test of two rows reads two elements of the column with no throw.
inline constexpr auto is_equal_pair = [](std::uint32_t left, std::uint32_t right) noexcept { return left == right; };
inline constexpr auto throws_at_pair = [](std::uint32_t left, std::uint32_t right) { return left == right; };
static_assert(MatchesChunkRows<decltype(is_equal_pair), std::uint32_t>);
static_assert(!MatchesChunkRows<decltype(throws_at_pair), std::uint32_t>);
static_assert(!MatchesChunkRows<decltype(is_equal_pair), Box<int>>);

}  // namespace detail::chunk_queue_checks

}  // namespace foundation::core
