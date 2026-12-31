#pragma once

// The scoped read of one file: the door opens a file, lends its reads to a
// body, and closes the file after the body.
//
//   with_file_reads(io, block, path, body)
//                  opens the file at path for a read, as read_file of
//                  foundation/os/File.h opens it, gives body a FileReads of
//                  the open file, closes the file, and gives the value of body
//   FileReads::read_into(room)
//                  one read at the offset of the file into the View room: the
//                  count of the bytes, zero at the end of the file, or the
//                  Errno
//   FileReads::read_bytes(alloc, count)
//                  the next count bytes of the file in an array of their own, or
//                  the Errno
//
// Owner
//   FileReads holds the descriptor of the open file.  It does not copy and
//   does not move, and its destructor closes the descriptor, so no descriptor
//   leaves the door and no caller closes one twice.  The body takes the reads
//   by reference.  It holds no linear value by value and stores no borrow
//   outside the call (FrameGates of foundation/core/DoorGates.h), and its
//   value borrows only from calls (BorrowsOnlyFromCalls of
//   foundation/core/Choice.h).  So no reference to the reads outlives the call.
//
// Use
//   read_file reads a file into one buffer and stops when the buffer is full.
//   This door is for a file of procfs or sysfs that can be larger than a
//   buffer of the caller, such as /proc/interrupts on a host with many CPUs.
//   A reader of lines takes each read through the line reader of
//   fixy/os/Stdio.h.  A read that a signal interrupts is issued again, so
//   eintr never comes out.
//
// The door takes the tags IO and Block of foundation/core/IoTag.h, as the
// file door does.  The calls of the kernel are in src/foundation/os/File.cpp.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::os {

class FileReads;

namespace detail {

// The body of a scoped read, with its type removed (foundation/core/CallRef.h).
using ReadsCall = core::CallRef<void(FileReads&) noexcept>;

// The open of path, the call of call on its reads, and the close
// (src/foundation/os/File.cpp).  The error is the error of the open.
[[nodiscard]] core::Result<core::Unit, Errno> with_file_reads_(AbsoluteCText path, ReadsCall const& call) noexcept;

}  // namespace detail

// The reads of one open file (the owner).  Only the door makes one.
class FileReads final {
public:
    FileReads(FileReads const&) = delete("the reads own the descriptor of the open file, and one owner closes it");
    FileReads& operator=(FileReads const&) = delete("the reads own the descriptor of the open file");
    FileReads(FileReads&&) = delete("a body borrows the reads, so they stay in the frame of the door");
    FileReads& operator=(FileReads&&) = delete("a body borrows the reads, so they stay in the frame of the door");
    ~FileReads();

    // One read at the offset of the file into room: the count of the bytes,
    // zero at the end of the file, or the Errno.  A read that a signal
    // interrupts is issued again.
    [[nodiscard]] core::Result<std::size_t, Errno> read_into(core::View<char> room) noexcept;

    // The next count bytes of the file, in an array that the reads write with no
    // copy.  A file that ends before them gives enodata, no storage gives enomem,
    // and a read that failed gives its Errno.  It is a template, so the source of
    // the file door takes no storage and links with no allocator.  Complexity:
    // linear in count.
    template <core::AllocationCapability Marker>
    [[nodiscard]] core::Result<core::HeapArray<std::uint8_t>, Errno> read_bytes(Marker alloc,
                                                                                core::ByteCount count) noexcept {
        CRUCIBLE_LET_ELSE(empty,
                          core::try_mint_heap_array_zeroed<std::uint8_t>(alloc, core::ElementCount{count.raw()}).ok(),
                          core::err(Errno::enomem));
        core::Result<std::size_t, Errno> read = std::size_t{0};
        core::HeapArray<std::uint8_t> bytes = core::with_mut(
            std::move(empty), [this, &read](auto room) noexcept { read = fill_(core::detail::run_of_(room)); });
        CRUCIBLE_TRY(taken, std::move(read));
        if (taken != count.raw()) return core::err(Errno::enodata);
        return bytes;
    }

    // One read at the offset of the file into the room after the characters
    // of text, which then holds them and the bytes read: the count of the
    // bytes, zero at the end of the file or for a full text, or the Errno.
    template <std::size_t Capacity>
    [[nodiscard]] core::Result<std::size_t, Errno> read_after(core::FixedText<Capacity>& text) noexcept {
        std::size_t const held = text.size();
        if (held == Capacity) return std::size_t{0};
        core::View<char> const room =
            core::detail::buffer_of_text_(text).window(held, Capacity - held).expect("the room after the text");
        CRUCIBLE_TRY(count, read_into(room));
        core::detail::text_resize_(text, held + count);
        return count;
    }

private:
    friend core::Result<core::Unit, Errno> detail::with_file_reads_(AbsoluteCText path,
                                                                    detail::ReadsCall const& call) noexcept;

    explicit FileReads(OpenNumber file) noexcept : file_{file} {}

    // Reads until room is full or the file ends: the count of the bytes, or the
    // Errno of the first read that failed.
    [[nodiscard]] core::Result<std::size_t, Errno> fill_(core::View<std::uint8_t> room) noexcept;

    // OpenNumber has no default value, so only the constructor gives it.
    OpenNumber file_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A body of a scoped read: it takes the reads with no throw, its value borrows
// only from calls, and it holds no linear value and stores no borrow outside the
// call (the owner).
template <class Body>
concept FileReadsBody =
    ::foundation::linear::LentNothrowCall<Body&, FileReads&>
    && core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&, FileReads&>> && core::FrameGates<Body>;

// The value of body on the reads of the file at path, or the error of the
// open (the header).  Complexity: one open, the reads of body, and one close.
template <FileReadsBody Body>
[[nodiscard]] auto with_file_reads(core::IO, core::Block, AbsoluteCText path, Body&& body) noexcept
    -> core::Result<core::body_value_t<::foundation::linear::lent_result_t<Body&, FileReads&>>, Errno> {
    using Given = ::foundation::linear::lent_result_t<Body&, FileReads&>;
    using Value = core::body_value_t<Given>;
    core::Option<Value> value{};
    auto run = [&body, &value](FileReads& reads) noexcept {
        if constexpr (std::is_void_v<Given>) {
            ::foundation::linear::call_lent(body, reads);
            value = core::Option<Value>::some(core::Unit{});
        } else {
            value = core::Option<Value>::some(::foundation::linear::call_lent(body, reads));
        }
    };
    detail::ReadsCall const call{run};
    CRUCIBLE_TRY(opened, detail::with_file_reads_(path, call));
    static_cast<void>(opened);
    return static_cast<core::Option<Value>&&>(value).expect("the door called the body on the open file");
}

// A body that holds a linear value by value, and a body that stores a borrow
// outside the call, bind to these overloads, so each refusal gives its reason.
// The first overload tests no call, as the twin of call_lent does.
template <class Body>
    requires core::LinearBody<Body>
void with_file_reads(core::IO, core::Block, AbsoluteCText path, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class Body>
    requires ::foundation::linear::LentNothrowCall<Body&, FileReads&> && core::StoringBody<Body>
void with_file_reads(core::IO, core::Block, AbsoluteCText path, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::os
