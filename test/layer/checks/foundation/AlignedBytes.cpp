// The compile-time checks of foundation/AlignedBytes.h.

#include <foundation/AlignedBytes.h>

#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation {

namespace detail::aligned_bytes_self_test {

// The arithmetic of an aligned allocation: a prefix and the elements, rounded
// up to the alignment.
static_assert(aligned_allocation_bytes<64>(16, 16, 8) == 192, "16 prefix bytes and 16 slots of 8 bytes round to 192");
static_assert(aligned_allocation_bytes<16>(0, 0, 8) == 0);
static_assert(aligned_allocation_bytes<16>(0, 3, 4) == 16);

// A size that wraps is not a constant expression: the abort is not constexpr.
template <std::size_t Prefix, std::size_t Count, std::size_t ElementBytes>
concept has_constant_size = requires {
    typename std::integral_constant<std::size_t, aligned_allocation_bytes<64>(Prefix, Count, ElementBytes)>;
};
inline constexpr std::size_t max_size = ~std::size_t{0};
static_assert(has_constant_size<0, 1, 8>);
static_assert(!has_constant_size<0, (std::size_t{1} << 62), 8>, "count * element bytes wraps");
static_assert(!has_constant_size<17, (std::size_t{1} << 60) - 1, 16>, "prefix + element bytes wraps");
static_assert(!has_constant_size<0, max_size, 1>, "the round up to the alignment wraps");

// The block of the checks below, at the alignment of a cache line.
using Block = AlignedBytes<64>;
using Unwritten = UnwrittenBytes<64>;

// An AlignedBytes holds its storage and its count, and its type gives its
// alignment.  It is move-only, and only the allocation capability passes the
// gate of its mint.  An alignment that is no power of two, and an alignment
// that holds no byte of a layout, name no block.
static_assert(sizeof(Block) == 2 * sizeof(std::size_t));
static_assert(Block::alignment() == 64 && Unwritten::alignment() == 64);
static_assert(!std::is_copy_constructible_v<Block> && !std::is_copy_assignable_v<Block>);
static_assert(std::is_nothrow_move_constructible_v<Block> && std::is_nothrow_move_assignable_v<Block>);
static_assert(BlockAlignment<1> && BlockAlignment<4096> && !BlockAlignment<0> && !BlockAlignment<24>);
static_assert(!BlockAlignment<::foundation::alloc::kMaxBlockBytes>);
static_assert(CanMintAlignedBytes<::foundation::core::Alloc>);
static_assert(!CanMintAlignedBytes<int>, "a tag other than the allocation capability fails the gate");
static_assert(aligned_block_bytes(1000, 256) == 1024 && aligned_block_bytes(1024, 256) == 1024);
static_assert(aligned_block_bytes(3, 8) == 8);

// The storage of a block holds alignment - 1 bytes past the block, so the
// first address at the alignment in it starts the block.
// The largest block that rounds up with no wrap leaves room for the
// alignment - 1 bytes, so the sum does not wrap, and a block that wraps in
// the round up is no constant expression.
static_assert(stored_block_bytes(1000, 256) == 1024 + 255 && stored_block_bytes(3, 1) == 3);
static_assert(stored_block_bytes(max_size - 63, 64) == max_size);
template <std::size_t Bytes, std::size_t Alignment>
concept has_constant_stored_size =
    requires { typename std::integral_constant<std::size_t, stored_block_bytes(Bytes, Alignment)>; };
static_assert(has_constant_stored_size<64, 64> && !has_constant_stored_size<max_size - 62, 64>,
              "the round up to the alignment wraps");

// An UnwrittenBytes has the fields of an AlignedBytes and moves in the same
// way, but it gives no view, and a door that writes its bytes takes an
// rvalue.
template <class Held>
concept lends_view = requires(Held& block) { block.view(); };
template <class Held>
concept fills_named = requires(Held& block) { block.fill(std::uint8_t{0}); };
template <class Held>
concept fills_moved = requires(Held& block) {
    { static_cast<Held&&>(block).fill(std::uint8_t{0}) } -> std::same_as<AlignedBytes<Held::alignment()>>;
};
static_assert(sizeof(Unwritten) == sizeof(Block));

// The reasons of the mark sendable{} of AlignedBytes and UnwrittenBytes.  If
// one of them fails, the mark is wrong, and the fix is the type.
//
// 1. Each block is move-only.  So its bytes have one owner, and a move hands
//    them to the receiver.
static_assert(!std::is_copy_constructible_v<Block> && !std::is_copy_assignable_v<Block>
              && std::is_nothrow_move_constructible_v<Block>);
static_assert(!std::is_copy_constructible_v<Unwritten> && !std::is_copy_assignable_v<Unwritten>
              && std::is_nothrow_move_constructible_v<Unwritten>);

// 2. A block holds its state and nothing else: the first byte of the storage
//    and the count.  So it holds no thread brand and no borrow, and its one
//    pointer is the storage that it owns.
using BlockState = ::foundation::core::detail::owner::AlignedBytesState<64>;

// The reflection of a type with no alias, through a template parameter.
template <class T>
inline constexpr std::meta::info plain_type = ^^T;

// The members of the state, public, as a constant array, so the loop reads no
// container.
template <std::meta::info Type>
inline constexpr std::meta::info state_members_ = std::meta::reflect_constant_array(
    std::meta::nonstatic_data_members_of(Type, std::meta::access_context::unprivileged()));

[[nodiscard]] consteval bool holds_only_its_storage() {
    std::size_t index = 0;
    for (std::meta::info const member : [:state_members_<^^BlockState>:]) {
        std::meta::info const expected = index == 0 ? plain_type<std::uint8_t*> : plain_type<std::size_t>;
        if (index >= 2 || std::meta::dealias(std::meta::type_of(member)) != expected) return false;
        ++index;
    }
    return index == 2;
}
static_assert(holds_only_its_storage());
static_assert(sizeof(Block) == sizeof(BlockState) && sizeof(Unwritten) == sizeof(BlockState));
static_assert(std::is_base_of_v<::foundation::core::OwnerCore<BlockState, Block>, Block>
              && std::is_base_of_v<::foundation::core::OwnerCore<BlockState, Unwritten>, Unwritten>);

// 3. The release takes only the state, and it gives the storage to
//    heap_release_ of foundation/core/Heap.h, the free of the C library,
//    which takes a block from each thread.  No parameter names a thread.
static_assert(std::is_same_v<decltype(&BlockState::release), void (*)(BlockState const&) noexcept>);
static_assert(std::is_same_v<decltype(&::foundation::core::detail::heap_release_),
                             void (*)(void*, ::foundation::alloc::Layout) noexcept>);

// The mark gives the two blocks and an Option of a block Send, as the
// statement by_arguments gives a HeapArray of the same bytes.
static_assert(::foundation::transfer::Sendable<Block> && ::foundation::transfer::Sendable<Unwritten>);
static_assert(::foundation::transfer::Sendable<::foundation::core::Option<Unwritten>>);
static_assert(::foundation::transfer::Sendable<::foundation::core::HeapArray<std::uint8_t>>);
static_assert(!std::is_copy_constructible_v<Unwritten> && !std::is_copy_assignable_v<Unwritten>);
static_assert(std::is_nothrow_move_constructible_v<Unwritten>);
static_assert(!lends_view<Unwritten> && !lends_view<Unwritten const> && lends_view<Block>);
static_assert(!fills_named<Unwritten> && fills_moved<Unwritten>);

// The lease of a write is a local of the door, so the door refuses a writer
// that can store a borrow outside the call, such as a writer with a reference
// to an Option of a View, and admits the same writer with a reference to a
// count (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Kept>
struct WritesAndKeeps final {
    Kept& kept;
    void operator()(core::WriteLease<std::uint8_t>& lease) const noexcept { static_cast<void>(lease.remaining()); }
};
template <class Writer>
concept writes_moved = requires(Unwritten& block, Writer writer) {
    { static_cast<Unwritten&&>(block).write(writer) } -> std::same_as<Block>;
};
static_assert(!writes_moved<WritesAndKeeps<core::Option<core::View<int const>>>>);
static_assert(writes_moved<WritesAndKeeps<int>>);

// A constant evaluation builds an empty block and destroys it, so a class
// with an empty block member is a literal type.
consteval bool empty_block_lives_in_a_constant_evaluation() {
    Block block{};
    block.reset();
    [[maybe_unused]] Unwritten const unwritten{};
    return true;
}
static_assert(empty_block_lives_in_a_constant_evaluation());

}  // namespace detail::aligned_bytes_self_test

}  // namespace foundation
