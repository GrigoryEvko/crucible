#pragma once

// Turns a memory plan into one aligned block of bytes plus a table that maps
// each slot to the address of its data and to its device. Slots owned
// elsewhere are registered by the owner and point outside the pool. The
// rest point into it.
//
// The block is a foundation::AlignedBytes from the zeroed mint, so each byte
// reads zero before its first write.  detach() gives it to the caller, so the
// caller can keep the old bytes alive while it builds the replacement. The
// table is one HeapColumns (foundation/core/Columns.h) of three columns, one
// row for each slot: the address, the device and the bytes. The replay reads
// only the address of a slot, so the column of addresses holds one word for
// each slot and a cache line holds eight of them. The device is read at the
// start of a plan or at a check.  The columns have one count, so a read of a
// slot compares the id with the count one time and reads each column of the
// row with no check.  A read gives the copy of an element, and a write puts
// a row, so no borrow of a column leaves a door of the pool.
//
// Column of bytes
//   The bytes of each slot as a View: the window of the pool for a pooled
//   slot, the bytes of an external slot that a scope of external slots of the
//   context registered, or the empty View for an external slot outside such a
//   scope.  The address of a slot is the first byte of its View, or the View is
//   empty: init builds the address from the View, and each registration checks
//   it.  A reader of an input takes the bytes through slot_view, which gives a
//   read-only View of T.  No door of the pool gives a mutable View of a slot:
//   the context lends the outputs of an op through the frame door
//   with_mut_windows of the pool bytes.
//
// The block is memory of the host, so each pooled slot is on the host
// device, also when the plan records a different device for the slot. A
// registered slot keeps the device that its owner states.
//
// One thread builds it and the replay path only reads it once initialisation
// has returned.
//
// Lent pool
//   A body door lends a part of the pool to a body for the time of the call:
//   with_addresses lends the column of addresses, with_output_views of the
//   context lends the bytes of the outputs, and a scope of external slots of the
//   context keeps Views in the column of bytes.  A change through a second name
//   of the pool, such as a static pointer, would end what the body holds, and no
//   type gate sees such a name.  So each body door opens a lend of the pool
//   (foundation/core/LendCount.h), and an init, a destroy, a detach and the end
//   of a lent pool end the process in each build.  The owner thread alone lends
//   the pool.  No read of a slot and no registration reads the count.

#include <crucible/ForegroundCtx.h>
#include <crucible/MerkleDag.h>
#include <crucible/warden/Registry.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/ScopedView.h>
#include <fixy/os/Pages.h>
#include <foundation/AlignedBytes.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Columns.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Paired.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

struct PoolAllocator;

// The grant tag of the AllocClass key of the pinned addresses of a pool.
struct PoolAllocClassGrant final {};

}  // namespace crucible

// The grant of the AllocClass key of this header (the keys of fixy/Bands.h).
// Its member is private, and its friend is PoolAllocator, whose pinned
// addresses point into the one map of the pool.  No object of the class exists.
template <>
struct fixy::AllocClassKeyGrant<crucible::PoolAllocClassGrant> final
    : ::foundation::NoObject<AllocClassKeyGrant<crucible::PoolAllocClassGrant>> {
private:
    friend struct ::crucible::PoolAllocator;

    [[nodiscard]] static constexpr AllocClassKey make_() noexcept { return AllocClassKey{}; }
};

namespace crucible {

// There is no tag for the empty state. The only method that requires it is
// initialisation, which is reached through the object itself.
namespace pool_state {
struct Initialized {};
}  // namespace pool_state

// The columns of the slots of a pool, one row for each slot: the address, the
// device and the bytes.
using PoolSlotColumns = ::fixy::HeapColumns<::fixy::Option<::fixy::RunAddress>, TensorDevice, ::fixy::View<uint8_t>>;

// The address column of a pool, as with_addresses lends it.
using AddressColumn = ::fixy::View<const ::fixy::Option<::fixy::RunAddress>>;

// The body of with_addresses: it takes the column with no throw, its result
// holds no borrow, it reaches no writer of the columns of a pool, and it
// passes the gates of a frame body (FrameGates of foundation/core/DoorGates.h):
// no linear value, and no borrow outside.  A writer of the columns could give
// them new storage while the body holds the column of the old storage.
template <class Body>
concept PoolColumnBody = std::is_nothrow_invocable_v<Body&&, AddressColumn>
                      && (std::is_void_v<std::invoke_result_t<Body&&, AddressColumn>>
                          || ::foundation::core::HoldsNoBorrow<std::invoke_result_t<Body&&, AddressColumn>>)
                      && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, PoolSlotColumns>
                      && ::foundation::core::FrameGates<Body>;

// The planner lays out slot offsets on this boundary, and it is what coalesced
// device access and wide vector loads require.
inline constexpr uint32_t kPoolAlignment = 256;

// The addresses of a pool: the columns of its slots, and the address of its
// first byte, or no address for a pool of no byte.
struct PoolSlots {
    PoolSlotColumns columns{};
    ::fixy::Option<::fixy::RunAddress> base{};
};

// The bytes of a pool with no pooled byte: no byte, and no block.
class[[= ::foundation::core::keeps_storage_in_move{}]] NoPoolBytes final {
public:
    [[nodiscard]] static ::fixy::View<uint8_t> view() noexcept { return ::fixy::View<uint8_t>{}; }
};

// The block of a pool, at one of its two alignments, or no block.  A pool at
// least a huge page long has the alignment of a huge page, and each other pool
// has kPoolAlignment.  The size of the plan picks the alignment at run time, so
// the block is a OneOf of the blocks of the two alignments.  A pool with no
// pooled byte holds no block, and so does a pool before its init.  An
// AlignedBytes holds its bytes in an allocation, so a move of the block leaves
// each byte at its address (keeps_storage_in_move).
class[[= ::foundation::core::keeps_storage_in_move{}]] PoolBlock final {
public:
    using Bytes = ::fixy::OneOf<::foundation::AlignedBytes<crucible::warden::kHugePageBytes>,
                                ::foundation::AlignedBytes<kPoolAlignment>>;

