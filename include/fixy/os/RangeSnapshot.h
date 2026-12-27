#pragma once

// The snapshot of a range of memory: the bytes of some whole pages of the
// process, which a test can put back again and again.
//
//   mint_range_snapshot(ctx, range)
//                    keeps the present bytes of the range, or gives the step
//                    that the kernel refused
//   snapshot.rewind()
//                    puts each byte of the range back as it was at the mint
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
//   The mint writes the range into a file in memory with no name, and maps
//   the file private over the range (MAP_PRIVATE and MAP_FIXED).  The bytes
//   and the addresses stay the same.  From then on, the first write to a page
//   makes a copy of that page, and rewind() drops the copies
//   (MADV_DONTNEED).  So a rewind costs a time that is linear in the pages
//   written since the last one, and not in the size of the range.
//
// Range
//   The range has whole pages of private memory that the process can read and
//   write.  An address or a size that is no multiple of the page size, a size
//   of zero, an end that wraps and a range with the frame of the mint give
//   einval with no call.  The door cannot see the other rules, and the caller
//   holds them:
//     - The range holds no part of a stack that runs, no thread-local block
//       of a running thread and no byte that the door itself uses.
//     - No other thread writes the range during the mint or a rewind.  A
//       write between the two steps of the mint is lost.
//     - The range is no shared map.  The private map takes its place, and the
//       other processes then see no later write.
//     - The range holds no byte of a block of the allocator.  The purge of the
//       allocator drops the pages of a free block and counts them as zero, but
//       the pages of this range then read the bytes of the file.
//   A rewind changes objects that the compiler knows.  The call stands in a
//   source file, so the compiler reads each object of the range again after
//   it, apart from a const one.
//
// Owner
//   The object is the right to rewind the range.  It moves and does not copy.
//   Its end changes no byte: the range keeps its map and its present bytes
//   until the process ends, because the first map of the range is gone.  A
//   second snapshot of the same range keeps the bytes of its own time, and a
//   rewind of the first one then gives these bytes too.  So a caller ends the
//   first snapshot before it takes the second one.
//
//   The object of a range must outlive each rewind.  The snapshot keeps the
//   address as a number, so no type tells that the object ended, and a rewind
//   then changes what lies there.
//
// Refusal
//   A refused range, file or copy leaves the range as it was, and the mint
//   gives the step and the error.  A refused map ends the process.  The
//   manual of mmap does not say that the first map of the range is still there
//   after a failure of MAP_FIXED, so no caller could go on.
//
// The calls are memfd_create, write, mmap, madvise and close, each with the
// grant key of the call (fixy/os/GrantKey.h).  Their bodies are in
// src/fixy/os/RangeSnapshot.cpp, and the door includes no header of the
// kernel.

#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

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
    file,
    copy,
};
struct SnapshotRefusal final {
    SnapshotStep step = SnapshotStep::range;
    ::foundation::os::Errno error{};
};

// The keys of the calls of a mint, and the key of a rewind.
using SnapshotKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::write,
                        ::fixy::atom::syscall::SyscallId::mmap, ::fixy::atom::syscall::SyscallId::close>;
using RewindKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::madvise>;

namespace detail {

// Puts the private map of a copy over the range (the mechanism).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, SnapshotRefusal>
keep_range(SnapshotKeys keys, PageRange range) noexcept;

// Drops the changed pages of the range.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rewind_range(RewindKey key, PageRange range) noexcept;

}  // namespace detail

// A context that can take a snapshot: it owns Test, and its row admits each
// call of the door.
template <class Ctx>
concept CtxTakesSnapshots = ::foundation::effects::IsCtx<Ctx>
                         && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::memfd_create, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::write, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::mmap, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::close, Ctx>
                         && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::madvise, Ctx>;

class SnapshotDoor;

// The right to put a range back (the owner).  A moved-from object names the
// empty range, and its rewind does nothing.
class [[nodiscard]] RangeSnapshot final {
public:
    RangeSnapshot(RangeSnapshot&& other) noexcept : key_{other.key_}, range_{other.range_} {
        other.range_ = PageRange{};
    }
    RangeSnapshot(RangeSnapshot const&) = delete("a second owner would rewind the range behind the first one");
    RangeSnapshot&
    operator=(RangeSnapshot const&) = delete("a second owner would rewind the range behind the first one");
    RangeSnapshot& operator=(RangeSnapshot&&) = delete("a snapshot names one range for its life");
    ~RangeSnapshot() = default;

    // Puts each byte of the range back as it was at the mint.  Complexity:
    // linear in the pages that a write changed since the mint or the last
    // rewind.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    rewind() const noexcept {
        if (range_ == PageRange{}) return ::foundation::core::Unit{};
        return detail::rewind_range(key_, range_);
    }

    [[nodiscard]] PageRange range() const noexcept { return range_; }

private:
    constexpr RangeSnapshot(RewindKey key, PageRange range) noexcept : key_{key}, range_{range} {}

    friend class SnapshotDoor;

    RewindKey key_;
    PageRange range_{};
};

template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, SnapshotRefusal> mint_range_snapshot(Ctx const& ctx,
                                                                                             PageRange range) noexcept;

// The one maker of a RangeSnapshot.  Its member is private, and its one
// friend is mint_range_snapshot, which calls it only after the map.  No
// object of the class exists.
class SnapshotDoor final : ::foundation::NoObject<SnapshotDoor> {
    [[nodiscard]] static constexpr RangeSnapshot make_(RewindKey key, PageRange range) noexcept {
        return RangeSnapshot{key, range};
    }

    template <class Ctx>
        requires CtxTakesSnapshots<Ctx>
    friend auto ::fixy::snapshot::mint_range_snapshot(Ctx const& ctx, PageRange range) noexcept
        -> ::foundation::core::Result<RangeSnapshot, SnapshotRefusal>;
};

// Keeps the present bytes of the range, or gives the step that was refused
// (the refusal).  Complexity: linear in the bytes of the range.
template <class Ctx>
    requires CtxTakesSnapshots<Ctx>
[[nodiscard]] ::foundation::core::Result<RangeSnapshot, SnapshotRefusal> mint_range_snapshot(Ctx const& ctx,
                                                                                             PageRange range) noexcept {
    SnapshotKeys const keys =
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::write,
                                ::fixy::atom::syscall::SyscallId::mmap, ::fixy::atom::syscall::SyscallId::close>(ctx);
    RewindKey const rewind = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::madvise>(ctx);
    return detail::keep_range(keys, range).map([rewind, range](::foundation::core::Unit) noexcept {
        return SnapshotDoor::make_(rewind, range);
    });
}

}  // namespace fixy::snapshot
