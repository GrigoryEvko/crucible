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

// A block whose round up to the alignment wraps is no constant expression: the abort
// is not constexpr.
inline constexpr std::size_t max_size = ~std::size_t{0};
template <std::size_t Bytes, std::size_t Alignment>
concept has_constant_block_size =
    requires { typename std::integral_constant<std::size_t, aligned_block_bytes(Bytes, Alignment)>; };
static_assert(has_constant_block_size<max_size - 63, 64> && !has_constant_block_size<max_size - 62, 64>,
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

// A frame door of the base gets the run of a block with the key of a frame, and only of
// a block that it can write.  The bytes of an UnwrittenBytes hold no value, so it gives
// no run.  A block lends its run to no free frame door.
template <class Key, class Held>
concept gives_frame_run = requires(Key const& key, Held&& block) {
    { frame_run_(key, static_cast<Held&&>(block)) } noexcept -> std::same_as<::foundation::core::View<std::uint8_t>>;
};
using ::foundation::core::detail::FrameKey;
static_assert(gives_frame_run<FrameKey, Block&> && !gives_frame_run<int, Block&>);
static_assert(!gives_frame_run<FrameKey, Block const&> && !gives_frame_run<FrameKey, Block>);
static_assert(!gives_frame_run<FrameKey, Unwritten&>);
template <class Held>
concept lends_frame_run =
    requires(FrameKey const& key, Held& block, ::foundation::core::detail::FrameRunTaker<std::uint8_t> lend) {
        lend_frame_run_(key, block, lend);
    };
static_assert(lends_frame_run<::foundation::core::HeapArray<std::uint8_t>> && !lends_frame_run<Block>);
static_assert(!::foundation::core::LendsFrameRun<Block>);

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
using BlockState = ::foundation::core::detail::owner::AlignedBytesState<64, ::foundation::core::Alloc>;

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

// 3. The state names the facts of its storage and has no release of its own.  The
//    core gives the storage to heap_release_storage_ of foundation/core/Heap.h, which
//    takes a block from each thread.  That door has no parameter that names a thread.
static_assert(::foundation::core::NamesItsFacts<BlockState> && !::foundation::core::ReleasesItself<BlockState>);

// The bytes that the give of a block of Bytes bytes names.
template <std::size_t Align, std::size_t Bytes>
inline constexpr ::foundation::core::ByteCount given_bytes =
    ::foundation::core::detail::owner::AlignedBytesState<Align, ::foundation::core::Alloc>::facts::bytes_of(
        ::foundation::core::ElementCount{Bytes});

// The bytes of the give are the bytes of the layout of the allocation, for
// a count at a step of the alignment, one byte past it and one byte below it.
template <std::size_t Align, std::size_t Bytes>
inline constexpr bool releases_the_bytes_of_its_layout =
    given_bytes<Align, Bytes>
    == ::foundation::alloc::Layout::of_slots(::foundation::alloc::BlockBytes<Align>::template constant<Bytes>())
           .bytes();
static_assert(releases_the_bytes_of_its_layout<1, 1> && releases_the_bytes_of_its_layout<16, 15>);
static_assert(releases_the_bytes_of_its_layout<64, 64> && releases_the_bytes_of_its_layout<64, 65>);
static_assert(releases_the_bytes_of_its_layout<4096, 4095> && releases_the_bytes_of_its_layout<2097152, 2097153>);

// A block takes no byte past its bytes rounded up to the alignment, at each
// alignment: a block of 2 MiB is a slot of the allocator, and not a span.
template <std::size_t Align, std::size_t Bytes>
inline constexpr std::size_t storage_of_a_block = given_bytes<Align, Bytes>.raw();
static_assert(storage_of_a_block<1, 100> == 100 && storage_of_a_block<64, 100> == 128);
static_assert(storage_of_a_block<4096, 4096> == 4096 && storage_of_a_block<2097152, 2097152> == 2097152);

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

// The emptied niche of foundation/core/Owner.h.  The state states that the
// emptied state, and only it, holds no storage, because each mint takes
// storage from the allocation door.  So an Option of a block takes the
// emptied form, and it holds the block alone, with no tag and no lend count,
// at each alignment.  A block has no public default constructor, so an empty
// block comes only from a move.
// The storage is a local of the evaluation, because the build keeps each test
// of a global address for null (-fno-delete-null-pointer-checks), and such a
// test is no constant expression.
consteval bool states_its_emptied_state() {
    std::uint8_t stored = 0;
    BlockState const held{&stored, 1};
    return BlockState::is_emptied(BlockState{}) && BlockState::is_emptied(BlockState::emptied(held))
        && !BlockState::is_emptied(held);
}
static_assert(states_its_emptied_state());
static_assert(core::detail::option_form_of<Block> == core::detail::OptionForm::emptied);
static_assert(core::detail::option_form_of<Unwritten> == core::detail::OptionForm::emptied);
static_assert(!std::is_default_constructible_v<Block> && !std::is_default_constructible_v<Unwritten>);
static_assert(sizeof(core::Option<AlignedBytes<1>>) == 16 && sizeof(core::Option<Block>) == 16);
static_assert(sizeof(core::Option<AlignedBytes<4096>>) == 16 && sizeof(core::Option<Unwritten>) == 16);
static_assert(sizeof(core::Option<AlignedBytes<core::kHugePageBytes.raw()>>) == 16);

// An owner with no statement of its state keeps the owning form, with its tag
// and its lend count.
static_assert(core::detail::option_form_of<core::HeapArray<std::uint8_t>> == core::detail::OptionForm::owning);
static_assert(sizeof(core::Option<core::HeapArray<std::uint8_t>>) > sizeof(core::HeapArray<std::uint8_t>));

// The compiler has no trait of trivial relocation: GCC 16 implements no
// P2786.  So the check proves that an Option of a block is its block and
// nothing more.  The Option has the size and the alignment of the block, so
// it holds no byte beside the block.  The walks of foundation/core/Owner.h
// read the parts of the Option, and its move, its end and its assignment run
// no code of a caller, as those of the block run none.  Its two moves do not
// throw, and it copies and ends as the block does.  A relocation of the bytes
// of the Option is then a relocation of the bytes of the block, so the Option
// relocates exactly when its block does.
template <class Held>
[[nodiscard]] consteval bool option_is_its_owner() {
    using HeldOption = core::Option<Held>;
    return sizeof(HeldOption) == sizeof(Held) && alignof(HeldOption) == alignof(Held)
        && !core::MoveRunsCode<HeldOption> && !core::EndRunsCode<HeldOption> && !core::AssignRunsCode<HeldOption>
        && std::is_nothrow_move_constructible_v<HeldOption> && std::is_nothrow_move_assignable_v<HeldOption>
        && std::is_copy_constructible_v<HeldOption> == std::is_copy_constructible_v<Held>
        && std::is_trivially_destructible_v<HeldOption> == std::is_trivially_destructible_v<Held>;
}
static_assert(option_is_its_owner<Block>() && option_is_its_owner<Unwritten>());
static_assert(option_is_its_owner<AlignedBytes<core::kHugePageBytes.raw()>>());
static_assert(!option_is_its_owner<core::HeapArray<std::uint8_t>>());

// A constant evaluation builds an empty Option of each block, takes from it
// and ends it, so a class with an empty Option of a block is a literal type.
consteval bool empty_option_lives_in_a_constant_evaluation() {
    core::Option<Block> held{};
    core::Option<Block> const taken = held.take();
    core::Option<Unwritten> const unwritten{};
    return held.is_none() && taken.is_none() && unwritten.is_none();
}
static_assert(empty_option_lives_in_a_constant_evaluation());

// An owner of a block of a run-time alignment has the words of the block and one
// more.  It moves and does not copy.  It takes a block at its least alignment or at
// a larger one, and no block at a smaller one.
using AnyBlock = AnyAlignedBytes<256>;
static_assert(sizeof(AnyBlock) == sizeof(Block) + sizeof(std::size_t) && AnyBlock::alignment() == 256);
static_assert(std::is_nothrow_default_constructible_v<AnyBlock> && std::is_nothrow_move_constructible_v<AnyBlock>
              && std::is_nothrow_move_assignable_v<AnyBlock> && !std::is_copy_constructible_v<AnyBlock>);
static_assert(std::is_nothrow_constructible_v<AnyBlock, AlignedBytes<256>>
              && std::is_nothrow_constructible_v<AnyBlock, AlignedBytes<core::kHugePageBytes.raw()>>
              && !std::is_constructible_v<AnyBlock, AlignedBytes<64>>);
static_assert(::foundation::transfer::Sendable<AnyBlock>);

// The give of the owner names the bytes that the give of the taken block names, also
// for a count that rounds up at the large alignment alone.  A give with the least
// alignment and the count of the mint would name 3 MiB for a block of 4 MiB.
using AnyBlockState = ::foundation::core::detail::owner::RoundedBytesState<256>;
template <std::size_t Align, std::size_t Bytes>
inline constexpr ::foundation::core::ByteCount given_bytes_of_any =
    AnyBlockState::facts::bytes_of(::foundation::core::ElementCount{given_bytes<Align, Bytes>.raw()});
static_assert(given_bytes_of_any<256, 1000> == given_bytes<256, 1000>);
static_assert(given_bytes_of_any<2097152, 3145728> == given_bytes<2097152, 3145728>
              && given_bytes<256, 3145728> != given_bytes<2097152, 3145728>);
static_assert(::foundation::core::NamesItsFacts<AnyBlockState> && !::foundation::core::ReleasesItself<AnyBlockState>);

// It gives its run to a frame door of the base, with the key of a frame, and it is no
// owner of the free frame door.
static_assert(gives_frame_run<FrameKey, AnyBlock&> && !::foundation::core::LendsFrameRun<AnyBlock>);

}  // namespace detail::aligned_bytes_self_test

}  // namespace foundation
