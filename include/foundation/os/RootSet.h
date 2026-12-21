#pragma once

// The root set of the base: the directories beneath which the doors of a path
// resolve a path of a caller.
//
//   RootSet          the owner of the roots of a process: for each root, its
//                    path, the word of its rights, and the open number of its
//                    directory or the error of its open
//   RootSetRef       the borrow of a set, which counts as one open lend of the
//                    set until its end
//   HostRoot         the fixed roots of each set: proc, dev, sys and tmp
//   RootSlot         the place of a root in a set
//   RootRightsWord   the rights of a root as a word, which fixy/os/Fs.h reads
//                    back as a RightSet
//   RootPlanId       the plan that a set comes from, so a key of one plan
//                    names no root of another set
//   RootRefusal      why no root of a set takes a path
//   RootSetDoor      the one door that makes a set, declared here and defined
//                    in fixy/os/Fs.h
//
// Owner
//   A set is Pinned, so each borrow reaches the set at one address for its
//   life.  The constructor is private, and its one friend is RootSetDoor,
//   which makes a set only for the mint of an Init context and the mint of a
//   test in fixy/os/Fs.h.  The first slots
//   of a set hold the host roots, in the order of HostRoot, and the roots of
//   the plan follow them.  The numbers of the roots close only at the end of
//   the set, so the number that a borrow reads stays the number of its root
//   for the life of the borrow.
//
// Borrow
//   set.ref() gives a RootSetRef.  The borrow holds one lend of the lend count
//   of the set (foundation/core/LendCount.h) from its make to its end, and a
//   copy of a borrow opens a lend of its own.  The end of a set while a lend
//   is open ends the process in each build, so a borrow that outlives its set
//   is loud and is no read of a closed number.  The count takes atomic steps,
//   because a borrow can cross threads.  A match reads the set and moves no
//   count.  A borrow has no assignment, so it names one set for its life.
//
// Match
//   match(path, needed) finds the root whose path holds the most parts of
//   path, on a part boundary.  The path and each root path are canonical: one
//   slash between two parts, no part "." or "..", and no slash at the end.
//   The locate of fixy/os/Fs.h gives a canonical path, and the mint makes each
//   root path canonical.  A path under no root gives outside_every_root, a
//   root whose open failed gives root_absent, and a root that lacks a right of
//   needed gives lacks_rights.  The part beneath the root has no slash at its
//   start, so an open beneath the number of the root reads it as a relative
//   path.  Complexity: linear in the count of the roots times the size of the
//   path.
//
// The door file src/foundation/os/RootSet.cpp ends a set and closes its
// numbers through the raw primitive of foundation/os/Syscall.h.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::os {

// The fixed roots of each set, in the order of their slots.
enum class HostRoot : std::uint8_t {
    // /proc, for a read.
    proc,
    // /dev, for a read.
    dev,
    // /sys, for a read.
    sys,
    // The temporary directory of the host: the checked path of TMPDIR, or
    // /tmp.
    tmp,
};

// The count of the host roots, and the largest count of the roots of a plan.
inline constexpr std::size_t kHostRoots = 4;
inline constexpr std::size_t kMaxPlannedRoots = 16;

// The count of the slots of a set.
inline constexpr std::size_t kRootSlots = kHostRoots + kMaxPlannedRoots;

// The place of a root in a set.
using RootSlot = core::Index<kRootSlots>;

// The slot of the host root root.
[[nodiscard]] constexpr RootSlot slot_of(HostRoot root) noexcept {
    switch (root) {
        case HostRoot::proc:
            return RootSlot{core::index<0>()};
        case HostRoot::dev:
            return RootSlot{core::index<1>()};
        case HostRoot::sys:
            return RootSlot{core::index<2>()};
        case HostRoot::tmp:
        default:
            return RootSlot{core::index<3>()};
    }
}

// The rights of a root as a word.  fixy/os/Fs.h writes the bits of a RightSet
// into it and reads them back.
enum class RootRightsWord : std::uint64_t {
};

// True when the rights held hold each right of needed.
[[nodiscard]] constexpr bool holds_rights(RootRightsWord held, RootRightsWord needed) noexcept {
    return (std::to_underlying(held) & std::to_underlying(needed)) == std::to_underlying(needed);
}

// The plan that a set comes from.  The value zero names no plan: a key of a
// host root carries it, because each set holds the host roots.
enum class RootPlanId : std::uint64_t {
};

// The largest count of the characters of the path of a root, the bound of the
// path of a directory of a reserved argument (kDirectoryPathBytes of
// fixy/os/Args.h).
inline constexpr std::size_t kRootPathBytes = 1024;

// The canonical path of a root.
using RootPath = AbsolutePathText<kRootPathBytes>;

// Why no root of a set takes a path (the match).
enum class RootRefusal : std::uint8_t {
    // No root holds the path.
    outside_every_root,
    // The root that holds the path lacks a right that the caller needs.
    lacks_rights,
    // The open of the root that holds the path failed.
    root_absent,
};

// The error of a door that gives an Errno for refusal: exdev for a path
// under no root, as an open beneath a directory gives for a path that leaves
// it, eacces for a root that lacks a right, and enoent for a root whose open
// failed.
[[nodiscard]] constexpr Errno error_of(RootRefusal refusal) noexcept {
    switch (refusal) {
        case RootRefusal::outside_every_root:
            return Errno::exdev;
        case RootRefusal::lacks_rights:
            return Errno::eacces;
        case RootRefusal::root_absent:
        default:
            return Errno::enoent;
    }
}

