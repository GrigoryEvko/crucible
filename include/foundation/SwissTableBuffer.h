#pragma once

// One allocation carries both arrays of an open-addressing table: the control
// bytes first, the slots after them.  Growing means allocating a second buffer
// and assigning over the first, whose destructor frees it.
//
// The slot type must be an implicit-lifetime type throughout, because the
// slots begin their lifetime over the allocated bytes.  A proof type, or a
// class that holds one, cannot start its lifetime that way, so it cannot be a
// slot.  A new buffer holds the empty marker in each control byte and zero
// bytes in each slot before ctrl() and slots() lend them, so a table reads
// each slot as empty, and no read gives the bytes of an earlier owner of the
// storage.  Zero bytes are a value of the slot type (ZeroBytesAreASlot).

#include <foundation/AlignedBytes.h>
#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Storage.h>
#include <foundation/reflect/ZeroImage.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <type_traits>
#include <utility>

namespace foundation {

// A table groups its control bytes sixteen at a time, and the slot array
// starts `capacity` bytes into the allocation, so a capacity that is a
// multiple of sixteen aligns the slots for any type of alignment sixteen or
// less.
inline constexpr std::size_t swiss_table_group_width = 16;
inline constexpr std::size_t swiss_table_max_capacity = std::size_t{1} << 30;

// The control byte of an empty slot: 0x80, the one control byte with bit 7
// set.  A full slot holds a tag of 7 bits, so a control byte of 0 names a full
// slot, and a new buffer fills each control byte with this marker.
inline constexpr std::int8_t swiss_table_empty_control = std::int8_t{-128};

// True when an object of zero bytes is a value of the slot: each bit pattern is a
// value, or T{} is zero in each scalar part and each closed enumeration names zero.
// A pointer to a member is no slot, because its null value can have other bytes.
template <typename SlotPtr>
concept ZeroBytesAreASlot =
    core::BitValid<SlotPtr>
    || (((std::is_scalar_v<SlotPtr> && !std::is_member_pointer_v<SlotPtr>) || ::foundation::reflect::ZeroImage<SlotPtr>)
        && core::detail::names_zero_throughout_at(^^SlotPtr));

template <typename SlotPtr>
concept SwissTableSlot = alignof(SlotPtr) <= swiss_table_group_width
                      && lifetime::ImplicitLifetimeThroughout<SlotPtr> && ZeroBytesAreASlot<SlotPtr>;

// True for zero, which is the empty table, and for a power of two in
// [group width, max capacity].
[[nodiscard]] constexpr bool is_swiss_table_capacity(std::size_t capacity) noexcept {
    if (capacity == 0) return true;
    return std::has_single_bit(capacity) && capacity >= swiss_table_group_width && capacity <= swiss_table_max_capacity;
}

namespace core::detail::owner {

// The fields of a SwissTableBuffer: the control bytes, which start the allocation, the
// slots in it and the capacity, or nulls and zero when it holds no allocation.  The
// facts give the bytes of the allocation from the capacity, so no field keeps them.
template <typename SlotPtr, StoragePlace Place>
struct SwissTableBufferState {
    using owner_state_mark = OwnerStateMark;

    // The alignment of the allocation: one cache line for the first group of
    // control bytes.
    static constexpr std::size_t alignment = 64;

    // The storage of a table: the control bytes from the start, then the slots.  The
    // take of an allocation and the give at the end of a buffer read these facts (the
    // facts of foundation/core/Storage.h).
    using facts = SharedRuns<Place, alignment, std::int8_t, SlotPtr>;

    std::int8_t* ctrl = nullptr;
    SlotPtr* slots = nullptr;
    std::size_t capacity = 0;

    [[nodiscard]] static constexpr SwissTableBufferState emptied(SwissTableBufferState const& /*state*/) noexcept {
        return SwissTableBufferState{};
    }

    // The block of a SwissTableBuffer (the blocks of an owner of
    // foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(SwissTableBufferState const& state) noexcept {
        return HeldBlock<facts>{state.ctrl, ElementCount{state.capacity}, {state.slots}};
    }
    [[nodiscard]] static constexpr SwissTableBufferState with_block(SwissTableBufferState const& /*state*/,
                                                                    HeldBlock<facts> block) noexcept {
        return SwissTableBufferState{block.first, block.others.at(index<0>()), block.count.raw()};
    }
};

}  // namespace core::detail::owner

