#pragma once

// A scope of the heap of the calling thread, with the local boxes that end in it
// and the blocks of a constant class that it gives (the scope).
//
// When to use it
//   Open a scope for many small objects that one thread makes and ends inside one
//   call, such as the tables and the nodes of a temporary search.  Each box can end
//   at a time of its own, and its end runs the destructor of its object:
//
//     mint_heap_scope(bg.alloc, [](auto& scope) noexcept {
//         auto table = mint_box<Table>(scope.place());
//         ...
//     });
//
//   test/fixy/test_heap_scope_use.cpp holds a whole function that does so, with
//   with_mut and with_view.  Code outside the base includes fixy/HeapScope.h.
//
//   Take a different door for:
//     - An object that goes to another thread, into a channel or out of the call.
//       Mint a Box with the allocation capability (foundation/core/Ref.h).
//     - Objects that end together and whose ends run no code.  Take an arena
//       (foundation/core/BumpArena.h, foundation/alloc/EpochArena.h).
//     - One large block, or a run with a count of the run time.  Take a HeapArray
//       (foundation/core/Array.h).
//     - One object that fits the frame.  Keep it as a value in the frame.
//   Keep a scope short.  A thread keeps its heap while a scope is open, so do not
//   open one for the life of a thread.
//
//   Gain: an object of 64 bytes, from its take to its release, takes 2.8 ns in an
//   open scope and 3.6 ns as a Box of the heap.  The copy of the object and the loop
//   are 1.1 ns of each.  A new scope for each 8 objects takes 2.9 ns for an object.
//   The rows hearth and scope of bench/bench_alloc_objects.cpp measure it.
//   Limit: the record path gains nothing, because only 33 of its 12,415 takes in a
//   record phase of a transformer end on their own thread.
//
// Names
//   heap_tag::Owner                 the tag of the permission of the owner
//                                    thread of a heap
//   mint_heap_scope(capability, body)
//                                    calls body with the HeapScope of the heap
//                                    of the calling thread, and gives the
//                                    result of body
//   HeapScope<Brand>                 the scope: a Ref to the HeapState of the
//                                    thread and the permission of its owner
//   scope.allocate<Class>()          a LocalBlock<Class, Brand> from the bin
//                                    of the class
//   scope.release(std::move(block))  the block back into the bin of its class
//   scope.census(), scope.flush_bins()
//                                    the testing doors of the heap
//   LocalBlock<Class, Brand>         one block of the class from the heap of
//                                    the scope: linear, not sendable, and
//                                    ended only by the release
//   scope.place()                    the HeapPlace<Brand> of the scope, which a
//                                    mint of an owner takes in place of the
//                                    allocation capability
//   LocalBox<T, Brand>               a Box whose storage is in that place, as
//                                    mint_box<T>(scope.place(), arguments...)
//                                    gives it (the local box)
//
// Scope
//   mint_heap_scope is a scope mint: its last template parameter is the scope
//   brand CRUCIBLE_SCOPE_BRAND of foundation/Brand.h, fresh for each call site.
//   The scope, the permission of the owner that it holds, and each block that
//   it gives carry that brand.  The door of the tag heap_tag::Owner mints the
//   permission on the brand with mint_scope_permission of
//   foundation/permissions/Permission.h (the scope mint there).  So:
//     - The release of a scope of another brand does not take a block
//       (neg_heap_scope_release_into_other_brand).
//     - The concept of the mint refuses a result of the body that names the
//       brand (neg_heap_scope_result_names_brand), and the rule brand-escape
//       refuses a result that holds it in a capture
//       (neg_heap_scope_block_in_returned_closure).
//     - The rule brand-escape refuses each object of static or thread storage
//       duration that holds the brand (neg_heap_scope_block_in_static).
//   The release of a block thus reads no owner entry: the brand and the marks
//   not_sendable put the block and the scope on one thread and in the call
//   of one mint, and on one thread a scope names the one heap of the thread.
//   A scope cannot copy or move.  The end of the body ends the scope, and the
//   end of the scope ends the permission.
//
//   The mint reads the cell of the thread, and it claims the heap only for a
//   thread on the sentinel, on a cold branch, so the scope never holds the
//   sentinel.  A call of the cold claim on each path would make GCC compile
//   the mint and each body as cold code.  Each door takes a class of the
//   heap as its template argument, a SizeClass of foundation/alloc/Layout.h,
//   whose type holds 1 to 64 (neg_heap_scope_class_out_of_range): a slab
//   serves the classes 1 to 52, and the large runs serve the classes 53 to
//   64.
//
// Local box
//   The end of a Box of the heap reads the owner entry of the chunk of its block,
//   because a different thread can end the Box.  The end of a LocalBox reads none:
//   it pushes the block into the bin of the heap that the cell of the calling
//   thread names.  That push is right when three facts hold at the end of the box:
//     1. The thread that ends the box minted it.  HeapPlace states not_sendable{}
//        and not_shareable{}, and a Box has these facts of its arguments
//        (foundation/Transfer.h).  So no door of a thread, of a pool or of a
//        channel takes the box, or a value that holds or names it
//        (neg_heap_scope_box_on_other_thread, neg_heap_scope_box_lent_to_thread).
//     2. The thread still has the heap of its mint.  The brand keeps the box in
//        the call of the mint of the scope, as it keeps a block: in no result
//        (neg_heap_scope_box_in_result), in no capture of a result
//        (neg_heap_scope_box_in_returned_closure), in no static or thread_local
//        object (neg_heap_scope_box_in_static), and behind no erased call
//        (neg_heap_scope_box_behind_call_ref).  During that call the lend of the
//        scope is open.
//     3. The block goes back one time, with the class of its take.  The Box is the
//        one owner, a move empties the source, and the take and the give read one
//        name of the facts (foundation/core/Storage.h).
//   So the end needs no test of the thread, of the scope or of the owner.
//
//   A box of an outer scope can end in an inner scope, because the scopes of a
//   thread name one heap.  A box of an inner scope does not go into a box of an
//   outer one (neg_heap_scope_box_into_outer_scope), nor into a Box of the heap
//   (neg_heap_scope_box_into_heap_box).
//
//   Three things are outside the types:
//     - The static and thread_local objects.  The rules brand-escape and view-escape
//       of the plugin refuse them, and no type does.
//     - The doors that take a heap off its thread.  Each one asks for the open lend:
//       a detach ends the process then, in each build (lend_to_scope of
//       foundation/alloc/HeapState.h).
//     - An opt-out region, which can copy the bytes of a box or end its object by
//       hand.  A build with a sanitizer takes and gives each block of a place through
//       the raw doors, and AddressSanitizer reports a second release there
//       (second_end_of_a_local_box_is_reported of test/foundation/test_heap_scope.cpp).
//       ThreadSanitizer ends the process there with the line "CHECK failed:
//       sanitizer_allocator_secondary.h" of its own allocator, which means the same
//       second release and no defect of the tool.  In a build with no sanitizer
//       nothing finds it: the release sets no erased mark, so a flush does not check
//       the block.
//
//   A block is a number that no path reads through.  address() gives it to a
//   test, which reads the offsets of the layout.  An assignment of a block
//   over a live block drops the target with no release, as an assignment of
//   a Permission does, and the linear rules of the plugin read it.
//
// This header is in the layer F1_rest of utils/rule-table.txt, above
// foundation/permissions.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace foundation::heap {

