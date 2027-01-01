#pragma once

// The snapshot of a range of memory: the bytes of some whole pages of the
// process, which a test can put back again and again.
//
//   mint_range_right<^^pages>(ctx)
//                    the one right to the range of an object of the process
//   mint_process_range_right(ctx, range)
//                    the same for memory with no object, such as a segment of
//                    the program
//   mint_range_snapshot(ctx, std::move(right))
//                    maps the memory for a copy of the range, or gives the step
//                    that the kernel refused
//   snapshot.keep()  keeps the present bytes of the range, in place of the ones
//                    before.  The first call closes the range
//   snapshot.admit_write(address)
//                    opens the page of a write that the kernel refused
//   snapshot.rewind()
//                    puts each byte of the range back as it was at the last
//                    keep()
//   std::move(snapshot).open_range()
//                    ends the snapshot, changes no byte of the range, and gives
//                    the right back
//   snapshot.range() the range
//
// Caller
//   A test that runs one program many times from the same first state, such
//   as the model checker of test/model/.  Each mint takes a context that owns
//   Test, so no product code makes a snapshot.  Production code that keeps a
//   state writes it to the Cipher.
//
// Mechanism
//   The first keep() takes the right to write the range away (PROT_READ) and
//   copies the range.  So the first write to a page makes the signal SIGSEGV.  The
//   handler of the caller gives the address of the fault to admit_write(),
//   which opens that one page and remembers it, and the write runs again.
//   From then on the page stays open, and each rewind copies its bytes back.
//   So a rewind makes no system call and no page fault.  It costs the copy of
//   the pages that a write changed since the first keep(), which is about 50 ns
//   for each page, and not a time of the size of the range.
//   A form that drops the changed pages (MADV_DONTNEED) pays a call and a
//   fault for each page again after each rewind, and the cost of both grows
//   with the load of the host.
//
// Range
//   The range has whole pages of private memory that the process can read and
//   write.  An address or a size that is no multiple of the page size, a size
//   of zero, an end that wraps and a range with the frame of the mint give
//   einval with no call.
//   The object of a range is in place for the whole process, so no rewind
//   writes memory of an object that ended.  mint_range_right takes the
//   reflection of the object, and ref_of_static of foundation/core/Ref.h gives
//   the proof.  So the range of a local, of an object of thread storage and of
//   an object with a destructor does not compile.  An object on the heap has
//   no reflection.  A const object does not compile either, because a rewind
//   writes it.
//   The door cannot see the other rules, and the caller holds them:
//     - The range holds no byte that the door itself or the handler uses.
//     - The handler of SIGSEGV stands before the first keep(), and it stays
//       until the end of the snapshot.
//     - No other thread writes the range during a call of the door.
//     - No system call writes the range.  The kernel gives efault for a page
//       that is not open, and it makes no signal.
//     - The range is no shared map, because other processes would see the
//       bytes that a rewind puts back.
//   A rewind changes objects that the compiler knows.  The call stands in a
//   source file, so the compiler reads each object of the range again after
//   it, apart from a const one.
//
// Memory with no object
//   The segments of the program come from the loader as an address and a size,
//   and no type proves a number.  mint_process_range_right takes such a range,
//   and the caller states three facts with the call: the memory stays until the
//   process ends, it holds no part of a stack that runs and no thread-local
//   block of a running thread, and no other right to a part of it is out.
//
// Right
//   A second snapshot of a range would copy the changes of the program as the
//   first state, and its open pages would be closed pages of the first one.  So
//   each range has one RangeRight.  The mint of a snapshot takes it, and only
//   open_range() and a refusal give it back.  A second snapshot thus needs the
//   right that the first one holds.  The right moves and does not copy.
//   An object gives its right one time in the process.  No type tells two calls
//   of one mint apart (fact 2 of foundation/Brand.h), so the door keeps the
//   address of each object that gave a right, at most 64, in one table of the
//   process.  A second call of mint_range_right for the object ends the process,
//   also when the two calls stand in two shared libraries.
//
// Owner
//   The snapshot is the right to rewind the range.  It moves and does not copy.
//   open_range() ends it: the program can write each page again, and the
//   memory of the copy goes back.  A snapshot with no such end keeps both
//   until the process ends, so an object of static storage can hold it, as the
//   engine of the model checker does.  Its right is gone then, so no later
//   snapshot begins on the closed range.
//
//   The handler reaches the snapshot through an object of the caller.  So the
//   caller first puts the snapshot into its place, and then calls keep().  The
//   compiler knows of no handler, and it can move a plain store of the caller
//   behind a later write to the range.  It cannot move the store behind keep(),
//   which gets the address of the snapshot and stands in a source file.  A
//   value of the caller that the handler changes is atomic for the same reason.
//
// Refusal
//   A refused range stays as it was, and the mint gives the step, the error and
//   the right.
//   The mint asks the kernel for the rights to read and write the range, which the
//   range has already.  So a range with a hole is an error of the mint, and not a
//   fault of the first keep().  A page that the kernel does not close or open ends
//   the process, because no rewind and no write could go on.
//
// The calls are mmap and munmap for the memory of the copy, and mprotect, each
// with the grant key of the call (fixy/os/GrantKey.h).  The bodies are in
// src/fixy/os/RangeSnapshot.cpp, and the door includes no header of the
// kernel.