    PoolBlock() noexcept = default;
    explicit PoolBlock(NoPoolBytes /*bytes*/) noexcept {}
    template <size_t Align>
    explicit PoolBlock(::foundation::AlignedBytes<Align> bytes) noexcept
        : bytes_{::fixy::some(Bytes{std::move(bytes)})} {}

    // The bytes of the block for a read, or no byte for no block.  The View
    // borrows the block.  Complexity: O(1).
    [[nodiscard]] ::fixy::View<uint8_t const> view() const& noexcept {
        return bytes_.match(
            [](Bytes const& held) noexcept {
                auto const bytes_of = [](auto const& block) noexcept { return block.view(); };
                return held.match(bytes_of, bytes_of);
            },
            [] noexcept { return ::fixy::View<uint8_t const>{}; });
    }
    void view() const&& = delete("the View borrows the block, and a temporary block ends at the end of the statement");

    // The bytes, for a door that takes a block by move.  The block holds none
    // after it.
    [[nodiscard]] ::fixy::Option<Bytes> take_bytes() noexcept { return bytes_.take(); }

private:
    ::fixy::Option<Bytes> bytes_{};
};

struct CRUCIBLE_OWNER PoolAllocator {
    PoolAllocator() = default;
    ~PoolAllocator() { destroy(); }

    PoolAllocator(const PoolAllocator&) = delete("the columns of a pool name the bytes of its block");
    PoolAllocator& operator=(const PoolAllocator&) = delete("the columns of a pool name the bytes of its block");
    PoolAllocator(PoolAllocator&&) = delete("the pair of a pool stays at one address");
    PoolAllocator& operator=(PoolAllocator&&) = delete("the pair of a pool stays at one address");

    static constexpr uint32_t ALIGNMENT = kPoolAlignment;

    // Ceilings on what a plan may ask for. The slot count fits a 32-bit field,
    // but a pointer table for the whole range would be tens of gigabytes, and
    // a million slots covers a real model with room to spare. A plan past
    // either ceiling is refused here rather than after an absurd allocation.
    static constexpr uint32_t kMaxNumSlots = 1u << 20;
    static constexpr uint64_t kMaxPoolBytes = uint64_t{256} << 30;

    // True when a pool of pool_bytes can serve the slot.  An external slot
    // lives outside the pool.  A pooled slot must start on the alignment and
    // end inside the pool, with no wrap in the sum.  init aborts on a slot
    // that fails the same test, through the window of the pool and the
    // alignment, and a loader of a plan refuses one with it.
    [[nodiscard]] static constexpr bool can_serve_slot(const TensorSlot& slot, uint64_t pool_bytes) noexcept {
        if (slot.is_external) return true;
        const bool is_inside =
            ::foundation::core::checked_add(slot.offset_bytes, slot.nbytes)
                .is_some_and([pool_bytes](uint64_t end_offset) noexcept { return end_offset <= pool_bytes; });
        return is_inside && slot.offset_bytes % ALIGNMENT == 0;
    }

    // Builds the pool of the plan, or gives the AllocError of the storage that
    // the host refused.  A plan comes from a file or from a caller, and it can
    // name a pool that the host cannot give.  So the bytes and the columns
    // come from the fallible doors (foundation/alloc/Layout.h).  On an error
    // init writes no member: the pool stays empty, a later init of a plan
    // that the host can give passes, and the caller decides what a refused
    // pool means.  Externally owned slots start null and are registered
    // before replay.  The pool and the slot table allocate through the
    // allocation capability of the caller.
    //
    // init has no cold attribute.  GCC compiles a cold function for size, so
    // the doors of the loop of the slots stay out of line, and the loop of a
    // plan of 4096 slots took twice the cycles of each slot.  An init of a lent
    // pool ends the process (the lent pool).
    [[nodiscard, gnu::noinline]]
    ::fixy::Result<::fixy::Unit, ::fixy::AllocError> init(::foundation::effects::Alloc allocation,
                                                          const MemoryPlan& plan) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        refuse_lent_change_();
        CRUCIBLE_PRE(!is_initialized());
        CRUCIBLE_PRE(pool_bytes() == 0u);
        const size_t plan_slots = plan.slots.size();
        CRUCIBLE_PRE(::foundation::decide::in_range<size_t>(plan_slots, 0u, kMaxNumSlots));
        CRUCIBLE_PRE(::foundation::decide::in_range<uint64_t>(plan.pool_bytes, 0u, kMaxPoolBytes));
        CRUCIBLE_PRE(plan.num_external <= plan_slots);

