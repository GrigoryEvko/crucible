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
static_assert(huge_page_bytes == std::size_t{1} << 21);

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

// An AlignedBytes holds its first byte, its count and its alignment.  It is
// move-only, and only the allocation capability passes the gate of its mint.
static_assert(sizeof(AlignedBytes) == 3 * sizeof(std::size_t));
static_assert(!std::is_copy_constructible_v<AlignedBytes> && !std::is_copy_assignable_v<AlignedBytes>);
static_assert(std::is_nothrow_move_constructible_v<AlignedBytes> && std::is_nothrow_move_assignable_v<AlignedBytes>);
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
template <class Block>
concept lends_view = requires(Block& block) { block.view(); };
template <class Block>
concept fills_named = requires(Block& block) { block.fill(std::uint8_t{0}); };
template <class Block>
concept fills_moved = requires(Block& block) {
    { static_cast<Block&&>(block).fill(std::uint8_t{0}) } -> std::same_as<AlignedBytes>;
};
static_assert(sizeof(UnwrittenBytes) == sizeof(AlignedBytes));

// The reasons of the mark sendable{} of AlignedBytes and UnwrittenBytes.  If
// one of them fails, the mark is wrong, and the fix is the type.
//
// 1. Each block is move-only.  So its bytes have one owner, and a move hands
//    them to the receiver.
static_assert(!std::is_copy_constructible_v<AlignedBytes> && !std::is_copy_assignable_v<AlignedBytes>
              && std::is_nothrow_move_constructible_v<AlignedBytes>);
static_assert(!std::is_copy_constructible_v<UnwrittenBytes> && !std::is_copy_assignable_v<UnwrittenBytes>
              && std::is_nothrow_move_constructible_v<UnwrittenBytes>);

// 2. A block holds its state and nothing else: the first byte of the storage,
//    the count and the alignment.  So it holds no thread brand and no borrow,
//    and its one pointer is the storage that it owns.
using BlockState = ::foundation::core::detail::owner::AlignedBytesState;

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
        if (index >= 3 || std::meta::dealias(std::meta::type_of(member)) != expected) return false;
        ++index;
    }
    return index == 3;
}
static_assert(holds_only_its_storage());
static_assert(sizeof(AlignedBytes) == sizeof(BlockState) && sizeof(UnwrittenBytes) == sizeof(BlockState));
static_assert(std::is_base_of_v<::foundation::core::OwnerCore<BlockState, AlignedBytes>, AlignedBytes>
              && std::is_base_of_v<::foundation::core::OwnerCore<BlockState, UnwrittenBytes>, UnwrittenBytes>);

// 3. The release takes only the state, and it gives the storage to
//    heap_release_ of foundation/core/Heap.h, the free of the C library,
//    which takes a block from each thread.  No parameter names a thread.
static_assert(std::is_same_v<decltype(&BlockState::release), void (*)(BlockState const&) noexcept>);
static_assert(std::is_same_v<decltype(&::foundation::core::detail::heap_release_),
                             void (*)(void*, ::foundation::alloc::Layout) noexcept>);

// The mark gives the two blocks and an Option of a block Send, as the
// statement by_arguments gives a HeapArray of the same bytes.
static_assert(::foundation::transfer::Sendable<AlignedBytes> && ::foundation::transfer::Sendable<UnwrittenBytes>);
static_assert(::foundation::transfer::Sendable<::foundation::core::Option<UnwrittenBytes>>);
static_assert(::foundation::transfer::Sendable<::foundation::core::HeapArray<std::uint8_t>>);
static_assert(!std::is_copy_constructible_v<UnwrittenBytes> && !std::is_copy_assignable_v<UnwrittenBytes>);
static_assert(std::is_nothrow_move_constructible_v<UnwrittenBytes>);
static_assert(!lends_view<UnwrittenBytes> && !lends_view<UnwrittenBytes const> && lends_view<AlignedBytes>);
static_assert(!fills_named<UnwrittenBytes> && fills_moved<UnwrittenBytes>);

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
concept writes_moved = requires(UnwrittenBytes& block, Writer writer) {
    { static_cast<UnwrittenBytes&&>(block).write(writer) } -> std::same_as<AlignedBytes>;
};
static_assert(!writes_moved<WritesAndKeeps<core::Option<core::View<int const>>>>);
static_assert(writes_moved<WritesAndKeeps<int>>);

// A constant evaluation builds an empty block and destroys it, so a class
// with an empty block member is a literal type.
consteval bool empty_block_lives_in_a_constant_evaluation() {
    AlignedBytes block{};
    block.reset();
    [[maybe_unused]] UnwrittenBytes const unwritten{};
    return true;
}
static_assert(empty_block_lives_in_a_constant_evaluation());

}  // namespace detail::aligned_bytes_self_test

}  // namespace foundation
