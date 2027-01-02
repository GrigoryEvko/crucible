// The compile-time checks of foundation/core/ChunkQueue.h.

#include <foundation/core/ChunkQueue.h>

#include <foundation/alloc/Layout.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::chunk_queue_checks {

using Queue = ChunkQueue<8, std::uint64_t, std::uint32_t>;
using ::foundation::alloc::AllocError;

// A queue holds the directory, which is a pointer and a mask, and two positions.
static_assert(sizeof(Queue) == 4 * sizeof(std::uint64_t));

// The empty queue holds no row, and its first row has the position 0.
static_assert(Queue{}.size() == 0 && Queue{}.first() == 0 && Queue{}.end() == 0 && !Queue{}.holds(0));
static_assert(Queue{}.chunk_count() == 0);

// The bytes of some queues that share a count of rows hold each division of the rows: all rows in
// one queue and one row in each other one, and equal parts.  They hold empty queues too.  For
// long queues they stay near the bytes of one queue with all rows.
template <class Shared>
[[nodiscard]] consteval bool holds_each_division(std::size_t rows, std::size_t queues) {
    ElementCount const one{std::size_t{1}};
    std::size_t const shared = Shared::most_shared_heap_bytes(ElementCount{rows}, ElementCount{queues}).raw();
    std::size_t const long_one = Shared::most_heap_bytes(ElementCount{rows - (queues - 1)}).raw();
    std::size_t const short_ones = (queues - 1) * Shared::most_heap_bytes(one).raw();
    std::size_t const equal_ones = queues * Shared::most_heap_bytes(ElementCount{rows / queues}).raw();
    return shared >= long_one + short_ones && shared >= equal_ones;
}
template <class Shared>
[[nodiscard]] consteval bool holds_each_count_of_rows() {
    for (std::size_t const queues : {1uz, 2uz, 5uz, 66uz}) {
        for (std::size_t rows = queues; rows < 20000; rows += 1 + rows / 9) {
            if (!holds_each_division<Shared>(rows, queues)) return false;
        }
    }
    return true;
}
static_assert(holds_each_count_of_rows<Queue>());
static_assert(holds_each_count_of_rows<ChunkQueue<1, int>>());
static_assert(holds_each_count_of_rows<ChunkQueue<256, std::uint64_t, std::uint64_t>>());
static_assert(Queue::most_shared_heap_bytes(ElementCount{std::size_t{1} << 20}, ElementCount{std::size_t{66}}).raw()
              < 2 * Queue::most_heap_bytes(ElementCount{std::size_t{1} << 20}).raw());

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

// The try forms take the queue and the capability of the plain ones.  Only a named queue that is
// not const gives the blocks of a cut, because they cut it later.  The blocks move and do not
// copy, a cut consumes them, and no queue takes them, so no cut meets the blocks of another
// queue.
template <class Target, class Capability>
concept TriesRow = requires(Target& queue, Capability capability) {
    { queue.try_append(capability, std::uint64_t{1}, std::uint32_t{2}) } -> std::same_as<Result<Unit, AllocError>>;
    { queue.try_append_chunk(capability) } -> std::same_as<Result<Unit, AllocError>>;
};
template <class Target, class Capability>
concept TriesFrontBlocks = requires(Target queue, Capability capability) {
    {
        static_cast<Target&&>(queue).try_take_front_blocks(capability, 0u)
    } -> std::same_as<Result<Queue::FrontBlocks, AllocError>>;
};
template <class Blocks>
concept Cuts = requires(Blocks blocks) {
    { static_cast<Blocks&&>(blocks).cut() } -> std::same_as<Queue>;
};
static_assert(TriesRow<Queue, ::foundation::effects::Alloc> && !TriesRow<Queue, ::foundation::effects::IO>);
static_assert(!TriesRow<Queue const, ::foundation::effects::Alloc>);
static_assert(TriesFrontBlocks<Queue&, ::foundation::effects::Alloc>);
static_assert(!TriesFrontBlocks<Queue&, ::foundation::effects::IO>);
static_assert(!TriesFrontBlocks<Queue const&, ::foundation::effects::Alloc>);
static_assert(!TriesFrontBlocks<Queue&&, ::foundation::effects::Alloc>);
static_assert(Cuts<Queue::FrontBlocks> && !Cuts<Queue::FrontBlocks&> && !Cuts<Queue::FrontBlocks const&>);
static_assert(std::is_nothrow_move_constructible_v<Queue::FrontBlocks>);
static_assert(!std::is_copy_constructible_v<Queue::FrontBlocks>);
static_assert(!std::is_default_constructible_v<Queue::FrontBlocks>);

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