namespace detail {

// The one builder of a HeapScope and the scope door of heap_tag::Owner: the
// mint below calls it.
class HeapScopeDoor;

}  // namespace detail

namespace heap_tag {

// The tag of the permission of the owner thread of a heap.  The owner
// allocates from the heap and releases into it, and the authority of those
// effects is the Alloc capability that mint_heap_scope takes.  The row stays
// empty, because a tag of a scope mint has the empty row: its door takes the
// authority of its scope itself (ScopeMintableTag of
// foundation/permissions/Permission.h).  So a mint of the permission takes
// no context.  The one door that mints the permission on a scope brand is
// HeapScopeDoor.
struct Owner final {
    using permission_row = ::foundation::effects::Row<>;
    using scope_door = detail::HeapScopeDoor;
};

}  // namespace heap_tag

template <::foundation::brand::IsBrand Brand>
class HeapScope;
template <::foundation::brand::IsBrand Brand>
class HeapPlace;

}  // namespace foundation::heap

namespace foundation::core {

// The door of a HeapScope to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and HeapScope is its
// one friend.  The invariant: only HeapScopeDoor builds a scope, from the
// heap of the calling thread and the permission of its owner on the scope
// brand, and the scope lives in the frame of the mint.  So the scope lends
// that heap to itself with the scope brand.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class HeapScopeRefDoor final : ::foundation::NoObject<HeapScopeRefDoor> {
    template <::foundation::brand::IsBrand Brand>
    friend class ::foundation::heap::HeapScope;
    template <::foundation::brand::IsBrand Brand>
    friend class ::foundation::heap::HeapPlace;