        // The pair takes the block and builds the columns from its bytes.  The
        // build reads the plan only as the places of its slots, which are
        // numbers, so each address that it writes names the block.  A refused
        // allocation of the block returns before the pair changes, and a refused
        // allocation of the columns leaves the pair empty.  So the pool stays
        // empty on each error.
        CRUCIBLE_TRY(bound, bind_pool_(allocation, plan));
        num_external_ = plan.num_external;
        if (plan.pool_bytes > 0) {
            // The region holds the bytes of the pool, and not the bytes that
            // the round up to the alignment adds after them.  A full registry
            // refuses the region, and the pool then goes on with no region.
            // The pool keeps no key: its columns share a cache line of the
            // context with the region of the context, and the line has no room
            // for a key.  So the pool withdraws its region by its range.
            static_cast<void>(crucible::warden::register_hot_region(::fixy::pages::storage_of(slots_.storage()),
                                                                    is_huge_pool_(plan.pool_bytes)
                                                                        ? crucible::warden::RegionShape::stable
                                                                        : crucible::warden::RegionShape::resized));
        }
        // The writes of the pool and of the columns above state the count, the
        // bytes and the state of the pool, so the check is an oracle of the
        // test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, num_slots() == plan_slots
                                                                            && pool_bytes() == plan.pool_bytes
                                                                            && (plan_slots == 0u || is_initialized()));
        return bound;
    }

    // The destructor calls this on each path, so it has no cold attribute.
    // A cold callee there makes GCC compile each function that owns a pool
    // as an unlikely function.  A destroy of a lent pool ends the process (the
    // lent pool).  The body flattens: else GCC keeps the end of the empty
    // columns that the assignment below leaves out of line, a call and a
    // stack guard for each destroy, also of a pool that never started.
    [[gnu::flatten]] void destroy() noexcept {
        refuse_lent_change_();
        withdraw_hot_region_();
        slots_.end();
        num_external_ = 0;
        // Back to the default-constructed shape, which is what a subsequent
        // initialisation requires.  The end and the write above state it, so the
        // check is an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        pool_bytes() == 0u && columns_of_slots_().size() == 0u && num_external_ == 0u);
    }

    // A caller takes one of these once per initialise-and-destroy cycle and
    // threads it through. Minting it is where the liveness check happens, so
    // the methods that require it are unreachable on a dead pool.
    using InitializedView = ::fixy::ScopedView<PoolAllocator, pool_state::Initialized>;

    // The pool is foreground state, so the proof that it is live is minted
    // only on the thread that holds the producer claim of its Vigil.
    [[nodiscard]] CRUCIBLE_INLINE constexpr InitializedView mint_initialized_view(VigilFgCtx const&) const noexcept {
        CRUCIBLE_PRE(is_initialized());
        return initialized_view_();
    }

private:
    // The positions of the columns of a row of PoolSlotColumns.
    static constexpr std::size_t kAddressColumn = 0;
    static constexpr std::size_t kDeviceColumn = 1;
    static constexpr std::size_t kBytesColumn = 2;

    // Calls found with the rows of the columns and the row of the slot sid,
    // or missing for an id at or past the count of the slots, and gives the
    // result.  The one compare of the id with the count gives the row, and
    // the row reads each column with no check.  The doors below deduce their
    // result from it, so it stands before them.  Complexity: one compare, and
    // the cost of found or missing.
    template <class Found, class Missing>
    [[nodiscard]] CRUCIBLE_INLINE auto read_slot_(SlotId sid, Found const& found,
                                                  Missing const& missing) const noexcept {
        return ::fixy::with_rows(columns_of_slots_().view(), [sid, &found, &missing](auto rows) noexcept {
            const auto slot_row = rows.try_row(sid.raw());
            return slot_row.match([&found, &rows](auto row) noexcept { return found(rows, row); },
                                  [&missing] noexcept { return missing(); });
        });
    }

