#pragma once

// Turns a memory plan into a table that maps each slot to the address of its
// data and to its device, and into one aligned block of bytes when somebody
// asks for an address. Slots owned elsewhere are registered by the owner and
// point outside the pool. The rest point into it.
//
// Two states
//   planned   init(allocation, plan) builds the table.  Each slot has its
//             device, and the owner of an external slot can register it.  A
//             pooled slot has no address and no bytes, and the pool holds no
//             block, so it takes no memory for the bytes of the plan.
//   backed    back(allocation, plan) takes the block too, and writes the
//             address and the bytes of each pooled slot.  The block of a plan
//             with no pooled byte has no byte.
//   A type names each state: the PlannedView proves the table, and the
//   BackedView proves the table and the block.  Each door that gives the
//   address or the bytes of a pooled slot takes the BackedView, so code that
//   never backed the pool cannot read one.  A replay whose ops take their own
//   memory reads no address, and its pool stays planned.
//
// The block is a foundation::AnyAlignedBytes from the zeroed mint, so each byte
// reads zero before its first write.  detach() gives it to the caller, so the
// caller can keep the old bytes alive while it builds the replacement, or give
// the same block to the next plan (start_plan). The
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
//   slot of a backed pool, the bytes of an external slot that a scope of
//   external slots of the context registered, or the empty View for each other
//   slot.  The address of a slot is the first byte of its View, or the View is
//   empty: back builds the address from the View, and each registration checks
//   it.  A reader of an input takes the bytes through slot_view, which gives a
//   read-only View of T.  No door of the pool gives a mutable View of a slot:
//   the context lends the outputs of an op through the frame door
//   with_mut_windows of the pool bytes.
//
// The block is memory of the host, so each pooled slot is on the host
// device, also when the plan records a different device for the slot. A
// registered slot keeps the device that its owner states.
//
// One thread builds it, backs it and reads it.
//
// Lent pool
//   A body door lends a part of the pool to a body for the time of the call:
//   with_addresses lends the column of addresses, with_output_views of the
//   context lends the bytes of the outputs, and a scope of external slots of the
//   context keeps Views in the column of bytes.  A change through a second name
//   of the pool, such as a static pointer, would end what the body holds, and no
//   type gate sees such a name.  So each body door opens a lend of the pool
//   (foundation/core/LendCount.h), and an init, a back that takes the block, a
//   destroy, a detach and the end of a lent pool end the process in each build.
//   The owner thread alone lends the pool.  No read of a slot and no
//   registration reads the count.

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
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Columns.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/PackedWord.h>
#include <foundation/core/Paired.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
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
// The table of the slots of a plan stands.
struct Planned {};
// The table and the block stand, so each pooled slot has its address.
struct Backed {};
}  // namespace pool_state

// The proof of a backed pool: the state of the pool, and a borrow of its block.
// Only a pool makes one.  The borrow gives no byte out.  It tells the checker of the
// borrows that the proof ends with the block, so a use of the proof after a
// destroy, a detach or a switch of the pool does not compile.
class [[nodiscard]] BackedPoolView final {
public:
    [[nodiscard]] CRUCIBLE_INLINE constexpr PoolAllocator const& carrier() const noexcept { return state_.carrier(); }

private:
    using State = ::fixy::ScopedView<PoolAllocator, pool_state::Backed>;
    friend struct PoolAllocator;

    CRUCIBLE_INLINE constexpr BackedPoolView(State state, ::fixy::View<uint8_t const> block) noexcept
        : state_{state}, block_{block} {}

    State state_;
    ::fixy::View<uint8_t const> block_;
};

// The columns of the slots of a pool, one row for each slot: the address, the
// device and the bytes.
using PoolSlotColumns = ::fixy::HeapColumns<::fixy::Option<::fixy::RunAddress>, TensorDevice, ::fixy::View<uint8_t>>;

// The address column of a pool, as with_addresses lends it.
using AddressColumn = ::fixy::View<const ::fixy::Option<::fixy::RunAddress>>;