    // The heap of a scope, or its front, as a Ref of the scope brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace foundation::alloc::detail {

// The door of a HeapScope to the fast paths of a heap (the raw doors and the
// erased mark of foundation/alloc/HeapFront.h).  Its members are
// private, and HeapScope is its one friend.  The invariant: a HeapScope
// gives each word of an allocation as a LocalBlock of its brand, and gives
// back only the address of a LocalBlock of its brand, which an allocation of
// the heap of the scope gave with the class of the block.  The move of the
// block into the frame of the release empties each other name of it.  So the
// word is the first byte of a slot of its class, released one time, and the
// bin needs no erased mark.  A home owner row of utils/rule-table.txt keeps
// this definition in this header.
class LocalBlockDoor final : ::foundation::NoObject<LocalBlockDoor> {
    template <::foundation::brand::IsBrand Brand>
    friend class ::foundation::heap::HeapScope;
    template <::foundation::brand::IsBrand Brand>
    friend class ::foundation::heap::HeapPlace;

    // The front of the heap, for the handle of a place.
    [[nodiscard, gnu::always_inline]] static HeapFront& front_of_(HeapState& heap) noexcept { return heap.front_; }

    // One block of the class from the bin of the class of a place.
    [[nodiscard, gnu::always_inline]] static AddressWord allocate_(HeapFront& front, SizeClass size_class) noexcept {
        return front.allocate(size_class);
    }

    // The block of a place back into the bin of its class, in the heap that the
    // cell of the calling thread names, with no read of its owner entry and with no
    // erased mark.
    [[gnu::always_inline]] static void release_own_(SizeClass size_class, AddressWord block) noexcept {
        current_front().release_local_(size_class, block);
    }

    // One block of the class from the bin of the class.
    [[nodiscard, gnu::always_inline]] static AddressWord allocate_(HeapState& heap, SizeClass size_class) noexcept {
        return heap.front_.allocate(size_class);
    }

    // The block back into the bin of its class, with no erased mark.
    [[gnu::always_inline]] static void release_(HeapState& heap, SizeClass size_class, AddressWord block) noexcept {
        heap.front_.release_local_(size_class, block);
    }
};

}  // namespace foundation::alloc::detail

