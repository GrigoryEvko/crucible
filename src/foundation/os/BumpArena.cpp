// The cold bodies of the core of the arenas of the Ref family
// (foundation/core/BumpArena.h).
//
// The file is in the door layer, because a new block calls the poison door of
// foundation/os/Poison.h.  The blocks come from the storage door of
// foundation/core/Storage.h, so the file calls no function of the C library.

#include <foundation/core/BumpArena.h>

#include <foundation/core/Report.h>
#include <foundation/core/Storage.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

namespace {

// value << shift, or the largest size_t when the result does not fit.
[[nodiscard]] constexpr std::size_t saturating_shift_(std::size_t value, std::uint32_t shift) noexcept {
    if (shift >= 64u || value > (~std::size_t{0} >> shift)) {
        return ~std::size_t{0};
    }
    return value << shift;
}

}  // namespace

namespace detail {

#if defined(__SANITIZE_ADDRESS__)
void bump_unpoison_(void const* first, std::size_t count) noexcept { ::foundation::os::unpoison_bytes(first, count); }
#endif

void refuse_arena_array_(std::size_t count, std::size_t element_bytes) noexcept {
    fatal("an array of {} elements of {} bytes in an arena is longer than the largest View", count, element_bytes);
}

void refuse_arena_address_(std::size_t alignment) noexcept {
    fatal("the next address of an arena does not fit in the address space at the alignment {}", alignment);
}

void BumpArenaCore::add_kept_entries_(PlaceRight<Alloc> right, ElementCount count) noexcept {
    for (std::size_t added = 0; added < count.raw(); ++added) {
        void* const storage = bump_(right, sizeof(KeptEntry), alignof(KeptEntry));
        kept_ = ::new(storage) KeptEntry{.next = kept_};
    }
}

// No publisher fills a slot of an arena at its end, so each slot is empty or filled for good.
// The release of a share can end a shared arena.  An object of that arena holds no slot, so the
// end does not come back here with a list.
void BumpArenaCore::release_kept_(KeptEntry const* entry) noexcept {
    for (; entry != nullptr; entry = entry->next) {
        KeptBase* const base = entry->word->load_acquire().base;
        if (base != nullptr) entry->release(*base);
    }
}

// The bytes of a block that the bump did not give out are poisoned, and the give makes
// each block addressable first.  The list of the slots stands in the blocks, so its shares go
// back first.  Complexity: O(max_blocks), and linear in the slots that own a share.
BumpArenaCore::~BumpArenaCore() {
    if (kept_ != nullptr) release_kept_(kept_);
    OwnerBlocks::give_blocks(state_);
}

void* BumpArenaCore::bump_slow_(PlaceRight<Alloc> right, std::size_t bytes, std::size_t alignment) noexcept {
    // The block holds the bytes at each address that the alignment can give.
    std::size_t const needed =
        checked_add(bytes, alignment).expect("the bytes of a request below the largest View fit in size_t");
    enter_block_(hand_on_(right), cur_block_ == nullptr ? 0u : state_.current + 1, needed);

    std::uintptr_t const base = __builtin_bit_cast(std::uintptr_t, cur_block_);
    std::uintptr_t const aligned_address = detail::arena_aligned_(base, alignment);
    std::size_t const aligned = aligned_address - base;
    std::byte* const storage = cur_block_ + aligned;
    offset_ = aligned + bytes;
    ::foundation::os::unpoison_bytes(storage, bytes);
    return storage;
}

// Block k holds at least block_size << k bytes, which bounds the count of
// blocks.  A size that saturated is no count of a layout, so it ends the process.  A
// new block is poisoned, so each of its bytes that the bump did not give out is not
// addressable.  Complexity: O(max_blocks).
void BumpArenaCore::enter_block_(PlaceRight<Alloc> right, std::uint32_t first_index, std::size_t needed) noexcept {
    using Facts = still_owner::BumpArenaState::facts;
    std::uint32_t index = first_index;
    while (index < state_.count && state_.bytes[index] < needed) {
        ++index;
    }
    if (index == state_.count) {
        if (index >= max_blocks) [[unlikely]] {
            fatal("an arena needs more than its {} blocks: each block doubles, so the size saturated", max_blocks);
        }
        std::size_t const standard = saturating_shift_(block_size_, index);
        std::size_t const wanted = needed > standard ? needed : standard;
        state_.blocks[index] = take_storage_<Facts>(
            right, Facts::count::check(wanted).expect(
                       "a block of an arena is a layout: its bytes are above zero and fit the largest object"));
        count_block_(wanted);
    }
    make_current_(index);
}

Result<Unit, ::foundation::alloc::AllocError> BumpArenaCore::try_take_block_(PlaceRight<Alloc> right) noexcept {
    using Facts = still_owner::BumpArenaState::facts;
    if (state_.count != 0) return Unit{};
    CRUCIBLE_LET_ELSE(bytes, Facts::count::check(block_size_), err(::foundation::alloc::AllocError::layout_too_large));
    CRUCIBLE_TRY(storage, try_take_storage_<Facts>(right, bytes));
    state_.blocks[0] = storage;
    count_block_(block_size_);
    make_current_(0);
    return Unit{};
}

Result<Unit, ::foundation::alloc::AllocError> BumpArenaCore::try_take_block_(PlaceRight<Alloc> right, Block block,
                                                                             ByteCount filled_now) noexcept {
    using Facts = still_owner::BumpArenaState::facts;
    if (state_.count != 0) return Unit{};
    CRUCIBLE_LET_ELSE(bytes, Facts::count::check(block_size_), err(::foundation::alloc::AllocError::layout_too_large));
    CRUCIBLE_TRY(storage, try_take_huge_storage_<Facts>(right, block, bytes, filled_now));
    state_.blocks[0] = storage;
    count_block_(block_size_);
    make_current_(0);
    return Unit{};
}

void BumpArenaCore::count_block_(std::size_t bytes) noexcept {
    state_.bytes[state_.count] = bytes;
    ::foundation::os::poison_bytes(state_.blocks[state_.count], bytes);
    ++state_.count;
    retained_bytes_ += bytes;
}

void BumpArenaCore::make_current_(std::uint32_t index) noexcept {
    state_.current = index;
    cur_block_ = state_.blocks[index];
    offset_ = 0;
    end_offset_ = state_.bytes[index];
}

}  // namespace detail

}  // namespace foundation::core