#include <fixy/os/GrantKey.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::snapshot {

// The address of the first byte of a range, as a number.
enum class RangeAddress : std::uint64_t {
};

// Some whole pages of the process (the range).
struct PageRange final {
    RangeAddress first{};
    ::foundation::core::ByteCount size{0};

    friend constexpr bool operator==(PageRange const&, PageRange const&) noexcept = default;
};

class SnapshotDoor;
class RangeSnapshot;

// The one right to take a snapshot of a range (the right).  It is linear, so each
// path gives it to a mint or ends it with drop() of foundation/Linear.h.  After
// that end, no snapshot of the range begins.  A moved-from object names the empty
// range.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]] RangeRight final {
public:
    RangeRight(RangeRight&& other) noexcept : range_{::foundation::core::exchange(other.range_, PageRange{})} {}
    RangeRight(RangeRight const&) =
        delete("a range has one right: a second snapshot takes the right that open_range() of the first one gives");
    RangeRight& operator=(RangeRight const&) =
        delete("a range has one right: a second snapshot takes the right that open_range() of the first one gives");
    RangeRight& operator=(RangeRight&&) = delete("a right names one range for its life");
    ~RangeRight() = default;

    [[nodiscard]] PageRange range() const noexcept { return range_; }

private:
    explicit RangeRight(PageRange range) noexcept : range_{range} {}

    friend class SnapshotDoor;
    friend class RangeSnapshot;

    PageRange range_{};
};

// The step of a mint that the door or the kernel refused (the refusal).
enum class SnapshotStep : std::uint8_t {
    range,
    // The memory of the copy.
    memory,
    // The rights of the range.
    protect,
};
struct SnapshotRefusal final {
    SnapshotStep step = SnapshotStep::range;
    ::foundation::os::Errno error{};
};

// A refused mint, with the right that it did not use.
using RefusedSnapshot = ::foundation::core::Record<SnapshotRefusal, RangeRight>;

// The keys of the calls of a snapshot.
using SnapshotKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::mmap, ::fixy::atom::syscall::SyscallId::munmap,
                        ::fixy::atom::syscall::SyscallId::mprotect>;

// A context that can take a snapshot: it owns Test, and its row admits each
// call of the door.
template <class Ctx>
concept CtxTakesSnapshots = ::foundation::effects::IsCtx<Ctx>
                         && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::mmap, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::munmap, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::mprotect, Ctx>;

// Such a context, with the reflection of a variable.
template <class Ctx, std::meta::info Object>
concept CtxTakesObject = CtxTakesSnapshots<Ctx> && (std::meta::is_variable(Object));

// The right to put a range back (the owner).  A moved-from object names the
// empty range, and its rewind does nothing.
class [[nodiscard]] RangeSnapshot final {
public:
    // The most pages that the writes of a program change in one range.  One more
    // ends the process with the reason.
    static constexpr std::size_t most_open_pages = 1024;

    RangeSnapshot(RangeSnapshot&& other) noexcept
        : keys_{other.keys_},
          range_{::foundation::core::exchange(other.range_, PageRange{})},
          page_bytes_{other.page_bytes_},
          copy_{other.copy_},
          open_pages_{other.open_pages_},
          is_closed_{other.is_closed_} {}
    RangeSnapshot(RangeSnapshot const&) = delete("a second owner would rewind the range behind the first one");
    RangeSnapshot&
    operator=(RangeSnapshot const&) = delete("a second owner would rewind the range behind the first one");
    RangeSnapshot& operator=(RangeSnapshot&&) = delete("a snapshot names one range for its life");
    ~RangeSnapshot() = default;

    // Keeps the present bytes of the range as the ones that a rewind puts back.
    // Complexity: linear in the bytes of the range in the first call, and in the
    // bytes of the open pages in each later one.
    void keep() const noexcept;

    // Opens the page of the address for writes, and remembers it.  False for an
    // address outside of the range and for a page that is open already, so the
    // fault has a different cause.  A handler of a signal can call it.
    // Complexity: linear in the open pages, and one system call.
    [[nodiscard]] bool admit_write(RangeAddress address) const noexcept;