// One root of a set: its canonical path, the word of its rights, and the open
// number of its directory or the error of its open.
struct RootEntry {
    RootPath path{};
    RootRightsWord rights{};
    core::Result<OpenNumber, Errno> opened{core::err(Errno::enoent)};
};

// The roots of a set, the host roots first: an array of kRootSlots entries and
// the count of the entries in use.  An entry holds a Result, and a sum holds
// the tag of its alternative, so the entries stand in an array and not in the
// union of a FixedList.  Complexity: each door is one step.
class RootEntries final {
public:
    // Puts entry after the last entry, or gives false when each slot holds an
    // entry.
    [[nodiscard]] constexpr bool append(RootEntry const& entry) noexcept {
        for (RootSlot const slot : RootSlot::check(count_)) {
            entries_.set(slot, entry);
            ++count_;
            return true;
        }
        return false;
    }

    // The count of the entries in use.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return count_; }

    // True when slot holds an entry in use.
    [[nodiscard]] constexpr bool holds(RootSlot slot) const noexcept { return slot.raw() < count_; }

    // The entry at slot.  A slot at or past size() holds the empty entry: the
    // path "/", no right, and the error enoent.
    [[nodiscard]] constexpr RootEntry const& at(RootSlot slot) const& noexcept { return entries_.at(slot); }
    void at(RootSlot slot) const&& = delete("an entry of temporary roots dangles at the end of the full expression");

private:
    core::FixedArray<RootEntry, kRootSlots> entries_{};
    std::size_t count_ = 0;
};

// The root that a match finds: its slot and the offset of the part of the
// path beneath it.  An offset at the size of the path names the root itself.
struct RootMatch {
    RootSlot slot{core::index<0>()};
    std::size_t part_offset = 0;
};

// The door that makes a set, declared here and defined in fixy/os/Fs.h.
class RootSetDoor;

class RootSetRef;

// The brand of the Ref of a borrow to its set.
struct RootSetBrand final {};

// The count of the open lends of a set (the borrow).
using RootLends = core::LendCount<std::uint32_t, core::LendCountStep::atomic>;

// The owner of the roots of a process (the owner).
class RootSet final : ::foundation::Pinned<RootSet> {
public:
    using brand_type = RootSetBrand;

    // Ends the process while a borrow is open, and closes each open number.
    ~RootSet() noexcept;

    // A borrow of the set, which counts as one lend until its end.
    [[nodiscard]] RootSetRef ref(this RootSet const& self CRUCIBLE_LIFETIMEBOUND) noexcept;
    void ref(this RootSet const&& self) = delete("a borrow of a temporary set ends the set while the borrow lives");

private:
    friend class RootSetRef;
    friend class RootSetDoor;

    // The set of the roots entries of the plan plan.  The first kHostRoots
    // entries are the host roots, in the order of HostRoot.
    RootSet(RootPlanId plan, RootEntries&& entries) noexcept;

    RootPlanId plan_{};
    RootEntries entries_{};
    // A borrow of a const set opens a lend, so the count is mutable.
    mutable RootLends lends_{};
};

// The borrow of a set (the borrow).  A borrow moves to another thread, and two
// threads read one borrow at the same time (foundation/Transfer.h).  The walk
// alone refuses both, because the lend refers to the word of the count.  The
// statement rests on three facts, each with its check in the check file of
// this header:
//   1. No thread writes a field of the set after its make.
//   2. The lend count takes atomic steps.
//   3. The end of the set refuses an open lend.
class[[= ::foundation::transfer::sendable{}]][[= ::foundation::transfer::shareable{}]] RootSetRef final {
public:
    // A copy opens a lend of its own on the same set.
    RootSetRef(RootSetRef const& other) noexcept : set_{other.set_}, lend_{set_->lends_.lend()} {}
    RootSetRef& operator=(RootSetRef const&) = delete("a borrow names one set for its life");

    // The plan of the set.
    [[nodiscard]] RootPlanId plan() const noexcept { return set_->plan_; }

    // The count of the roots of the set, the host roots too.
    [[nodiscard]] std::size_t root_count() const noexcept { return set_->entries_.size(); }

    // The open number of the root at slot, the error of its open, or ebadf
    // for a slot that the set does not hold.
    [[nodiscard]] core::Result<OpenNumber, Errno> number_of(RootSlot slot) const noexcept;

    // The word of the rights of the root at slot, or no right for a slot that
    // the set does not hold.
    [[nodiscard]] RootRightsWord rights_of(RootSlot slot) const noexcept;

    // The canonical path of the root at slot, or "/" for a slot that the set
    // does not hold.  The text borrows the set.
    [[nodiscard]] AbsoluteCText path_of(RootSlot slot) const& noexcept;
    void path_of(RootSlot slot) const&& = delete("the path of a temporary borrow dangles at its end");

    // The root of the canonical path path that holds each right of needed
    // (the match).
    [[nodiscard]] core::Result<RootMatch, RootRefusal> match(core::TextView path, RootRightsWord needed) const noexcept;

private:
    friend class RootSet;

    explicit RootSetRef(RootSet const& set) noexcept : set_{core::to(set)}, lend_{set_->lends_.lend()} {}

    core::Ref<RootSet const, RootSetBrand> set_;
    RootLends::Lend lend_;
};

inline RootSetRef RootSet::ref(this RootSet const& self CRUCIBLE_LIFETIMEBOUND) noexcept { return RootSetRef{self}; }

}  // namespace foundation::os
