#pragma once

// The name of an entry of a directory: one final name that the kernel gave in
// a listing (foundation/os/Directory.h).
//
// A name holds at most kMaxEntryNameBytes bytes and a zero after them.  It
// holds no zero and no "/" before its end, and it is never "." or "..".  So a
// name is one part of a path that names one entry and climbs to no other
// directory, and the bound is in its type: EntryName is a part of join_path
// and of join_absolute_path (foundation/os/PathText.h) with the capacity
// kMaxEntryNameBytes, and the join needs no check at run time.
//
// A name borrows the bytes of its listing: the buffer of the door during the
// call of a visitor, or the storage of a sorted list while the list lives.
// So a name is valid only while its listing holds the bytes.  Only the door
// of a listing makes a name, after its checks (DirectoryRecordDoor of
// foundation/os/Directory.h), so a caller cannot forge a name that holds a
// "/".  The seal refuses each byte route, such as std::bit_cast.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/ByteSeal.h>
#include <foundation/core/Text.h>

#include <cstddef>

namespace foundation::os {

// The most bytes of a name of an entry (NAME_MAX of Linux).  Each file system
// of Linux refuses a longer name, so a listing that gives one is broken.
inline constexpr std::size_t kMaxEntryNameBytes = 255;

// The door of a listing to the names and the entries that it makes.
// foundation/os/Directory.h defines it.
class DirectoryRecordDoor;

class EntryName final {
public:
    // The most characters of a name, for the bound of a join.
    static constexpr std::size_t capacity = kMaxEntryNameBytes;

    // The characters, with the zero after them, for a call of the kernel
    // under a directory.
    [[nodiscard]] constexpr core::CText c_text() const noexcept { return text_; }

    // The characters, without the zero.
    [[nodiscard]] constexpr core::TextView view() const noexcept { return text_.view(); }

    // The count of the characters, at most kMaxEntryNameBytes.
    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = text_.size();
        [[assume(count <= kMaxEntryNameBytes)]];
        return count;
    }

private:
    friend class DirectoryRecordDoor;

    constexpr explicit EntryName(core::CText text) noexcept : text_{text} {}

    core::CText text_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace foundation::os