// The core of foundation/core/Owner.h gives the moves and the end of a
// buffer.  Place is the type of the token of the allocation, or the word of a member
// that tells when the allocation ends (the place and the owner of a member of
// foundation/core/Storage.h).
template <SwissTableSlot SlotPtr, core::OwnerPlace Place = core::Alloc>
class [[nodiscard]] SwissTableBuffer final
    : public core::OwnerCore<core::detail::owner::SwissTableBufferState<SlotPtr, core::detail::block_place_t<Place>>,
                             SwissTableBuffer<SlotPtr, Place>> {
    using State = core::detail::owner::SwissTableBufferState<SlotPtr, core::detail::block_place_t<Place>>;
    using Core = core::OwnerCore<State, SwissTableBuffer>;

public:
    using ctrl_type = std::int8_t;
    using slot_type = SlotPtr;
    using size_type = std::size_t;

    static constexpr std::string_view wrapper_kind() noexcept { return "structural::SwissTableBuffer"; }

    constexpr SwissTableBuffer() noexcept = default;

    // Takes the storage of a table with the token of its place.  A capacity off the
    // shape misaligns the slots or passes the bound, so the check is an always-on
    // invariant and not a contract clause, which the ignore semantic removes.  A
    // capacity whose bytes fit in no layout ends the process, and so does exhaustion,
    // because this runs where a failed allocation has no recovery.
    [[nodiscard]] static SwissTableBuffer allocate(Place const& allocation, size_type capacity) noexcept {
        using Facts = typename State::facts;
        CRUCIBLE_FATAL_INVARIANT(is_swiss_table_capacity(capacity));
        if (capacity == 0) [[unlikely]]
            return SwissTableBuffer{};
        core::Option<typename Facts::count> rows = Facts::count::check(capacity);
        if (rows.is_none()) [[unlikely]]
            detail::allocation_size_overflow_abort_(capacity, capacity, sizeof(SlotPtr), State::alignment);
        // ctrl() and slots() lend each byte of the allocation, so each control byte
        // holds the empty marker and each other byte holds zero before a View reads it.
        // The storage comes with zero bytes, and a large one comes from fresh pages with
        // no write.  Complexity: O(capacity).
        core::detail::HeldBlock<Facts> const block = core::detail::take_zeroed_storage_<Facts>(
            allocation, std::move(rows).expect("the test above found a count of a layout"));
        ctrl_type* const ctrl = block.first;
        __builtin_memset(ctrl, static_cast<unsigned char>(swiss_table_empty_control), capacity);

        // The allocator creates the control bytes implicitly: an array of a
        // byte type is an implicit-lifetime type.  The slots start their
        // lifetime through the checked start, over the zero bytes, and the
        // state keeps the first slot that it gives.
        slot_type* const slots =
            lifetime::detail::start_over_own_bytes_<slot_type>(block.others.at(core::index<0>()), capacity);

        return SwissTableBuffer{State{ctrl, slots, capacity}};
    }

    SwissTableBuffer(const SwissTableBuffer&) = delete("SwissTableBuffer is move-only");
    SwissTableBuffer& operator=(const SwissTableBuffer&) = delete("SwissTableBuffer is move-only");

    SwissTableBuffer(SwissTableBuffer&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    SwissTableBuffer& operator=(SwissTableBuffer&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    CRUCIBLE_OWNER_OF_A_MEMBER(SwissTableBuffer, SwissTableBuffer<SlotPtr, End>);

    // Gives the allocation back.  The buffer is empty before the release
    // starts.  A buffer with the word WithHolder has no reset(), because it ends with its
    // holder alone.
    void reset() noexcept
        requires(!std::same_as<Place, core::WithHolder>)
    {
        this->reset_();
    }

    // Each array is handed out as a View of `capacity` elements, so a reader
    // holds its bound with its address.  The View borrows this buffer.  The
    // buffer holds `capacity` control bytes and `capacity` slots, or no
    // allocation and a capacity of zero, so each View comes through the key
    // of an owner on the core, with no check.
    [[nodiscard]] core::View<ctrl_type> ctrl() & noexcept {
        return core::View<ctrl_type>{this->run_key_(), this->state_.ctrl, this->state_.capacity};
    }
    [[nodiscard]] core::View<const ctrl_type> ctrl() const& noexcept {
        return core::View<const ctrl_type>{this->run_key_(), this->state_.ctrl, this->state_.capacity};
    }
    void
    ctrl() && = delete("a view of a temporary SwissTableBuffer points into storage that the full expression frees");
    void ctrl() const&& =
        delete("a view of a temporary SwissTableBuffer points into storage that the full expression frees");

    [[nodiscard]] core::View<slot_type> slots() & noexcept {
        return core::View<slot_type>{this->run_key_(), this->state_.slots, this->state_.capacity};
    }
    [[nodiscard]] core::View<const slot_type> slots() const& noexcept {
        return core::View<const slot_type>{this->run_key_(), this->state_.slots, this->state_.capacity};
    }
    void
    slots() && = delete("a view of a temporary SwissTableBuffer points into storage that the full expression frees");
    void slots() const&& =
        delete("a view of a temporary SwissTableBuffer points into storage that the full expression frees");

    [[nodiscard]] size_type capacity() const noexcept { return this->state_.capacity; }
    // The bytes of the allocation, or zero for a buffer with no allocation.
    [[nodiscard]] size_type alloc_bytes() const noexcept {
        return State::facts::bytes_of(core::ElementCount{this->state_.capacity}).raw();
    }
    [[nodiscard]] bool empty() const noexcept { return this->state_.capacity == 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return this->state_.ctrl != nullptr; }

private:
    explicit SwissTableBuffer(State const& state) noexcept : Core{state} {}
};

}  // namespace foundation
