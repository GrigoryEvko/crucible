#pragma once

// A box of cells in a region that a child of fork() reads as zeros
// (WipeOnForkRegion of foundation/os/PageSource.h).
//
//   WipeOnForkCells<T>          a class of cells that a child reads at T{}
//   map_wipe_on_fork_box<T>()   the box of T{} in a new region
//   *box, box->cell             the cells, which each holder of the box
//                               reaches
//
// The cells of an owner that a child must read empty, such as the slots of a
// stash and the words of a demand, live in such a box.  T{} reads zero at
// each depth (ZeroImage of foundation/reflect/ZeroImage.h), so the zero pages
// of a child hold T{}, and the child reads each cell at its value of T{}
// with no hook of a fork.  A cell whose T{} holds a word other than zero,
// such as an Option of a niche whose empty word is not zero, fails the gate.
// The end of the box ends T and then unmaps the region.  In a child T{} holds
// no value of the parent, so its end there ends no such value.  T is
// synchronized (foundation/Transfer.h): each part is
// a cell that many threads write at the same time, so the box lends T to
// each holder of a box of const.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It issues no
// system call of its own.

#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::os {

// A class of cells that a child of fork() reads at T{}: its zero image is
// T{}, its end does nothing, and many threads write it at the same time.
template <class T>
concept WipeOnForkCells = ::foundation::reflect::ZeroImage<T> && std::is_nothrow_destructible_v<T>
                       && std::is_nothrow_default_constructible_v<T> && ::foundation::transfer::Synchronized<T>;

template <WipeOnForkCells T>
class WipeOnForkBox;

template <WipeOnForkCells T>
[[nodiscard]] core::Result<WipeOnForkBox<T>, Errno> map_wipe_on_fork_box(core::Alloc alloc) noexcept;

// The box of the cells T in a region that a child reads as zeros.  The box
// moves, and the source then holds no cells.  It does not copy.
template <WipeOnForkCells T>
class [[nodiscard]] WipeOnForkBox final {
public:
    WipeOnForkBox(WipeOnForkBox&& other) noexcept
        : region_{static_cast<WipeOnForkRegion&&>(other.region_)}, cells_{other.cells_} {
        other.cells_ = nullptr;
    }
    WipeOnForkBox(WipeOnForkBox const&) = delete("a box has one owner, because its region unmaps the cells");
    WipeOnForkBox& operator=(WipeOnForkBox const&) = delete("a box has one owner, because its region unmaps the cells");
    WipeOnForkBox& operator=(WipeOnForkBox&&) = delete("a box owns one region for its life and takes no other region");

    // Ends T, then the region unmaps.  In a child the cells read T{}, so the
    // end of T ends no value of the parent.
    ~WipeOnForkBox() {
        if (cells_ != nullptr) cells_->~T();
    }

    // The cells, which each holder of the box writes through their atomic
    // operations (the box).  A box that moved out holds no cells, and a read
    // of it ends the process.
    [[nodiscard]] T& operator*() const& noexcept { return *held_(); }
    [[nodiscard]] T* operator->() const& noexcept { return held_(); }
    T& operator*() const&& = delete("the cells of a temporary box are unmapped at the end of the full expression");
    T* operator->() const&& = delete("the cells of a temporary box are unmapped at the end of the full expression");

private:
    [[nodiscard]] T* held_() const noexcept {
        if (cells_ == nullptr) [[unlikely]] {
            core::fatal("a read of the cells of a WipeOnForkBox that moved out: the box holds no region");
        }
        return cells_;
    }

    template <WipeOnForkCells Cells>
    friend core::Result<WipeOnForkBox<Cells>, Errno> map_wipe_on_fork_box(core::Alloc alloc) noexcept;

    WipeOnForkBox(WipeOnForkRegion&& region, T* cells) noexcept
        : region_{static_cast<WipeOnForkRegion&&>(region)}, cells_{cells} {}

    WipeOnForkRegion region_;
    T* cells_ = nullptr;
};

// Maps a region of whole pages that holds T, advises MADV_WIPEONFORK, and
// builds T{} at its first byte (the box).  A refused map or advice gives its
// error.  The region starts at a page, so it meets the alignment of T up to
// a page.  Complexity: two system calls and the build of T{}.
template <WipeOnForkCells T>
[[nodiscard]] core::Result<WipeOnForkBox<T>, Errno> map_wipe_on_fork_box(core::Alloc alloc) noexcept {
    static_assert(alignof(T) <= 4096, "the cells of a WipeOnForkBox align to at most a page of 4 KiB");
    CRUCIBLE_TRY(region, map_wipe_on_fork_region(alloc, ByteCount{sizeof(T)}));
    std::uint8_t* const first = first_of_(core::detail::BaseLayerRead{}, region.bytes());
    T* const cells = ::new(static_cast<void*>(first)) T{};
    return WipeOnForkBox<T>{static_cast<WipeOnForkRegion&&>(region), cells};
}

}  // namespace foundation::os
