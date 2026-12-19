#pragma once

// The name of an entry of a directory: one final name that the kernel gave in
// a listing (foundation/os/Directory.h), or that try_from checked for a
// caller.
//
// A name holds at most kMaxEntryNameBytes bytes and a zero after them.  It
// holds no zero and no "/" before its end, and it is never "." or "..".  So a
// name is one part of a path that names one entry and climbs to no other
// directory, and the bound is in its type: EntryName is a part of join_path
// and of join_absolute_path (foundation/os/PathText.h) with the capacity
// kMaxEntryNameBytes, and the join needs no check at run time.
//
// A name borrows its bytes: the buffer of a listing during the call of a
// visitor, the storage of a sorted list while the list lives, or the text of
// a caller.  So a name is valid only while those bytes live.  Two doors make
// a name, each after the same checks, so no code forges a name that holds a
// "/":
//   - the door of a listing (DirectoryRecordDoor of
//     foundation/os/Directory.h), for a name that the kernel gave
//   - try_from, for a name that a caller gives, such as the name of the
//     commit of a durable file.  A caller name can come from outside the
//     process, so try_from is its one boundary check.
// The seal refuses each byte route, such as std::bit_cast.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It includes
// no system header.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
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

    // The name of the characters of text, or no value when text is no name
    // of one entry: an empty text, a text of more than kMaxEntryNameBytes
    // characters, a text that holds a "/" or a zero, and "." and "..".  The
    // name borrows the characters of text.  The result is an Option of the
    // class, so the definition follows the class.  Complexity: linear in the
    // characters of text.
    [[nodiscard]] static constexpr auto try_from(core::CText text) noexcept;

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

constexpr auto EntryName::try_from(core::CText text) noexcept {
    using Checked = core::Option<EntryName>;
    core::TextView const characters = text.view();
    std::size_t const count = characters.size();
    if (count == 0 || count > kMaxEntryNameBytes) return Checked{};
    for (char const character : characters) {
        if (character == '/' || character == '\0') return Checked{};
    }
    bool const is_self = count == 1 && characters == core::TextView{"."};
    bool const is_parent = count == 2 && characters == core::TextView{".."};
    if (is_self || is_parent) return Checked{};
    return Checked::some(EntryName{text});
}

}  // namespace foundation::os