// The body of with_addresses: it takes the column with no throw, its result
// borrows only from calls, it reaches no writer of the columns of a pool, and it
// passes the gates of a frame body (FrameGates of foundation/core/DoorGates.h):
// no linear value, and no borrow outside.  A writer of the columns could give
// them new storage while the body holds the column of the old storage.
template <class Body>
concept PoolColumnBody = std::is_nothrow_invocable_v<Body&&, AddressColumn>
                      && (std::is_void_v<std::invoke_result_t<Body&&, AddressColumn>>
                          || ::foundation::core::BorrowsOnlyFromCalls<std::invoke_result_t<Body&&, AddressColumn>>)
                      && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, PoolSlotColumns>
                      && ::foundation::core::FrameGates<Body>;

// The planner lays out slot offsets on this boundary, and it is what coalesced
// device access and wide vector loads require.
inline constexpr uint32_t kPoolAlignment = 256;

// The addresses of a pool: the columns of its slots, and the address of its
// first byte, or no address for a pool with no block.
struct PoolSlots {
    PoolSlotColumns columns{};
    ::fixy::Option<::fixy::RunAddress> base{};
};

// The block of a pool, or no block.  A pool at least a huge page long has the
// alignment of a huge page, and each other pool has kPoolAlignment.  The size of
// the plan picks the alignment at run time, so the type states only the smaller
// one.  A pool that is not backed holds no block, and neither does the pool of a
// plan with no pooled byte.
using PoolBlock = ::foundation::AnyAlignedBytes<kPoolAlignment>;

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

    // The facts of the pool of a plan of so many slots as a part that holds tensors (foundation/alloc/
    // PlaceFacts.h).  The pool has one place for each slot of its plan, and destroy ends them at one
    // time.  The pool refuses a slot that its plan does not have, and its caller still has the tensor.
    using value_type = TensorSlot;
    using place_size = ::fixy::ElementCount;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts place_facts_of(::fixy::ElementCount slots) noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = slots,
            .order = ::foundation::alloc::EndOrder::together,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The most memory of the pool of a plan of so many slots and bytes: the columns of the slots, and
    // the block, which can be the one of an earlier plan (start_plan).
    [[nodiscard]] static constexpr ::foundation::alloc::MemoryBound most_memory_of(::fixy::ElementCount slots,
                                                                                   ::fixy::ByteCount pool) noexcept {
        return ::foundation::alloc::MemoryBound{
            .heap = ::fixy::ByteCount{
                ::fixy::strict_add(PoolSlotColumns::most_block_bytes(slots).raw(), most_block_bytes_of(pool).raw())}};
    }

    // The most bytes of the block of a pool of so many bytes.  A block of its own has a whole count
    // of its alignment.  A block that stays from an earlier plan has at most the bytes that the fit of
    // foundation/RegionMoves.h takes, and start_plan refuses one with more.
    [[nodiscard]] static constexpr ::fixy::ByteCount most_block_bytes_of(::fixy::ByteCount pool) noexcept {
        size_t const alignment =
            is_huge_pool(pool.raw()) ? size_t{crucible::warden::kHugePageBytes} : size_t{ALIGNMENT};
        return ::foundation::alloc::kept_block_bytes(::fixy::ByteCount{::fixy::strict_align_up(pool.raw(), alignment)});
    }

    // True when a pool of pool_bytes can serve the slot.  An external slot
    // lives outside the pool.  A pooled slot must start on the alignment and
    // end inside the pool, with no wrap in the sum.  back aborts on a slot
    // that fails the same test, through the window of the pool and the
    // alignment, and a loader of a plan refuses one with it.
    [[nodiscard]] static constexpr bool can_serve_slot(const TensorSlot& slot, uint64_t pool_bytes) noexcept {
        if (slot.is_external) return true;
        const bool is_inside =
            ::foundation::core::checked_add(slot.offset_bytes, slot.nbytes)
                .is_some_and([pool_bytes](uint64_t end_offset) noexcept { return end_offset <= pool_bytes; });
        return is_inside && slot.offset_bytes % ALIGNMENT == 0;
    }

    // Builds the table of the plan, or gives the AllocError of the storage that
    // the host refused.  The pool is planned after it: it holds no block, and it
    // asks the host for no byte of the plan.  Each slot starts with no address,
    // on the host.  A plan comes from a file or from a caller, and it can
    // have more slots than the host has room for.  So the columns come from the
    // fallible doors (foundation/alloc/Layout.h).  On an error init writes no
    // member: the pool stays empty, a later init of a plan that the host can
    // give passes, and the caller decides what a refused pool means.  The table
    // allocates through the allocation capability of the caller.
    //
    // init reads no place of a slot, so it tests none.  back tests each pooled
    // slot before it gives the first address.
    //
    // An init of a lent pool ends the process (the lent pool).  Complexity: three
    // fills, one for each column.
    [[nodiscard, gnu::noinline]]
    ::fixy::Result<::fixy::Unit, ::fixy::AllocError> init(::foundation::effects::Alloc allocation,
                                                          const MemoryPlan& plan) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        refuse_lent_change_();
        CRUCIBLE_PRE(!is_planned());
        CRUCIBLE_PRE(block_bytes() == 0u);
        const size_t plan_slots = plan.slots.size();
        CRUCIBLE_PRE(::foundation::decide::in_range<size_t>(plan_slots, 0u, kMaxNumSlots));
        CRUCIBLE_PRE(::foundation::decide::in_range<uint64_t>(plan.pool_bytes, 0u, kMaxPoolBytes));
        CRUCIBLE_PRE(plan.num_external <= plan_slots);

        // The pair takes no block, and it builds the columns.  A refused
        // allocation of a column leaves the pair empty, so the pool stays empty.
        const auto build = [allocation](::fixy::View<uint8_t> /*pool*/, auto places) noexcept {
            return build_slots_(allocation, places.size());
        };
        CRUCIBLE_TRY(planned, slots_.replace(PoolBlock{}, plan.slots.view(), place_of_, build));
        facts_ = facts_of_(plan.num_external, false);
        // The writes above state the count and the state of the pool, so the
        // check is an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, num_slots() == plan_slots && block_bytes() == 0u
                                                                            && num_external() == plan.num_external
                                                                            && (plan_slots == 0u || is_planned()));
        return planned;
    }

    // The state with the block: the table of the plan and its block stand, so
    // each pooled slot has its address and its bytes.
    using BackedView = BackedPoolView;

    // Takes the block of the plan, writes the address and the bytes of each
    // pooled slot, and gives the proof, or the AllocError of the host.  plan is
    // the plan of the init.  The pool of a caller that backs it again gives the
    // proof with one compare.  Each byte of the block reads zero.  A registered
    // external slot keeps its address, its device and its bytes, because only the
    // rows of the pooled slots change.
    //
    // A plan can name a pool that the host cannot give, so the block comes from
    // the fallible door.  It comes before the first write of the pool, and the
    // rest asks for no storage, so a refused pool stays planned.  A back of a
    // lent pool ends the process (the lent pool): it writes the columns that a
    // body holds.
    //
    // back has no cold attribute.  GCC compiles a cold function for size, so
    // the doors of the loop of the slots stay out of line, and the loop of a
    // plan of 4096 slots took twice the cycles of each slot.  Complexity: linear
    // in the slots, and the fill of the block.
    [[nodiscard, gnu::noinline]]
    ::fixy::Result<BackedView, ::fixy::AllocError> back(::foundation::effects::Alloc allocation,
                                                        const MemoryPlan& plan) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        if (is_backed()) return backed_view_();
        refuse_lent_change_();
        CRUCIBLE_PRE(is_planned());
        CRUCIBLE_PRE(plan.slots.size() == num_slots());

        CRUCIBLE_TRY(block, mint_pool_block_(allocation, plan.pool_bytes));
        return bind_block_(plan, std::move(block));
    }

    // Starts the plan in an empty pool, backed by a block that holds the bytes of the plan
    // already, such as the block of an old pool whose live slots moved to their places in the
    // plan.  Each byte that no live slot holds reads zero, as after a back: the caller gives
    // such a block.  On an AllocError of the table the pool stays empty, and the block is gone.
    // A block of another count ends the process, and so does a start of a lent pool (the lent
    // pool).  A block with more storage than the bound of the plan ends it too, because the plan
    // would hold this storage for its whole life (most_memory_of).  The door has no cold
    // attribute, for the reason of back.  Complexity: linear in the slots.
    [[nodiscard, gnu::noinline]]
    ::fixy::Result<BackedView, ::fixy::AllocError> start_plan(::foundation::effects::Alloc allocation,
                                                              const MemoryPlan& plan, PoolBlock block) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(block.view().size() == plan.pool_bytes);
        CRUCIBLE_PRE(block.storage_bytes().raw() <= most_block_bytes_of(::fixy::ByteCount{plan.pool_bytes}).raw());
        CRUCIBLE_TRY(planned, init(allocation, plan));
        static_cast<void>(planned);
        return bind_block_(plan, std::move(block));
    }

    // True for a pool that is aligned to a huge page, so it can be backed by
    // huge pages: a pool at least a huge page long.  Anything smaller takes the
    // base alignment.
    [[nodiscard]] static constexpr bool is_huge_pool(uint64_t pool_bytes) noexcept {
        return pool_bytes >= crucible::warden::kHugePageBytes;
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
        facts_ = Facts{};
        // Back to the default-constructed shape, which is what a subsequent
        // initialisation requires.  The end and the write above state it, so the
        // check is an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        block_bytes() == 0u && !is_planned() && num_external() == 0u);
    }

    // A caller takes one of these once per initialise-and-destroy cycle and
    // threads it through. Minting it is where the liveness check happens, so
    // the methods that require it are unreachable on a dead pool.  It proves
    // nothing about the block.
    using PlannedView = ::fixy::ScopedView<PoolAllocator, pool_state::Planned>;

    // The pool is foreground state, so the proof that it is live is minted
    // only on the thread that holds the producer claim of its Vigil.
    [[nodiscard]] CRUCIBLE_INLINE constexpr PlannedView mint_planned_view(VigilFgCtx const&) const noexcept {
        return planned_view_();
    }

    // The proof of the block for a caller that only reads the pool, or no value
    // for a pool that nobody backed.  back gives it to a caller that can take
    // the block.
    [[nodiscard]] CRUCIBLE_INLINE constexpr ::fixy::Option<BackedView>
    mint_backed_view(VigilFgCtx const&) const noexcept {
        return find_backed_view_();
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
    // A pooled address is on the aligned base plus an offset that the loop
    // of back checks to be a multiple of the alignment, so it is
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
    inline ::fixy::Option<::fixy::RunAddress> slot_ptr(SlotId sid, BackedView const&) const& noexcept {
        return find_address_(sid).expect("a slot id of the plan is below the count of its slots");
    }

    ::fixy::Option<::fixy::RunAddress> slot_ptr(SlotId, BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The address of the data of a slot and its device, or no address for an
    // external slot that its owner did not register yet.  One compare of the
    // id with the count of the slots gives the row, which reads the two
    // columns with no check.  An id at or past the count ends the process.
    [[nodiscard]] ::fixy::Option<TensorData> slot_data(SlotId sid, BackedView const&) const& noexcept {
        return find_data_(sid);
    }

    ::fixy::Option<TensorData> slot_data(SlotId, BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The device of a slot: the host for a pooled slot, and the device of its
    // owner for a registered external slot.  An id at or past the count ends the
    // process.  Complexity: one compare.
    [[nodiscard]] TensorDevice slot_device(SlotId sid, PlannedView const&) const noexcept {
        return find_in_column_<kDeviceColumn, TensorDevice>(sid).expect(
            "a slot id of the plan is below the count of its slots");
    }

    // The data of an external slot: its address and the device of its owner.
    // The two columns take the two values.  An address alone gives no bytes,
    // so the column of bytes takes the empty View, and slot_view gives no
    // value for the slot.
    CRUCIBLE_INLINE void register_external(SlotId sid, TensorData data, PlannedView const&) noexcept {
        register_external_data_(sid, data);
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
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>> slot_view(SlotId sid, BackedView const&) const& noexcept {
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
    ::fixy::Option<::fixy::View<T const>> slot_view(SlotId, BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The column of addresses, for an inner loop that wants to hoist the
    // indirection out of itself.  The door gives body the View of the column
    // for the time of the call, and the door gives the result of body, which
    // borrows only from calls.  So no View of the column outlives the call.  A body
    // that reaches a writer of the columns, such as the pool or the context
    // by a reference that is not const, does not compile (PoolColumnBody), and
    // a change of the pool through a second name in the body ends the process
    // (the lent pool).  The View holds the count of slots, so each read of it
    // checks its bound.  The view of the pool is required so that the column
    // comes only from a backed pool.
    template <class Body>
        requires PoolColumnBody<Body>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] auto with_addresses(BackedView const&,
                                                                                 Body&& body) const& noexcept {
        [[maybe_unused]] auto const lend = lends_.lend();
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body),
                                            columns_of_slots_().view().column(::fixy::index<kAddressColumn>()));
    }

    template <class Body>
    void with_addresses(BackedView const&, Body&&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The bytes of the pool for a read, and the address of its first byte (no
    // address for a pool of no bytes).  The pool is memory of the host
    // (kHostDevice).  No View writes the bytes: a kernel writes its outputs
    // through with_output_views of the context, and the migration of a switch
    // of region copies through copy_into_slot_.
    [[nodiscard]] ::fixy::View<uint8_t const> bytes(BackedView const&) const& noexcept { return slots_.storage(); }
    ::fixy::View<uint8_t const> bytes(BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");
    [[nodiscard, gnu::pure]] ::fixy::Option<::fixy::RunAddress> pool_base(BackedView const&) const& noexcept {
        return pool_address_();
    }
    ::fixy::Option<::fixy::RunAddress> pool_base(BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");
    // The bytes that the block of the pool holds: zero for a planned pool, and
    // the pool_bytes of its plan for a backed one.  The plan tells the bytes that
    // a planned pool would take.
    [[nodiscard, gnu::pure]] uint64_t block_bytes() const noexcept { return slots_.storage().size(); }
    // init bounds the count by kMaxNumSlots, so it fits 32 bits.
    [[nodiscard, gnu::pure]] uint32_t num_slots() const noexcept {
        return ::fixy::narrow<uint32_t>(columns_of_slots_().size())
            .expect("init bounds the count of slots by kMaxNumSlots");
    }
    [[nodiscard, gnu::pure]] uint32_t num_external() const noexcept { return facts_.get<ExternalCount>(); }
    [[nodiscard, gnu::pure]] constexpr bool is_planned() const noexcept { return columns_of_slots_().size() > 0u; }
    // True when a back took the block of the pool.  Only a back of a planned pool
    // sets the fact, and each end of the table clears it.
    [[nodiscard, gnu::pure]] constexpr bool is_backed() const noexcept { return facts_.get<IsBacked>() != 0; }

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
    inline PinnedAddress slot_ptr_pinned(SlotId sid, BackedView const& view) const& noexcept {
        return ::fixy::mint_band<PinnedAddress>(::fixy::AllocClassKeyGrant<PoolAllocClassGrant>::make_(),
                                                slot_ptr(sid, view));
    }

    PinnedAddress slot_ptr_pinned(SlotId, BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // No address when the pool has no bytes, so the caller inspects the
    // result.
    [[nodiscard, gnu::pure]]
    inline PinnedAddress pool_base_pinned(BackedView const&) const& noexcept {
        return ::fixy::mint_band<PinnedAddress>(::fixy::AllocClassKeyGrant<PoolAllocClassGrant>::make_(),
                                                pool_address_());
    }

    PinnedAddress pool_base_pinned(BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // The precondition is what makes the stronger claim true: it is exactly
    // the condition under which back chose the huge-page alignment.
    [[nodiscard, gnu::pure]]
    inline HugePinnedAddress pool_base_huge_pinned(BackedView const&) const& noexcept {
        CRUCIBLE_PRE(block_bytes() >= crucible::warden::kHugePageBytes);
        return ::fixy::mint_band<HugePinnedAddress>(pool_address_());
    }

    HugePinnedAddress pool_base_huge_pinned(BackedView const&) const&& =
        delete("a temporary pool releases its memory at the end of the statement. Use a pool that has a name");

    // Found by argument-dependent lookup from the view factory.
    [[nodiscard]] friend constexpr bool view_ok(PoolAllocator const& p,
                                                std::type_identity<pool_state::Planned>) noexcept {
        return p.is_planned();
    }
    [[nodiscard]] friend constexpr bool view_ok(PoolAllocator const& p,
                                                std::type_identity<pool_state::Backed>) noexcept {
        return p.is_backed();
    }

    // Hands the bytes out and empties this allocator, which lets a caller
    // keep the old data alive while it builds the replacement.  A pool of a
    // plan with no pooled byte gives a block of no byte.  It takes no BackedView,
    // because it ends each one: a proof borrows the block that leaves here.  A
    // detach of a pool that is not backed ends the process, and so does a detach
    // of a lent pool (the lent pool).
    [[nodiscard, gnu::cold]]
    PoolBlock detach() noexcept {
        CRUCIBLE_PRE(is_backed());
        refuse_lent_change_();
        withdraw_hot_region_();
        // The pair ends the columns before the block leaves it, so no row names
        // a block that the caller holds.
        PoolBlock detached = slots_.take();
        facts_ = Facts{};
        return detached;
    }

private:
    // Gives the planned pool its block: writes the address and the bytes of each pooled slot
    // of the plan, and registers the region.  The body inlines into its two callers, so the
    // loop of the slots takes no call for each slot.  Complexity: linear in the slots.
    [[nodiscard]] CRUCIBLE_INLINE BackedView bind_block_(const MemoryPlan& plan, PoolBlock block) noexcept {
        slots_.adopt(std::move(block), plan.slots.view(), place_of_,
                     [](::fixy::View<uint8_t> pool, PoolSlots& slots, auto places) noexcept {
                         slots.base = ::fixy::mint_run_address(pool, 0);
                         places.for_each([&slots, pool](size_t position, SlotPlace place) noexcept {
                             if (!place.is_external) write_pooled_row_(slots.columns, pool, place, position);
                         });
                     });
        facts_ = facts_of_(num_external(), true);
        // The region holds the bytes of the pool, and not the bytes that
        // the round up to the alignment adds after them.  A full registry
        // refuses the region, and the pool then goes on with no region.
        // The pool keeps no key: its columns and the address of its first
        // byte end a cache line of the context, and the line has no room for
        // a key.  So the pool withdraws its region by its range.
        if (plan.pool_bytes != 0) {
            static_cast<void>(crucible::warden::register_hot_region(::fixy::pages::storage_of(slots_.storage()),
                                                                    is_huge_pool(plan.pool_bytes)
                                                                        ? crucible::warden::RegionShape::stable
                                                                        : crucible::warden::RegionShape::resized));
        }
        // The writes above state the bytes and the state of the pool, so the
        // check is an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        block_bytes() == plan.pool_bytes && is_backed());
        return backed_view_();
    }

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
        ::fixy::fatal("an init, a back, a detach or the end of a PoolAllocator while a body door lends it");
    }

    // Ends the process while a body door lends the pool (the lent pool).
    CRUCIBLE_INLINE void refuse_lent_change_() const noexcept {
        if (lends_.is_lent()) [[unlikely]]
            report_lent_change_();
    }

    // The words of the pool that no path of the replay of an op reads: the count
    // of the external slots of the plan, at most kMaxNumSlots, and 1 for a pool
    // that is backed.
    struct ExternalCount final {};
    struct IsBacked final {};
    using Facts = ::fixy::PackedWord<uint32_t, ::fixy::BitField<ExternalCount, 31>, ::fixy::BitField<IsBacked, 1>>;
    [[nodiscard]] static constexpr Facts facts_of_(uint32_t external_slots, bool is_backed) noexcept {
        return Facts{}
            .with<ExternalCount>(external_slots)
            .expect("a plan has at most kMaxNumSlots external slots")
            .with<IsBacked>(is_backed ? 1u : 0u)
            .expect("one bit holds the fact");
    }

    // The proof of a backed pool, or no value.  Complexity: one compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr ::fixy::Option<BackedView> find_backed_view_() const noexcept {
        CRUCIBLE_LET_ELSE(state, ::fixy::erase_brand(::fixy::mint_view<pool_state::Backed>(*this)), ::fixy::none);
        return ::fixy::some(BackedPoolView{state, slots_.storage()});
    }
    // The proof of a pool whose caller backed it.
    [[nodiscard]] CRUCIBLE_INLINE constexpr BackedView backed_view_() const noexcept {
        return find_backed_view_().expect("a back gives the pool the block of its plan");
    }

    // The mint tests the pool one time, in each build, and its failure path ends
    // the process.  No type ties the pool to the plan of its context, so the
    // test stays: a read of the pool after its detach fails it.
    // The door gives the view on the erased identity through erase_brand.  The
    // brand of mint_view names the door and not the caller, so each pool gets
    // the same brand, and the rule brand-escape refuses a fresh brand that
    // leaves the door.  A brand for each pool waits for the brand of an arena or
    // a store.
    [[nodiscard]] CRUCIBLE_INLINE constexpr PlannedView planned_view_() const noexcept {
        return ::fixy::erase_brand(
            ::fixy::mint_view<pool_state::Planned>(*this).expect("an init gives the pool the slots of a plan"));
    }

    // The place of a slot of the plan: the numbers that the back of a pool
    // reads.  It holds no borrow, so no row can name a part of the plan.
    struct SlotPlace {
        uint64_t offset_bytes = 0;
        uint64_t nbytes = 0;
        bool is_external = false;
    };

    // The place of a slot of the plan.  A closure object inlines into the loop of
    // back, and a function would go in as a pointer, with one call for each slot.
    static constexpr auto place_of_ = [](TensorSlot const& slot) noexcept -> SlotPlace {
        return SlotPlace{.offset_bytes = slot.offset_bytes, .nbytes = slot.nbytes, .is_external = slot.is_external};
    };

    // The columns of count slots, or the AllocError of the storage that the host
    // refused.  The mint allocates each column one time and starts each row as a
    // slot with no address, on the host, with no bytes.  Each column is one fill
    // of a constant.  Complexity: linear in the count.
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Result<PoolSlots, ::fixy::AllocError>
    build_slots_(::foundation::effects::Alloc allocation, std::size_t count) noexcept {
        if (count == 0) return PoolSlots{};
        CRUCIBLE_TRY(columns,
                     ::fixy::try_mint_heap_columns(
                         allocation, ::fixy::ElementCount{count},
                         [](size_t /*position*/) noexcept { return ::fixy::Option<::fixy::RunAddress>{::fixy::none}; },
                         [](size_t /*position*/) noexcept { return TensorDevice{kHostDevice}; },
                         [](size_t /*position*/) noexcept { return ::fixy::View<uint8_t>{}; }));
        return PoolSlots{.columns = std::move(columns), .base = {}};
    }

    // Writes the row of the pooled slot at position of the plan into columns,
    // as back does for each pooled slot: the window of its bytes in the pool,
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
    // that the hot path then reads with aligned loads.  The check reads the block
    // that came, so a caller that backs a pool with another plan ends the process
    // too.  The write inlines into
    // the loop of back, so the loop takes no call for each slot.  Complexity: O(1).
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
    // path is cold and out of line, so the loop of back holds no object of
    // it, and each arm of the loop that refuses a slot names it alone.  The
    // position is the position of the slot in the plan.
    [[noreturn]] CRUCIBLE_COLD static void refuse_slot_(SlotPlace place, uint64_t pool_bytes,
                                                        std::size_t position) noexcept {
        ::fixy::fatal("PoolAllocator: slot {} does not fit the pool: offset={} nbytes={} pool_bytes={} alignment={}",
                      position, place.offset_bytes, place.nbytes, pool_bytes, ALIGNMENT);
    }

    // The block of a pool of pool_bytes bytes at the alignment of its size, or the
    // AllocError of the host.  A pool of no byte takes no memory.
    [[nodiscard]] static ::fixy::Result<PoolBlock, ::fixy::AllocError>
    mint_pool_block_(::foundation::effects::Alloc allocation, uint64_t pool_bytes) noexcept {
        if (pool_bytes == 0) return PoolBlock{};
        if (is_huge_pool(pool_bytes)) {
            CRUCIBLE_TRY(huge, (mint_pool_bytes_<crucible::warden::kHugePageBytes>(allocation, pool_bytes)));
            return PoolBlock{std::move(huge)};
        }
        CRUCIBLE_TRY(base, (mint_pool_bytes_<ALIGNMENT>(allocation, pool_bytes)));
        return PoolBlock{std::move(base)};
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

    // The address and the device of the slot sid, or no value for a slot with no
    // address.  An id at or past the count ends the process.  The context reads an
    // external slot of a planned pool through it, after it read the plan.
    // Complexity: one compare.
    [[nodiscard]] ::fixy::Option<TensorData> find_data_(SlotId sid) const noexcept {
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

    // The address of the first byte of the pool, or no address for a pool of
    // no bytes.
    [[nodiscard]] ::fixy::Option<::fixy::RunAddress> pool_address_() const noexcept { return slots_.peek().base; }

    // Copies source into the first bytes of the slot sid, through the View of the
    // slot that back wrote into the column of bytes.  The context calls it in a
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

    // Writes the data of an external slot, for register_external and for the
    // binds of a replay.  An id at or past the count of slots ends the process.
    // A pool with no init has no slot, so that one test refuses it too, and the
    // door takes no view.  Complexity: O(1).
    CRUCIBLE_INLINE void register_external_data_(SlotId sid, TensorData data) noexcept {
        write_slot_(sid, ::fixy::some(data.address()), data.device(), ::fixy::View<uint8_t>{});
        // write_slot_ above writes the address, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        find_address_(sid).expect("a slot id of the plan is below the count of its slots")
                            == ::fixy::some(data.address()));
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

    // Takes an external slot back to its state after the init: no address, the host
    // and no View.  An id at or past the count of slots ends the process.  The bind
    // of a live op calls it for an input with no storage, and a call out of line
    // would make each other bind save registers.  Complexity: O(1).
    CRUCIBLE_INLINE void drop_external_(SlotId sid) noexcept {
        write_slot_(sid, ::fixy::none, kHostDevice, ::fixy::View<uint8_t>{});
    }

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

    // The layout: the facts and the lends take bytes 0 to 7, the block bytes 8
    // to 31, the three columns bytes 32 to 79, and the address of the first byte
    // bytes 80 to 87.  The context holds the pool at offset 104, so the columns
    // and that address stand on one line of the context (CrucibleContext.h).
    Facts facts_{};
    // The lends of the pool, which a body door of a const pool counts too.  No
    // path of the replay of an op reads it, so it stands before the columns.
    mutable Lends lends_{};
    // The block of the pool, and the columns of the slots, whose addresses and
    // Views name its bytes.  The pair ends the columns before the block, and it
    // keeps the columns only when a pool with no block gets its block (adopt of
    // foundation/core/Paired.h).  A const allocator lends writable tensor
    // memory through the columns: slot_ptr is const and gives addresses that
    // the caller writes through.  No path of the replay of an op reads the
    // block.
    //
    // The columns hold the row of each slot, in three columns of one count:
    //   - The address of the slot, or no address for an external slot that
    //     its owner did not register yet and for each pooled slot of a planned
    //     pool.  A read of an address takes this column.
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