namespace foundation::heap {

// One block of a class of the heap from the heap of the scope of Brand (THE
// SCOPE).  Only a scope makes one, and only the release of a scope of the
// same brand takes it.  The block owes its consume (owes_consume of
// foundation/Linear.h): the release is its one consumer, and no drop door
// ends it, so no path leaves a block that the heap counts as given out.
template <::foundation::alloc::SizeClass Class, ::foundation::brand::IsBrand Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]][[= ::foundation::transfer::not_shareable{}]]
    LocalBlock final {
public:
    using brand_type = Brand;

    LocalBlock(LocalBlock const&) = delete("a block has one owner: two owners would release it two times");
    LocalBlock& operator=(LocalBlock const&) = delete("a block has one owner");

    // A move gives the block to the target and leaves the source with none, so
    // the old name of a moved block releases nothing: the release ends the
    // process (the release of HeapScope).  The rule use-after-move does not see
    // each such name, as a second reference parameter that names one object.
    // A self move keeps the block.  The move is user-provided, so the ABI
    // passes a block by value in memory.
    [[nodiscard]] constexpr LocalBlock(LocalBlock&& other) noexcept : address_{other.address_} {
        other.address_ = ::foundation::alloc::AddressWord{};
    }
    constexpr LocalBlock& operator=(LocalBlock&& other) noexcept {
        ::foundation::alloc::AddressWord const taken = other.address_;
        other.address_ = ::foundation::alloc::AddressWord{};
        address_ = taken;
        return *this;
    }
    ~LocalBlock() = default;

    // The first byte of the block, as a number that no path reads through.
    [[nodiscard]] constexpr ::foundation::alloc::AddressWord address() const noexcept { return address_; }

private:
    friend class HeapScope<Brand>;

    [[nodiscard]] constexpr explicit LocalBlock(::foundation::alloc::AddressWord address) noexcept
        : address_{address} {}

    // Ends the block after its release gave the address back to the bin: the
    // consume of the release (HeapScope::release).
    constexpr void end_released_() && noexcept {}

    ::foundation::alloc::AddressWord address_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The place of the storage of an open scope, which place() of the scope gives (the
// local box).  A copy names the same scope, so a mint takes the place by value.
template <::foundation::brand::IsBrand Brand>
class [[nodiscard]][[= ::foundation::core::allocation_place{}]][[= ::foundation::transfer::not_sendable{}]]
                   [[= ::foundation::transfer::not_shareable{}]] HeapPlace final {
public:
    using brand_type = Brand;
    // The scope serves the layouts of its bins, and the heap serves each other layout:
    // one past the largest slot, and each one of a build with the allocator of a
    // sanitizer (PartOfTheHeap of foundation/core/Storage.h).
    using other_blocks_place = ::foundation::core::Alloc;

    constexpr HeapPlace(HeapPlace const& other) noexcept : front_{other.front_} {}
    HeapPlace& operator=(HeapPlace const&) = delete("a place names the heap of one scope");
    ~HeapPlace() = default;

    // The front of the heap of the scope, whose doors are private.
    [[nodiscard]] constexpr ::foundation::core::Ref<::foundation::alloc::HeapFront, Brand>
    storage_handle() const noexcept {
        return front_;
    }

private:
    friend class HeapScope<Brand>;
    friend class ::foundation::core::detail::PlaceDoor;

    using Front = ::foundation::core::Ref<::foundation::alloc::HeapFront, Brand>;
    using Door = ::foundation::alloc::detail::LocalBlockDoor;

    explicit HeapPlace(::foundation::alloc::HeapState& heap) noexcept
        : front_{::foundation::core::HeapScopeRefDoor::lend_<Brand>(Door::front_of_(heap))} {}

    // The storage of the facts from the bin of the class.  Complexity: O(1), seven
    // instructions before a block of the bin.
    template <::foundation::core::detail::ConstantStorage Facts>
    [[nodiscard, gnu::always_inline]] static void* place_take_(Front const& front) noexcept {
        return __builtin_bit_cast(void*,
                                  Door::allocate_(*front, ::foundation::core::detail::found_inline_class_<Facts>()));
    }
    // The storage of the facts back into the bin of the calling thread, with no read
    // of its owner entry (the three facts of the local box).  Complexity: O(1), the
    // read of the cell and seven instructions into a bin with room.
    template <::foundation::core::detail::ConstantStorage Facts>
    [[= ::foundation::core::free_door{}]] [[gnu::always_inline]] static void place_give_(void* storage) noexcept {
        Door::release_own_(::foundation::core::detail::found_inline_class_<Facts>(),
                           __builtin_bit_cast(::foundation::alloc::AddressWord, storage));
    }

    Front front_;
};

// A Box in the place of a scope (the local box).
template <class T, ::foundation::brand::IsBrand Brand>
using LocalBox = ::foundation::core::Box<T, HeapPlace<Brand>>;

// The scope of the heap of the calling thread (the scope).  The scope cannot
// move, and its destructor is the door that ends the permission it holds.
template <::foundation::brand::IsBrand Brand>
class[[= ::foundation::transfer::not_sendable{}]][[= ::foundation::transfer::not_shareable{}]]
     [[= ::foundation::linear::scope_end_door{}]] HeapScope final {
public:
    using brand_type = Brand;

    HeapScope(HeapScope const&) = delete("a scope names the heap of its thread for the body of its mint");
    HeapScope& operator=(HeapScope const&) = delete("a scope names one heap for the body of its mint");
    HeapScope(HeapScope&&) = delete("a scope lives in the frame of its mint, and the body takes it by reference");
    HeapScope& operator=(HeapScope&&) = delete("a scope names one heap for the body of its mint");
    ~HeapScope() = default;

    // One block of the class from the bin of the class.  Complexity: O(1),
    // the seven instructions of the fast path of the allocation of
    // foundation/alloc/HeapState.h.
    template <::foundation::alloc::SizeClass Class>
    [[nodiscard, gnu::always_inline]] LocalBlock<Class, Brand> allocate() noexcept {
        return LocalBlock<Class, Brand>{::foundation::alloc::detail::LocalBlockDoor::allocate_(*heap_, Class)};
    }

    // The block back into the bin of its class, with no read of its owner
    // entry.  The block moves into the frame first, so the old name holds none
    // after the call, and a block that a move emptied ends the process: the
    // release of a second name would give one block to two owners.  The test
    // is a fatal invariant, because a precondition is only an assumption under
    // the ignore semantic.  It comes after the store into the bin, so a loop of
    // pairs keeps head in a register, and no code reads the bin before it.  The
    // test also stays after an inlined allocation.  A bin holds no word 0 in
    // code that ships (the raw doors of foundation/alloc/HeapFront.h), so the
    // test reads only the block that a move emptied.  The release is the local release, which
    // sets no erased mark (LocalBlockDoor), so a flush of a bin of blocks of
    // scopes skips the checks of each block.  Complexity: O(1), the seven
    // instructions of the fast path of the release, and one test with one
    // branch.
    template <::foundation::alloc::SizeClass Class>
    [[gnu::always_inline]] void release(LocalBlock<Class, Brand>&& block) noexcept {
        LocalBlock<Class, Brand> held{std::move(block)};
        ::foundation::alloc::detail::LocalBlockDoor::release_(*heap_, Class, held.address_);
        CRUCIBLE_FATAL_INVARIANT(held.address_ != ::foundation::alloc::AddressWord{});
        std::move(held).end_released_();
    }

    // A named block stays with the caller, so a release of it would leave a
    // second name for a released block.
    template <::foundation::alloc::SizeClass Class>
    void release(LocalBlock<Class, Brand>&) = delete("the release takes the block that the caller gives up: pass it "
                                                     "with std::move");

    // The place of an owner that ends in the scope: a mint of an owner takes it in
    // place of the allocation capability.
    [[nodiscard]] HeapPlace<Brand> place(this HeapScope const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return HeapPlace<Brand>{*self.heap_};
    }
    void place(this HeapScope const&& self) =
        delete("the place of a temporary scope names a heap after the scope ended: take it from the scope of the body");

    // The counts of the heap of the scope (the census of
    // foundation/alloc/HeapState.h).
    [[nodiscard]] ::foundation::alloc::HeapCensus census() const noexcept { return heap_->census(); }

    // Gives each block of each bin of the heap back to its slab.
    void flush_bins() noexcept { heap_->flush_bins(); }

private:
    friend class detail::HeapScopeDoor;

    HeapScope(::foundation::alloc::HeapState& heap,
              ::foundation::permissions::Permission<heap_tag::Owner, Brand>&& owner) noexcept
        : heap_{::foundation::core::HeapScopeRefDoor::lend_<Brand>(heap)}, owner_{std::move(owner)} {}

    ::foundation::core::Ref<::foundation::alloc::HeapState, Brand> heap_;
    [[no_unique_address]] ::foundation::permissions::Permission<heap_tag::Owner, Brand> owner_;
};

// The arguments of mint_heap_scope: a body that takes the scope by reference
// with no throw, holds no linear value by value (HoldsNoLinearValue of
// foundation/Linear.h), stores no borrow outside the scope
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h), and gives a value
// that holds no value of the brand (LeavesScope of
// foundation/core/ScopeMint.h), as the comment on the scope at the top of this
// header tells.  The mint calls the body, and a call is no consume.
template <class Brand, class Body>
concept CanMintHeapScope =
    ::foundation::brand::IsBrand<Brand> && ::foundation::linear::LentNothrowCall<Body&&, HeapScope<Brand>&>
    && ::foundation::linear::HoldsNoLinearValue<Body> && ::foundation::core::StoresNoBorrowOutside<Body>
    && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, HeapScope<Brand>&>>
    && ::foundation::core::LeavesScope<::foundation::linear::lent_result_t<Body&&, HeapScope<Brand>&>, Brand>;

namespace detail {

// The result of mint_heap_scope: the result of the body, as a value.
template <class Body, class Brand>
using heap_scope_result_t = std::decay_t<::foundation::linear::lent_result_t<Body&&, HeapScope<Brand>&>>;

}  // namespace detail

// The mint of a heap scope.  HeapScopeDoor names it as its one friend, and
// this header defines it after the door.
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintHeapScope<Fresh, Body>)
[[nodiscard]] foundation::core::scope_result_t<Fresh, detail::heap_scope_result_t<Body, Fresh>>
mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) noexcept;

