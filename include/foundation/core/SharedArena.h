#pragma once

// An arena that ends with the last share of it.
//
//   mint_shared_arena<Tag>(alloc, block_size)
//                                  a SharedArena of a named arena tag, with the first share
//   SharedArena<Tag>               the one writer of the arena, and one share of it
//     arena.make<T const>(alloc, args...)
//                                  one T in the arena, as an ArenaKept<T const, Tag> with a share
//                                  of its own (foundation/core/ArenaShare.h)
//     arena.retained_bytes()       the bytes of each block of the arena
//     arena.shares()               the count of the shares, for a test
//
// Use it for objects that some owners keep at the same time, when no type can tell which owner
// ends last.  An example is the kernels of a compile, which many regions name.  When one owner
// surely ends last, a BumpArena in that owner costs no count.
// An object of a shared arena holds no KeptSlot, because make gives no build key.  So no arena owns
// a share of itself through others, and each shared arena ends.
//
// Cost of the end
//   The last share can end on each thread, also on one that must not block.  The end gives each
//   block of the arena back to the heap, and an arena has at most 64 blocks.  A block of at most
//   2 MiB goes onto a bin of the heap.  A block of at most 1 GiB is a span, and its give is a push
//   onto the stack of its class (foundation/alloc/Spans.h).  So the end makes no call of the
//   kernel, and the purger gives the pages back later.
//   Only a block past 1 GiB goes back to the kernel in the end itself, and that can take some
//   hundreds of milliseconds.  Block k holds at least block_size << k bytes, so an arena gets such
//   a block only after it holds about 1 GiB.  A program with such an arena keeps its SharedArena on
//   the thread that can wait, until each other share is gone.
//
// Threads
//   One thread at a time makes objects, because make takes the SharedArena by a reference that is
//   not const.  The ArenaKept that it gives can go to each thread.

#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/ArenaShare.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

template <class Tag, class... Refused, class Marker>
    requires NamedArenaTag<Tag> && NamesNoArgument<Refused...> && AllocationCapability<Marker>
[[nodiscard]] SharedArena<Tag> mint_shared_arena(Marker allocation, ArenaBlockSize block_size) noexcept;

namespace detail {

namespace owner {

struct SharedArenaState;

}  // namespace owner

// The block of a shared arena of each tag: its count, and the arena.  The block keeps the cell of
// its own Box, and the last release opens the cell.  So the storage goes back through the end of a
// Box.
class SharedArenaBlock final : public ArenaShareCount {
public:
    // Writes the address of the block into place, for the SharedArena of the mint.
    explicit SharedArenaBlock(ArenaBlockSize block_size, SharedArenaBlock*& place) noexcept : core_{block_size} {
        place = this;
    }

private:
    template <class Tag>
        requires NamedArenaTag<Tag>
    friend class ::foundation::core::SharedArena;
    friend class ArenaShareCount;

    // The word of a block of the heap, which holds the cell of its own Box and one share.
    [[nodiscard]] static owner::SharedArenaState open_(Alloc allocation, ArenaBlockSize block_size) noexcept;

    // Ends the arena and gives the storage of the block back.
    static void end_(SharedArenaBlock& block) noexcept;

    BumpArenaCore core_;
    BoxCell<SharedArenaBlock, SharedArenaBlock> self_{};
};

namespace owner {

// The word of a SharedArena: its block, or null when it holds none.  Its end gives a share back.
struct SharedArenaState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;

    SharedArenaBlock* block = nullptr;

    [[nodiscard]] static constexpr SharedArenaState emptied(SharedArenaState const& /*state*/) noexcept {
        return SharedArenaState{};
    }
    static void release(SharedArenaState const& state) noexcept {
        if (state.block != nullptr) state.block->release();
    }
};

}  // namespace owner

}  // namespace detail

template <class Tag>
    requires NamedArenaTag<Tag>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] SharedArena final
    : public OwnerCore<detail::owner::SharedArenaState, SharedArena<Tag>> {
    using State = detail::owner::SharedArenaState;
    using Core = OwnerCore<State, SharedArena>;

    template <class OtherTag, class... Refused, class Marker>
        requires NamedArenaTag<OtherTag> && NamesNoArgument<Refused...> && AllocationCapability<Marker>
    friend SharedArena<OtherTag> mint_shared_arena(Marker allocation, ArenaBlockSize block_size) noexcept;

    explicit SharedArena(detail::SharedArenaBlock& block) noexcept : Core{State{&block}} {}

    [[nodiscard]] static SharedArena open_(Alloc allocation, ArenaBlockSize block_size) noexcept {
        return SharedArena{*detail::SharedArenaBlock::open_(allocation, block_size).block};
    }

    [[nodiscard]] detail::SharedArenaBlock& held_() const noexcept {
        if (this->state_.block == nullptr) [[unlikely]] {
            fatal("a SharedArena that holds no arena: the program moved it before");
        }
        return *this->state_.block;
    }

public:
    using brand_type = Tag;

    SharedArena(SharedArena&&) noexcept = default;
    SharedArena& operator=(SharedArena&&) noexcept = default;
    SharedArena(SharedArena const&) = delete("a SharedArena is the one writer of its arena");
    SharedArena& operator=(SharedArena const&) = delete("a SharedArena is the one writer of its arena");
    ~SharedArena() = default;

    // One T that the arguments build in the arena, with one share more of the arena.  The
    // construction is the one write of a T const, so each holder has the same rights from the
    // start.  The share keeps the arena, so the writer can be a temporary.
    // Complexity: the bump of the arena and one atomic addition.
    template <class T, class Marker, class... Args>
        requires KeptObject<T> && CanMakeInArena<std::remove_const_t<T>, Marker, Args...> && ArenaKeeps<T, Tag>
    [[nodiscard]] ArenaKept<T, Tag> make(Marker allocation, Args&&... args) noexcept {
        using Cell = detail::KeptCellOf<T>;
        detail::SharedArenaBlock& block = held_();
        Ref<Cell, Tag> const cell =
            block.core_.template make_<Tag, Cell>(allocation, block, static_cast<Args&&>(args)...);
        cell->take();
        return ArenaKept<T, Tag>{*cell};
    }
    template <class T, class Marker, class... Args>
        requires(!KeptObject<T>)
    void make(Marker allocation, Args&&... args) =
        delete("each owner of a share can use the object on its own thread: name a T const that two threads can read, "
               "or a T that two threads can write at the same time (KeptObject of foundation/core/ArenaShare.h)");

    [[nodiscard]] std::size_t retained_bytes() const noexcept { return held_().core_.retained_bytes_; }
    [[nodiscard]] std::uint64_t shares() const noexcept { return held_().shares(); }
};

template <class Tag, class... Refused, class Marker>
    requires NamedArenaTag<Tag> && NamesNoArgument<Refused...> && AllocationCapability<Marker>
SharedArena<Tag> mint_shared_arena(Marker allocation, ArenaBlockSize block_size) noexcept {
    return SharedArena<Tag>::open_(allocation, block_size);
}

}  // namespace foundation::core