    // Puts each byte of the range back.  A rewind with no keep() before it ends the
    // process.  Complexity: linear in the bytes of the open pages.
    void rewind() const noexcept;

    // Ends the snapshot, and gives the right to the range back (the owner).  The
    // object then names the empty range.  Complexity: two system calls.
    [[nodiscard]] RangeRight open_range() && noexcept;

    [[nodiscard]] PageRange range() const noexcept { return range_; }

private:
    RangeSnapshot(SnapshotKeys keys, PageRange range, ::foundation::core::ByteCount page_bytes,
                  RangeAddress copy) noexcept
        : keys_{keys}, range_{range}, page_bytes_{page_bytes}, copy_{copy} {}

    friend class SnapshotDoor;

    SnapshotKeys keys_;
    PageRange range_{};
    ::foundation::core::ByteCount page_bytes_{0};
    // The memory of the bytes that a rewind puts back, which has the size of the range.
    RangeAddress copy_{};
    // The positions of the open pages in the range.  Mutable, because each door is const: a
    // handler reaches the object through the list of its caller.
    mutable ::foundation::core::FixedList<std::uint32_t, most_open_pages> open_pages_{};
    // True after the first keep().
    mutable bool is_closed_ = false;
};

template <std::meta::info Object, class Ctx>
    requires CtxTakesObject<Ctx, Object>
[[nodiscard]] RangeRight mint_range_right(Ctx const& ctx) noexcept;

template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] RangeRight mint_process_range_right(Ctx const& ctx, PageRange range) noexcept;

template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, RefusedSnapshot> mint_range_snapshot(Ctx const& ctx,
                                                                                             RangeRight right) noexcept;

// The one maker of a RangeRight and of a RangeSnapshot.  Its members are
// private, and its friends are the three mints.  No object of the class exists.
class SnapshotDoor final : ::foundation::NoObject<SnapshotDoor> {
    [[nodiscard]] static RangeRight make_right_(PageRange range) noexcept { return RangeRight{range}; }

    // The same for the range of an object, one time for each address (the right).
    [[nodiscard]] static RangeRight make_first_right_(PageRange range) noexcept;

    // Examines the range and maps the memory for its copy.
    [[nodiscard]] static ::foundation::core::Result<RangeSnapshot, RefusedSnapshot> prepare_(SnapshotKeys keys,
                                                                                             RangeRight right) noexcept;

    template <std::meta::info Object, class Ctx>
        requires CtxTakesObject<Ctx, Object>
    friend auto ::fixy::snapshot::mint_range_right(Ctx const& ctx) noexcept -> RangeRight;
    template <class Ctx>
        requires CtxTakesSnapshots<Ctx>
    friend auto ::fixy::snapshot::mint_process_range_right(Ctx const& ctx, PageRange range) noexcept -> RangeRight;
    template <class Ctx>
        requires CtxTakesSnapshots<Ctx>
    friend auto ::fixy::snapshot::mint_range_snapshot(Ctx const& ctx, RangeRight right) noexcept
        -> ::foundation::core::Result<RangeSnapshot, RefusedSnapshot>;
};

// The one right to the range of the object that the reflection names (the right).
// The range has whole pages when the alignment of the object is a multiple of the
// page size.  A second call for the object ends the process.  Complexity: linear in
// the objects that gave a right.
template <std::meta::info Object, class Ctx>
    requires CtxTakesObject<Ctx, Object>
[[nodiscard]] RangeRight mint_range_right(Ctx const& /*ctx*/) noexcept {
    using Held = [:std::meta::type_of(Object):];
    auto const object = ::foundation::core::ref_of_static<Object>();
    static_assert(!std::is_const_v<Held>, "mint_range_right: a rewind writes the object, and this one is const");
    return SnapshotDoor::make_first_right_(
        PageRange{.first = RangeAddress{__builtin_bit_cast(std::uint64_t, __builtin_addressof(*object))},
                  .size = ::foundation::core::ByteCount{sizeof(Held)}});
}

// The one right to memory with no object, by the statement of the caller (the
// memory with no object).
template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] RangeRight mint_process_range_right(Ctx const& /*ctx*/, PageRange range) noexcept {
    return SnapshotDoor::make_right_(range);
}

// The snapshot of the range of the right, which keeps no byte before its first
// keep(), or the step that was refused (the refusal).  Complexity: two system
// calls.
template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, RefusedSnapshot>
mint_range_snapshot(Ctx const& ctx, RangeRight right) noexcept {
    return SnapshotDoor::prepare_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::mmap, ::fixy::atom::syscall::SyscallId::munmap,
                                ::fixy::atom::syscall::SyscallId::mprotect>(ctx),
        std::move(right));
}

}  // namespace fixy::snapshot