namespace detail {

// The scope door of heap_tag::Owner (the scope mint of
// foundation/permissions/Permission.h): it builds the key of the scope mint,
// and the one caller gives it the scope brand of its own call.  The door is
// private, and mint_heap_scope is its one friend, so no other code opens a
// scope of a brand that it names.
class HeapScopeDoor final : ::foundation::NoObject<HeapScopeDoor> {
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && CanMintHeapScope<Fresh, Body>)
    friend foundation::core::scope_result_t<Fresh, detail::heap_scope_result_t<Body, Fresh>>
    foundation::heap::mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) noexcept;

    template <::foundation::brand::IsBrand Brand>
    [[nodiscard]] static HeapScope<Brand> open(::foundation::alloc::HeapState& heap) noexcept {
        ::foundation::permissions::scope_mint_key<heap_tag::Owner> const key{};
        return HeapScope<Brand>{heap, ::foundation::permissions::mint_scope_permission<heap_tag::Owner, Brand>(key)};
    }
};

}  // namespace detail

// Calls body with the scope of the heap of the calling thread, which holds
// the permission of its owner on the scope brand of this call site, and gives
// the result of body.  A thread on the sentinel claims its heap first.  The
// capability is the authority to allocate, and the scope holds no copy of it.
// The pack refuses each explicit argument, so no caller names the brand.
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && CanMintHeapScope<Fresh, Body>)
foundation::core::scope_result_t<Fresh, detail::heap_scope_result_t<Body, Fresh>>
mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) noexcept {
    ::foundation::alloc::HeapState& heap = ::foundation::alloc::thread_heap(capability);
    // The lend of the scope: a detach of the heap while it is open ends the
    // process (the life of a heap of foundation/alloc/HeapState.h).
    auto const lend = heap.lend_to_scope();
    HeapScope<Fresh> scope = detail::HeapScopeDoor::open<Fresh>(heap);
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), scope);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (HoldsNoLinearValue of foundation/Linear.h).  The
// overload tests no call, as the twin of call_lent does.
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (!::foundation::linear::HoldsNoLinearValue<Body>)
void mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason.
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ::foundation::linear::HoldsNoLinearValue<Body>
             && ::foundation::linear::LentCall<Body&&, HeapScope<Fresh>&>
             && (!::foundation::core::StoresNoBorrowOutside<Body>)
void mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body whose result holds a value of the scope brand binds to this overload, so the
// refusal gives its reason (LeavesScope of foundation/core/ScopeMint.h).
template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && ::foundation::linear::HoldsNoLinearValue<Body> && ::foundation::core::StoresNoBorrowOutside<Body>
             && ::foundation::linear::LentNothrowCall<Body&&, HeapScope<Fresh>&>
             && (!::foundation::core::LeavesScope<::foundation::linear::lent_result_t<Body &&, HeapScope<Fresh>&>,
                                                  Fresh>)
void mint_heap_scope(::foundation::core::Alloc const& capability, Body&& body) =
    delete("the result of the body holds a box, a block or the place of the scope, and each of them ends with the "
           "scope: give a plain value, or mint a Box with the allocation capability when the object must live longer");

}  // namespace foundation::heap