public:
    // The address of the data of a slot, or no address for an external slot
    // that its owner did not register yet.  Callers test for that case.
    //
    // A pooled address is on the aligned base plus an offset that the
    // initialisation loop checks to be a multiple of the alignment, so it is
    // a multiple of ALIGNMENT.  An external one is registered by an owner
    // that aligns it.
    //
    // The read of the table refuses an id at or past the count of slots, so
    // an id from outside the plan ends the process.  The read is one compare
    // (find_address_).
    //
    // The pool owns its memory and its table, and a temporary pool releases
    // the two at the end of the statement.  A deleted `const&&` twin refuses
    // each read from a temporary pool, here and in the members that follow.
    [[nodiscard, gnu::pure, gnu::hot, gnu::always_inline]]
    inline ::fixy::Option<::fixy::RunAddress> slot_ptr(SlotId sid, InitializedView const&) const& noexcept {
        return find_address_(sid).expect("a slot id of the plan is below the count of its slots");
    }

    ::fixy::Option<::fixy::RunAddress> slot_ptr(SlotId, InitializedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The address of the data of a slot and its device, or no address for an
    // external slot that its owner did not register yet.  One compare of the
    // id with the count of the slots gives the row, which reads the two
    // columns with no check.  An id at or past the count ends the process.
    [[nodiscard]] ::fixy::Option<TensorData> slot_data(SlotId sid, InitializedView const&) const& noexcept {
        using Data = ::fixy::Option<TensorData>;
        const auto data_of_row = [](auto const& rows, auto row) noexcept {
            const TensorDevice device = rows.at(::fixy::index<kDeviceColumn>(), row);
            const Data data = rows.at(::fixy::index<kAddressColumn>(), row)
                                  .match(
                                      [device](::fixy::RunAddress const& first) noexcept {
                                          return Data::some(TensorData{first, device});
                                      },
                                      [] noexcept { return Data{::fixy::none}; });
            return ::fixy::Option<Data>::some(data);
        };
        return read_slot_(sid, data_of_row, [] noexcept { return ::fixy::Option<Data>{::fixy::none}; })
            .expect("a slot id of the plan is below the count of its slots");
    }

    ::fixy::Option<TensorData> slot_data(SlotId, InitializedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The data of an external slot: its address and the device of its owner.
    // The two columns take the two values.  An address alone gives no bytes,
    // so the column of bytes takes the empty View, and slot_view gives no
    // value for the slot.
    CRUCIBLE_INLINE void register_external(SlotId sid, TensorData data, InitializedView const&) noexcept {
        write_slot_(sid, ::fixy::some(data.address()), data.device(), ::fixy::View<uint8_t>{});
        // write_slot_ above writes the address, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        find_address_(sid).expect("a slot id of the plan is below the count of its slots")
                            == ::fixy::some(data.address()));
    }

    // The bytes of a slot as a read-only View of T, for a reader of an input:
    // the window of the pool for a pooled slot, or the View of the open scope
    // that registered the slot.  No value for the id with no slot, for an
    // external slot with no registered View, for a slot of no byte, and for
    // bytes that hold no whole count of T or whose first byte is not aligned for
    // T.  The read starts the lifetime of the elements of T over the bytes, with
    // their values.  A kernel or a front end wrote the bytes, and no T of the
    // program, so each bit pattern of T is a value (BitValid).  Complexity: O(1).
    template <class T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>> slot_view(SlotId sid, InitializedView const&) const& noexcept {
        using Found = ::fixy::Option<::fixy::View<T const>>;
        const ::fixy::Option<::fixy::View<uint8_t>> found = find_bytes_(sid);
        return found.match(
            [](::fixy::View<uint8_t> const& entry) noexcept {
                const ::fixy::View<uint8_t const> bytes{entry};
                const bool is_first_aligned = ::fixy::mint_run_address(entry, 0).is_some_and(
                    [](::fixy::RunAddress const& first) noexcept { return is_aligned<alignof(T)>(first); });
                if (!is_first_aligned || bytes.size() % sizeof(T) != 0) return Found{::fixy::none};
                return Found::some(::foundation::lifetime::start_as_array<T>(bytes));
            },
            [] noexcept { return Found{::fixy::none}; });
    }

    template <class T>
    ::fixy::Option<::fixy::View<T const>> slot_view(SlotId, InitializedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The column of addresses, for an inner loop that wants to hoist the
    // indirection out of itself.  The door gives body the View of the column
    // for the time of the call, and the door gives the result of body, which
    // holds no borrow.  So no View of the column outlives the call.  A body
    // that reaches a writer of the columns, such as the pool or the context
    // by a reference that is not const, does not compile (PoolColumnBody), and
    // a change of the pool through a second name in the body ends the process
    // (the lent pool).  The View holds the count of slots, so each read of it
    // checks its bound.  The view of the pool is required so that the column
    // comes only from a live pool.
    template <class Body>
        requires PoolColumnBody<Body>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] auto with_addresses(InitializedView const&,
                                                                                 Body&& body) const& noexcept {
        [[maybe_unused]] auto const lend = lends_.lend();
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body),
                                            columns_of_slots_().view().column(::fixy::index<kAddressColumn>()));
    }

    template <class Body>
    void with_addresses(InitializedView const&, Body&&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The bytes of the pool for a read, and the address of its first byte (no
    // address for a pool of no bytes).  The pool is memory of the host
    // (kHostDevice).  No View writes the bytes: a kernel writes its outputs
    // through with_output_views of the context, and the migration of a switch
    // of region copies through copy_into_slot_.
    [[nodiscard]] ::fixy::View<uint8_t const> bytes() const& noexcept { return slots_.storage(); }
    ::fixy::View<uint8_t const> bytes() const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");
    [[nodiscard, gnu::pure]] ::fixy::Option<::fixy::RunAddress> pool_base() const& noexcept { return pool_address_(); }
    ::fixy::Option<::fixy::RunAddress> pool_base() const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");
    [[nodiscard, gnu::pure]] uint64_t pool_bytes() const noexcept { return slots_.storage().size(); }
    // init bounds the count by kMaxNumSlots, so it fits 32 bits.
    [[nodiscard, gnu::pure]] uint32_t num_slots() const noexcept {
        return ::fixy::narrow<uint32_t>(columns_of_slots_().size())
            .expect("init bounds the count of slots by kMaxNumSlots");
    }
    [[nodiscard, gnu::pure]] uint32_t num_external() const noexcept { return num_external_; }
    [[nodiscard, gnu::pure]] constexpr bool is_initialized() const noexcept { return columns_of_slots_().size() > 0u; }

    // The same values, with their allocation tier carried in the return type.
    // A slot address comes out of a preallocated table, which is the pool
    // tier, and pinning it there rejects a caller that would take it as stack
    // memory, which is the stronger claim of having no allocator behind it.
    //
    // The pool tier is also the safe claim for the base address. When the
    // pool is large enough to be huge-page aligned its tier is weaker than
    // pool, so the pool claim holds either way. The huge-page variant below
    // states that the mapping is huge-page aligned, and its precondition
    // fences the small case out. HugePage is the bottom tier of the chain,
    // so it claims nothing about the allocator, and its mint takes no key.
    // A Pool claim is evidence for the gate ClaimsNoAllocation, so its mint
    // takes the key of the lattice.
    using PinnedAddress = ::fixy::alloc_class::Pool<::fixy::Option<::fixy::RunAddress>>;
    using HugePinnedAddress = ::fixy::alloc_class::HugePage<::fixy::Option<::fixy::RunAddress>>;

    [[nodiscard, gnu::pure, gnu::hot, gnu::always_inline]]
    inline PinnedAddress slot_ptr_pinned(SlotId sid, InitializedView const& view) const& noexcept {
        return ::fixy::mint_band<PinnedAddress>(::fixy::AllocClassKeyGrant<PoolAllocClassGrant>::make_(),
                                                slot_ptr(sid, view));
    }

    PinnedAddress slot_ptr_pinned(SlotId, InitializedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // No address when the pool has no bytes, so the caller inspects the
    // result.
    [[nodiscard, gnu::pure]]
    inline PinnedAddress pool_base_pinned() const& noexcept {
        return ::fixy::mint_band<PinnedAddress>(::fixy::AllocClassKeyGrant<PoolAllocClassGrant>::make_(),
                                                pool_address_());
    }

    PinnedAddress pool_base_pinned() const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The precondition is what makes the stronger claim true: it is exactly
    // the condition under which initialisation chose the huge-page alignment.
    [[nodiscard, gnu::pure]]
    inline HugePinnedAddress pool_base_huge_pinned() const& noexcept {
        CRUCIBLE_PRE(pool_bytes() >= crucible::warden::kHugePageBytes);
        return ::fixy::mint_band<HugePinnedAddress>(pool_address_());
    }

    HugePinnedAddress pool_base_huge_pinned() const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // Found by argument-dependent lookup from the view factory.
    [[nodiscard]] friend constexpr bool view_ok(PoolAllocator const& p,
                                                std::type_identity<pool_state::Initialized>) noexcept {
        return p.is_initialized();
    }

    // Hands the bytes out and empties this allocator, which lets a caller
    // keep the old data alive while it builds the replacement.  A pool of a
    // plan with no pooled byte gives a block of no byte.  The view is stale once
    // this returns, since the pool it vouched for is now empty.  It cannot be
    // refreshed by assignment either.  A detach of a lent pool ends the process
    // (the lent pool).
    [[nodiscard, gnu::cold]]
    PoolBlock detach(InitializedView const&) noexcept {
        refuse_lent_change_();
        withdraw_hot_region_();
        // The pair ends the columns before the block leaves it, so no row names
        // a block that the caller holds.
        PoolBlock detached = slots_.take();
        num_external_ = 0;
        return detached;
    }

private:
    // Withdraws the region of the bytes of the pool from the hot region
    // registry.  A pool with no bytes withdraws nothing, so a destroy after a
    // detach withdraws nothing a second time.
    void withdraw_hot_region_() noexcept {
        crucible::warden::unregister_hot_region_at(::fixy::pages::storage_of(slots_.storage()));
    }

    // The columns of the slots, for a read.
    [[nodiscard]] CRUCIBLE_INLINE constexpr PoolSlotColumns const& columns_of_slots_() const noexcept {
        return slots_.peek().columns;
    }

    // The engine and the context mint the view on paths that the gate of
    // their Vigil already passed, so they reach it without a context.  The
    // compiled scope of the context is the door of its compiled mode
    // (crucible/CrucibleContext.h), so it reads the pool as the context does.
    friend struct ReplayEngine;
    friend struct CrucibleContext;
    friend class CompiledScope;

    // The count of the open lends of the pool (the lent pool).  One word holds
    // it, so a lend takes no test of its width.
    using Lends = ::fixy::LendCount<uint32_t>;

    [[noreturn]] CRUCIBLE_COLD static void report_lent_change_() noexcept {
        ::fixy::fatal("an init, a detach or the end of a PoolAllocator while a body door lends it");
    }

    // Ends the process while a body door lends the pool (the lent pool).
    CRUCIBLE_INLINE void refuse_lent_change_() const noexcept {
        if (lends_.is_lent()) [[unlikely]]
            report_lent_change_();
    }

    // The precondition runs in the body, so it also fires when the compiler
    // folds a call at compile time, which a clause reading a member through
    // `this` would skip.  The door gives the view on the erased identity
    // through erase_brand.  The brand of mint_view names the door and not the
    // caller, so each pool gets the same brand, and the rule brand-escape
    // refuses a fresh brand that leaves the door.  A brand for each pool
    // waits for the brand of an arena or a store.
    [[nodiscard]] CRUCIBLE_INLINE constexpr InitializedView initialized_view_() const noexcept {
        CRUCIBLE_PRE(is_initialized());
        return ::fixy::erase_brand(::fixy::mint_view<pool_state::Initialized>(*this));
    }

    // The place of a slot of the plan: the numbers that the build of the columns
    // reads.  It holds no borrow, so no row can name a part of the plan.
    struct SlotPlace {
        uint64_t offset_bytes = 0;
        uint64_t nbytes = 0;
        bool is_external = false;
    };

    // The addresses of the slots at places, for the bytes of pool, or the
    // AllocError of the storage that the host refused.  The mint allocates each
    // column one time and starts each row as the constant row of an external
    // slot: no address, the host and no bytes.  Each column is one fill of a
    // constant.  One pass over the places then writes the row of each pooled
    // slot as parts (write_pooled_row_).  Complexity: linear in the places.
    template <class Places>
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Result<PoolSlots, ::fixy::AllocError>
    build_slots_(::foundation::effects::Alloc allocation, ::fixy::View<uint8_t> pool, Places const& places) noexcept {
        const ::fixy::Option<::fixy::RunAddress> base = ::fixy::mint_run_address(pool, 0);
        if (places.size() == 0) return PoolSlots{.base = base};
        CRUCIBLE_TRY(columns,
                     ::fixy::try_mint_heap_columns(
                         allocation, ::fixy::ElementCount{places.size()},
                         [](size_t /*position*/) noexcept { return ::fixy::Option<::fixy::RunAddress>{::fixy::none}; },
                         [](size_t /*position*/) noexcept { return TensorDevice{kHostDevice}; },
                         [](size_t /*position*/) noexcept { return ::fixy::View<uint8_t>{}; }));
        places.for_each([&columns, pool](size_t position, SlotPlace place) noexcept {
            if (!place.is_external) write_pooled_row_(columns, pool, place, position);
        });
        return PoolSlots{.columns = std::move(columns), .base = base};
    }

    // Writes the row of the pooled slot at position of the plan into columns,
    // as init does for each pooled slot: the window of its bytes in the pool,
    // the address of its first byte, and the host.  So the address of each
    // pooled slot is the first byte of its View by construction.  A pooled
    // slot of no byte has no first byte, so its address is the byte of the
    // pool at its offset.  The row goes in as parts (set_row of
    // foundation/core/Columns.h).
    //
    // The window of the pool is the check of the bounds of a slot: it
    // compares the offset with the count of the pool, and the count of the
    // slot with the bytes after the offset, so no sum can wrap.  The offsets
    // come from shapes supplied by a foreign runtime, so this stays a runtime
    // check with a diagnostic rather than a precondition.  The check stays
    // armed in a release build.  The window becomes a copy destination, so a
    // slot reaching past the pool would corrupt the heap silently instead of
    // trapping.  A slot off the alignment means the planner produced a slot
    // that the hot path then reads with aligned loads.  A contract clause
    // could not carry the check: it reads a slot of the plan that init walks,
    // which no precondition on init can name.  The write inlines into the loop
    // of init, so the loop takes no call for each slot.  Complexity: O(1).
    CRUCIBLE_INLINE static void write_pooled_row_(PoolSlotColumns& columns, ::fixy::View<uint8_t> pool, SlotPlace place,
                                                  std::size_t position) noexcept {
        ::fixy::Option<::fixy::View<uint8_t>> window = pool.window(place.offset_bytes, place.nbytes);
        const bool is_served = window.is_some() && place.offset_bytes % ALIGNMENT == 0;
        if (!is_served) [[unlikely]]
            refuse_slot_(place, pool.size(), position);
        const ::fixy::View<uint8_t> bytes = std::move(window).expect("the test above found the window of the slot");
        columns.set_row(position,
                        bytes.size() == 0 ? ::fixy::mint_run_address(pool, place.offset_bytes)
                                          : ::fixy::mint_run_address(bytes, 0),
                        kHostDevice, bytes);
    }

    // The copy of the element of column I at the row of the slot sid, or no
    // value for an id at or past the count of the slots.  The read is the read
    // of a row (read_slot_): one compare of the id with the count gives the
    // row, and the row reads the element with no check.  So the hot read of an
    // address is one compare and one jump that is not taken, then one load.
    // A read through the window of one element of a View compiles to two
    // jumps for each read, one for an id past the count and one for an id at
    // the count, so the read does not take that door.  The scope of the rows
    // inlines into each caller (with_rows states the forced inline).
    // Complexity: one compare.
    template <std::size_t I, class Element>
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<Element> find_in_column_(SlotId sid) const noexcept {
        return read_slot_(
            sid,
            [](auto const& rows, auto row) noexcept {
                return ::fixy::Option<Element>::some(rows.at(::fixy::index<I>(), row));
            },
            [] noexcept { return ::fixy::Option<Element>{::fixy::none}; });
    }

    // The address of the slot sid, or no value for an id at or past the count
    // of the slots.  The replay engine reads the address of a slot through it.
    // Complexity: one compare.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<::fixy::Option<::fixy::RunAddress>>
    find_address_(SlotId sid) const noexcept {
        return find_in_column_<kAddressColumn, ::fixy::Option<::fixy::RunAddress>>(sid);
    }

    // The bytes of the slot sid, or no value for an id at or past the count of
    // the slots.  Complexity: one compare.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<::fixy::View<uint8_t>> find_bytes_(SlotId sid) const noexcept {
        return find_in_column_<kBytesColumn, ::fixy::View<uint8_t>>(sid);
    }

    // Ends the process for a pooled slot that the pool cannot serve: its
    // window ends past the pool, or its first byte is off the alignment.  The
    // path is cold and out of line, so the loop of init holds no object of
    // it, and each arm of the loop that refuses a slot names it alone.  The
    // position is the position of the slot in the plan.
    [[noreturn]] CRUCIBLE_COLD static void refuse_slot_(SlotPlace place, uint64_t pool_bytes,
                                                        std::size_t position) noexcept {
        ::fixy::fatal("PoolAllocator: slot {} does not fit the pool: offset={} nbytes={} pool_bytes={} alignment={}",
                      position, place.offset_bytes, place.nbytes, pool_bytes, ALIGNMENT);
    }

    // True for a pool that is aligned to a huge page, so it can be backed by
    // huge pages: a pool at least a huge page long.  Anything smaller takes the
    // base alignment.
    [[nodiscard]] static constexpr bool is_huge_pool_(uint64_t pool_bytes) noexcept {
        return pool_bytes >= crucible::warden::kHugePageBytes;
    }

    // Mints the bytes of the pool of the plan at the alignment of its size, gives
    // them to the pair, and builds the columns of the slots of the plan from them,
    // or gives the AllocError of the host.  The three kinds of bytes share the two
    // closures, so the pool holds one instance of the build of the columns.
    // Complexity: linear in the slots.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    bind_pool_(::foundation::effects::Alloc allocation, const MemoryPlan& plan) noexcept {
        const ::fixy::View<TensorSlot const> slots = plan.slots.view();
        const auto place_of = [](TensorSlot const& slot) noexcept -> SlotPlace {
            return SlotPlace{.offset_bytes = slot.offset_bytes, .nbytes = slot.nbytes, .is_external = slot.is_external};
        };
        const auto build = [allocation](::fixy::View<uint8_t> pool, auto places) noexcept {
            return build_slots_(allocation, pool, places);
        };
        if (is_huge_pool_(plan.pool_bytes)) {
            CRUCIBLE_TRY(huge, (mint_pool_bytes_<crucible::warden::kHugePageBytes>(allocation, plan.pool_bytes)));
            return slots_.replace(std::move(huge), slots, place_of, build);
        }
        if (plan.pool_bytes == 0) return slots_.replace(NoPoolBytes{}, slots, place_of, build);
        CRUCIBLE_TRY(base, (mint_pool_bytes_<ALIGNMENT>(allocation, plan.pool_bytes)));
        return slots_.replace(std::move(base), slots, place_of, build);
    }

    // The zeroed block of pool_bytes bytes at the alignment Align, or the
    // AllocError of the host.  Each byte of the pool reads zero until a slot
    // writes it, in each build, so a read before the first write of a slot
    // gives the same bytes on each run.  A pool of more than 2 MiB is a span of
    // the allocator (foundation/alloc/Spans.h).  A fresh span comes from zero
    // pages of the kernel, so the mint writes none of its pages.  A span that
    // an earlier pool gave back holds the bytes of that pool, and the take
    // writes zero over each byte of the request.  The count is the boundary of
    // the number of the plan: the precondition of init bounds it by
    // kMaxPoolBytes, so the check of the count gives a count.
    template <size_t Align>
    [[nodiscard]] static ::fixy::Result<::foundation::AlignedBytes<Align>, ::fixy::AllocError>
    mint_pool_bytes_(::foundation::effects::Alloc allocation, uint64_t pool_bytes) noexcept {
        ::fixy::BlockBytes<Align> const bytes =
            ::fixy::BlockBytes<Align>::check(pool_bytes).expect("init bounds the pool of a plan by kMaxPoolBytes");
        return ::foundation::try_mint_aligned_bytes_zeroed(allocation, bytes);
    }

    // The address of the first byte of the pool, or no address for a pool of
    // no bytes.
    [[nodiscard]] ::fixy::Option<::fixy::RunAddress> pool_address_() const noexcept { return slots_.peek().base; }

    // Copies source into the first bytes of the slot sid, through the View of the
    // slot that init wrote into the column of bytes.  The context calls it in a
    // switch of region, for a pooled slot.  A source with more bytes than the
    // slot ends the process, and so does an id at or past the count of slots.
    // Complexity: O(source.size()).
    void copy_into_slot_(SlotId sid, ::fixy::View<uint8_t const> source) noexcept {
        ::fixy::View<uint8_t> const bytes = *columns_of_slots_()
                                                 .view()
                                                 .column(::fixy::index<kBytesColumn>())
                                                 .get(sid.raw())
                                                 .expect("a slot id of the plan is below the count of its slots");
        ::fixy::copy(bytes.window(0, source.size()).expect("the source of a migration fits its new slot"), source)
            .expect("the two windows hold one count of bytes");
    }

    // Writes the address, the device and the bytes of the slot sid into the
    // row of the slot, after one compare of the id with the count of the
    // slots.  An id at or past the count ends the process.  Complexity: O(1).
    CRUCIBLE_INLINE void write_slot_(SlotId sid, ::fixy::Option<::fixy::RunAddress> address, TensorDevice device,
                                     ::fixy::View<uint8_t> bytes) noexcept {
        slots_.update_dependent([sid, address, device, bytes](PoolSlots& slots) noexcept {
            slots.columns.set_row(sid.raw(), address, device, bytes);
        });
    }

    // Registers the bytes of an external slot of the plan, for the scope of
    // external slots of the context that drops them.  The address of the slot is
    // the first byte, or no address for a run of no byte.  An id at or past the
    // count of slots ends the process.  Complexity: O(1).
    void register_external_bytes_(SlotId sid, ::fixy::View<uint8_t> bytes) noexcept {
        const ::fixy::Option<::fixy::RunAddress> address = ::fixy::mint_run_address(bytes, 0);
        write_slot_(sid, address, kHostDevice, bytes);
        // The address is the first byte of bytes by its mint above, so the
        // check is an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, is_address_of_bytes_(address, bytes));
    }

    // Takes an external slot back to its state after init: no address, the host
    // and no View.  An id at or past the count of slots ends the process.
    // Complexity: O(1).
    void drop_external_(SlotId sid) noexcept { write_slot_(sid, ::fixy::none, kHostDevice, ::fixy::View<uint8_t>{}); }

    // True when the column of bytes holds a View of at least one byte for the
    // slot sid.  An id at or past the count of slots ends the process.
    // Complexity: O(1).
    [[nodiscard]] bool holds_bytes_(SlotId sid) const noexcept {
        return find_bytes_(sid).expect("a slot id of the plan is below the count of its slots").size() != 0;
    }

    // True when the address is the first byte of the bytes, or the bytes are
    // empty.  A View of no byte has no first byte, so a pooled slot of no
    // byte and an external slot that its owner registered by its address
    // alone both agree (the column of bytes).
    [[nodiscard]] static constexpr bool is_address_of_bytes_(::fixy::Option<::fixy::RunAddress> address,
                                                             ::fixy::View<uint8_t> bytes) noexcept {
        return bytes.size() == 0 || address == ::fixy::mint_run_address(bytes, 0);
    }

    // True when the column holds the window of the pool of the pooled slot
    // sid of the plan: its View holds the bytes of the slot, from the offset of
    // the slot in the pool, and its address is the first byte of that View.
    // Another View of a pooled slot fails it.  A slot of no byte has no first
    // byte, so only its count tells.  One compare of the id with the count gives
    // the row of the two columns, and an id at or past the count ends the
    // process.  Complexity: O(1).
    [[nodiscard]] bool is_pool_window_(SlotId sid, TensorSlot const& slot) const noexcept {
        const ::fixy::View<uint8_t> bytes =
            find_bytes_(sid).expect("a slot id of the plan is below the count of its slots");
        const ::fixy::Option<::fixy::RunAddress> address =
            find_address_(sid).expect("a slot id of the plan is below the count of its slots");
        if (bytes.size() != slot.nbytes) return false;
        return bytes.size() == 0
            || (is_address_of_bytes_(address, bytes)
                && ::fixy::offset_of(slots_.storage(), ::fixy::View<uint8_t const>{bytes})
                       == ::fixy::Option<size_t>::some(slot.offset_bytes));
    }

    // The layout: the two words of the count take bytes 0 to 7, the block bytes 8
    // to 39, the three columns bytes 40 to 87, and the address of the first byte
    // bytes 88 to 95.  The context holds the pool at offset 104, so the columns
    // take one line of the context (CrucibleContext.h).
    uint32_t num_external_ = 0;
    // The lends of the pool, which a body door of a const pool counts too.  No
    // path of the replay of an op reads it, so it stands before the columns.
    mutable Lends lends_{};
    // The block of the pool, and the columns of the slots, whose addresses and
    // Views name its bytes.  The pair ends the columns before the block, and it
    // has no door that changes the block and keeps the columns
    // (foundation/core/Paired.h).  A const allocator lends writable tensor
    // memory through the columns: slot_ptr is const and gives addresses that
    // the caller writes through.  No path of the replay of an op reads the
    // block.
    //
    // The columns hold the row of each slot, in three columns of one count:
    //   - The address of the slot, or no address for an external slot that
    //     its owner did not register yet.  The replay reads this column.
    //   - The device of the slot.  A pooled slot is on the host, and a
    //     registered slot is on the device of its owner.
    //   - The bytes of the slot (the column of bytes).
    // The replay of an op binds its external slots through the three columns,
    // which share a line of the context.  A read gives the copy of an element
    // and a write puts a row, and the one door that lends a column
    // (with_addresses) refuses a body that reaches a writer of the columns.
    // So no borrow of a column lives while the columns take new storage.
    ::foundation::core::Paired<PoolBlock, PoolSlots> slots_{};
};

}  // namespace crucible
