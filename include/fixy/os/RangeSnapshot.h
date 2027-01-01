#pragma once

// The snapshot of a range of memory: the bytes of some whole pages of the
// process, which a test can put back again and again.
//
//   mint_range_snapshot(ctx, range)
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
//                    ends the snapshot and changes no byte of the range
//   snapshot.range() the range
//   range_of_object(object)
//                    the range of the bytes of one object
//
// Caller
//   A test that runs one program many times from the same first state, such
//   as the model checker of test/model/.  The mint takes a context that owns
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
//   einval with no call.  The door cannot see the other rules, and the caller
//   holds them:
//     - The range holds no part of a stack that runs, no thread-local block
//       of a running thread and no byte that the door itself or the handler
//       uses.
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
// Owner
//   The object is the right to rewind the range.  It moves and does not copy.
//   open_range() ends it: the program can write each page again, and the
//   memory of the copy goes back.  A snapshot with no such end keeps both
//   until the process ends, so an object of static storage can hold it, as the
//   engine of the model checker does.  No second snapshot of a range begins
//   before the end of the first one.
//
//   The handler reaches the snapshot through an object of the caller.  So the
//   caller first puts the snapshot into its place, and then calls keep().  The
//   compiler knows of no handler, and it can move a plain store of the caller
//   behind a later write to the range.  It cannot move the store behind keep(),
//   which gets the address of the snapshot and stands in a source file.  A
//   value of the caller that the handler changes is atomic for the same reason.
//
//   The object of a range must outlive each rewind.  The snapshot keeps the
//   address as a number, so no type tells that the object ended, and a rewind
//   then changes what lies there.
//
// Refusal
//   A refused range stays as it was, and the mint gives the step and the error.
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
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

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

// The range of the bytes of one object.  It has whole pages when the alignment
// and the size of the object are multiples of the page size.
template <class T>
[[nodiscard]] PageRange range_of_object(T const& object) noexcept {
    return PageRange{.first = RangeAddress{__builtin_bit_cast(std::uint64_t, __builtin_addressof(object))},
                     .size = ::foundation::core::ByteCount{sizeof(T)}};
}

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

class SnapshotDoor;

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

    // Ends the snapshot (the owner).  The object then names the empty range.
    // Complexity: two system calls.
    void open_range() && noexcept;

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

template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, SnapshotRefusal> mint_range_snapshot(Ctx const& ctx,
                                                                                             PageRange range) noexcept;

// The one maker of a RangeSnapshot.  Its member is private, and its one
// friend is mint_range_snapshot.  No object of the class exists.
class SnapshotDoor final : ::foundation::NoObject<SnapshotDoor> {
    // Examines the range and maps the memory for its copy.
    [[nodiscard]] static ::foundation::core::Result<RangeSnapshot, SnapshotRefusal> prepare_(SnapshotKeys keys,
                                                                                             PageRange range) noexcept;

    template <class Ctx>
        requires CtxTakesSnapshots<Ctx>
    friend auto ::fixy::snapshot::mint_range_snapshot(Ctx const& ctx, PageRange range) noexcept
        -> ::foundation::core::Result<RangeSnapshot, SnapshotRefusal>;
};

// The snapshot of the range, which keeps no byte before its first keep(), or the
// step that was refused (the refusal).  Complexity: two system calls.
template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, SnapshotRefusal> mint_range_snapshot(Ctx const& ctx,
                                                                                             PageRange range) noexcept {
    return SnapshotDoor::prepare_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::mmap, ::fixy::atom::syscall::SyscallId::munmap,
                                ::fixy::atom::syscall::SyscallId::mprotect>(ctx),
        range);
}

}  // namespace fixy::snapshot
