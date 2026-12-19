#pragma once

// A path for a call of the kernel that a program builds at run time: an
// owned buffer of at most Capacity characters and a zero after the last one.
//
// A CText from a string literal is a path that the build knows.  A path of
// sysfs or of /proc can hold a number, such as the id of a CPU, so a door
// builds it at run time.  Each append keeps the zero after the last
// character, and an append refuses a zero byte.  So c_text() gives a CText
// that a reader of the kernel reads up to the zero, and no further.
//
// An append that does not fit gives the error enametoolong, and an append of
// a zero byte gives the error einval.  On an error the path keeps the
// characters that it held before the append.  append_decimal and
// append_hex<Digits> append the digits of a number.
//
// The buffer is a FixedText of Capacity + 1 characters.  Its count is the
// count of the path, and the character after the count is the zero.
//
// join_path<Capacity>(parts...) builds a path from parts of a bounded length
// (foundation/core/TextJoin.h): literals, digits, other paths and the names
// of the entries of a listing (foundation/os/EntryName.h).  The
// constraint proves at compile time that the bounds of the parts fit
// Capacity, and each part holds no zero, so the join has no check and no
// Result.  A FixedText can hold a zero byte, so it is no part of a path.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/core/TextJoin.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class PathText;

// A PathText of each capacity, and no other type.
template <class Part>
concept IsPathText = requires { requires std::is_same_v<Part, PathText<Part::capacity>>; };

// A part of join_path: a part of a join that holds no zero byte, a path, or
// the name of an entry of a listing (foundation/os/EntryName.h).  The
// capacity of each part bounds its characters.
template <class Part>
concept PathPart = core::ZeroFreeTextPart<Part> || IsPathText<Part> || std::is_same_v<Part, EntryName>;

template <std::size_t Capacity, PathPart... Parts>
    requires((core::detail::TextBoundSum{} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(Capacity))
[[nodiscard]] constexpr PathText<Capacity> join_path(Parts const&... parts) noexcept;

}  // namespace foundation::os

namespace foundation::core {

// The door of a PathText to the raw constructor of a CText (the doors of a
// text of foundation/core/Text.h).  Its one member is private, and PathText
// is its one friend.  The invariant: each append of a path keeps the zero
// after its last character and refuses a zero byte, so the buffer holds a
// zero after the count and none before it.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class PathTextDoor final : ::foundation::NoObject<PathTextDoor> {
    template <std::size_t Capacity>
        requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
    friend class ::foundation::os::PathText;

    [[nodiscard]] static constexpr CText c_text_(char const* first, std::size_t size) noexcept {
        return CText{first, size};
    }
};

}  // namespace foundation::core

namespace foundation::os {

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class PathText {
    core::FixedText<Capacity + 1> text_{};

    // The decimal digits of the largest value of std::uint64_t.
    static constexpr std::size_t kDecimalDigits = 20;

    // The join writes the parts into the buffer with no check: its constraint
    // proved the room, and each part holds no zero.  A friend whose return
    // type ends in a template-id takes a trailing return type.
    template <std::size_t JoinCapacity, PathPart... Parts>
        requires((core::detail::TextBoundSum{} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(JoinCapacity))
    friend constexpr auto join_path(Parts const&... parts) noexcept -> PathText<JoinCapacity>;

    // Writes the count characters at first after the path, and the zero
    // after them.  The caller checked that they fit and hold no zero.
    constexpr void put_(char const* first, std::size_t count) noexcept {
        char* const bytes = core::detail::text_bytes_(text_);
        std::size_t const size = text_.size();
        for (std::size_t index = 0; index < count; ++index) {
            bytes[size + index] = first[index];
        }
        bytes[size + count] = '\0';
        core::detail::text_resize_(text_, size + count);
    }

public:
    static constexpr std::size_t capacity = Capacity;

    // The empty path.
    constexpr PathText() noexcept = default;

    // The count of the characters, without the zero.
    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = text_.size();
        [[assume(count <= Capacity)]];
        return count;
    }

    // Appends one character.
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(char character) noexcept {
        if (character == '\0') return core::err(Errno::einval);
        if (size() == Capacity) return core::err(Errno::enametoolong);
        put_(&character, 1);
        return core::Unit{};
    }

    // Appends each character of text.  The cost is one compare and one copy
    // for each character.
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(core::TextView text) noexcept {
        char const* const first = core::detail::text_first_(text);
        std::size_t const count = text.size();
        if (count > Capacity - size()) return core::err(Errno::enametoolong);
        for (std::size_t index = 0; index < count; ++index) {
            if (first[index] == '\0') return core::err(Errno::einval);
        }
        put_(first, count);
        return core::Unit{};
    }

    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(core::CText text) noexcept {
        return append(text.view());
    }

    // Appends the decimal digits of value, with no sign and no leading zero.
    // A 64-bit value has at most kDecimalDigits digits, so the second test of
    // the loop never stops it early.  The test states the bound of count to
    // the compiler, which the trap checks of a Release build otherwise hide
    // from the bound of the copy below.
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append_decimal(std::uint64_t value) noexcept {
        char reversed[kDecimalDigits]{};
        std::size_t count = 0;
        do {
            reversed[count] = static_cast<char>('0' + value % 10);
            value /= 10;
            ++count;
        } while (value != 0 && count < kDecimalDigits);
        if (count > Capacity - size()) return core::err(Errno::enametoolong);
        char digits[kDecimalDigits]{};
        for (std::size_t index = 0; index < count; ++index) {
            digits[index] = reversed[count - 1 - index];
        }
        put_(digits, count);
        return core::Unit{};
    }

    // Appends the low Digits hexadecimal digits of value, the most
    // significant first, in lower case and with the zeros that lead.
    template <std::size_t Digits>
        requires(Digits >= 1 && Digits <= 16)
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append_hex(std::uint64_t value) noexcept {
        if (Digits > Capacity - size()) return core::err(Errno::enametoolong);
        char digits[Digits]{};
        core::detail::put_hex_digits_(value, Digits, digits);
        put_(digits, Digits);
        return core::Unit{};
    }

    // The characters, with the zero after them.  The CText borrows this
    // buffer, so a CText of a temporary path is refused: it would dangle at
    // the end of the full expression.
    [[nodiscard]] constexpr core::CText c_text() const& noexcept {
        return core::PathTextDoor::c_text_(core::detail::text_first_(text_.view()), size());
    }
    core::CText c_text() const&& = delete("a CText of a temporary PathText points into an object that the full "
                                          "expression ends");
};

namespace detail {

// Writes the characters of part at out, and gives their count.  The caller
// proved the room.
template <PathPart Part>
constexpr std::size_t put_path_part_(char* out, Part const& part) noexcept {
    if constexpr (IsPathText<Part> || std::is_same_v<Part, EntryName>) {
        core::TextView const text = part.c_text().view();
        char const* const first = core::detail::text_first_(text);
        std::size_t const count = text.size();
        [[assume(count <= Part::capacity)]];
        for (std::size_t index = 0; index < count; ++index) {
            out[index] = first[index];
        }
        return count;
    } else {
        return core::detail::put_text_part_(out, part);
    }
}

}  // namespace detail

// A PathText<Capacity> that holds the characters of each part, in the order
// of the parts, and the zero after them.  The constraint proves at compile
// time that the bounds of the parts fit Capacity, and no part holds a zero,
// so the join has no check and no Result.  Complexity: one store for each
// character.
template <std::size_t Capacity, PathPart... Parts>
    requires((core::detail::TextBoundSum{} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(Capacity))
constexpr PathText<Capacity> join_path(Parts const&... parts) noexcept {
    PathText<Capacity> path{};
    char* const out = core::detail::text_bytes_(path.text_);
    std::size_t size = 0;
    ((size += detail::put_path_part_(out + size, parts)), ...);
    [[assume(size <= Capacity)]];
    out[size] = '\0';
    core::detail::text_resize_(path.text_, size);
    return path;
}

// The bounds of the parts do not fit Capacity, so a value of the parts could
// need more room than the path has.
template <std::size_t Capacity, PathPart... Parts>
    requires(!(core::detail::TextBoundSum{} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(Capacity))
void join_path(Parts const&...) = delete("the bounds of the parts sum to more than the capacity of the path: give a "
                                         "larger capacity, or a part with a smaller bound");

// A FixedText can hold a zero byte, and the kernel reads a path up to its
// first zero.
template <std::size_t Capacity, class... Parts>
    requires(!(PathPart<Parts> && ...) && ((PathPart<Parts> || core::IsFixedText<Parts>) && ...))
void join_path(Parts const&...) = delete("a FixedText can hold a zero byte, which cuts the path for the kernel: give "
                                         "a PathText or a TextLiteral");

// A part with no bound in its type, such as a TextView, could hold more than
// each capacity, and a zero byte.
template <std::size_t Capacity, class... Parts>
    requires(!((PathPart<Parts> || core::IsFixedText<Parts>) && ...))
void join_path(Parts const&...) = delete("a part of a path has a bound in its type and holds no zero byte: give a "
                                         "PathText, a TextLiteral, a HexText or a DecimalText, and not a TextView");

// Absolute paths
//   The kernel reads a relative path from the current directory of the
//   process, which each thread can change.  So a door that opens a path from
//   no directory handle takes an absolute path, and the type proves its first
//   character "/".
//
//   AbsoluteCText     a CText whose first character is "/": a string literal
//                     that the consteval constructor checks, or c_text() of an
//                     AbsolutePathText
//   AbsolutePathText  a PathText whose first character is "/": a literal that
//                     the consteval constructor checks, or a PathText that
//                     mint_absolute_path_text checks at run time, or the
//                     join_absolute_path of "/" and parts.  An append keeps
//                     the first character, so it keeps the proof.

namespace detail {

// The consteval constructors call this function when a literal does not
// start with "/".  It has no definition, so the call is no constant
// expression, and the error of the compiler names the rule.
void absolute_path_literal_does_not_start_with_a_slash() noexcept;

}  // namespace detail

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class AbsolutePathText;

class AbsoluteCText final {
    core::CText text_{};
    // No copy of bytes builds an absolute text (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <std::size_t Capacity>
        requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
    friend class AbsolutePathText;

    constexpr explicit AbsoluteCText(core::CText text) noexcept : text_{text} {}

public:
    // The root directory "/", so a record can hold a default text.
    consteval AbsoluteCText() noexcept : text_{"/"} {}

    // The characters of a string literal that starts with "/".  The CText
    // constructor checks the zero, and this one checks the slash.
    template <std::size_t Length>
    consteval AbsoluteCText(char const (&literal)[Length]) noexcept : text_{literal} {
        if (Length < 2 || literal[0] != '/') detail::absolute_path_literal_does_not_start_with_a_slash();
    }

    // The characters and the zero after them, for a call of the kernel.
    [[nodiscard]] constexpr core::CText c_text() const noexcept { return text_; }
    // The characters, without the zero.
    [[nodiscard]] constexpr core::TextView view() const noexcept { return text_.view(); }
};

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class AbsolutePathText final {
    PathText<Capacity> path_{};
    // No copy of bytes builds an absolute path (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit AbsolutePathText(PathText<Capacity>&& path) noexcept
        : path_{static_cast<PathText<Capacity>&&>(path)} {}

    template <class Path>
        requires IsPathText<Path>
    friend constexpr auto mint_absolute_path_text(Path path) noexcept
        -> core::Result<AbsolutePathText<Path::capacity>, Errno>;

    template <std::size_t JoinCapacity, PathPart... Parts>
        requires((core::detail::TextBoundSum{1} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(JoinCapacity))
    friend constexpr auto join_absolute_path(Parts const&... parts) noexcept -> AbsolutePathText<JoinCapacity>;

public:
    static constexpr std::size_t capacity = Capacity;

    // The root directory "/", so a list of paths can hold a default element.
    constexpr AbsolutePathText() noexcept : path_{join_path<Capacity>(core::TextLiteral{"/"})} {}

    // The characters of a string literal that starts with "/" and fits
    // Capacity.  The build checks the slash, the zero and the room.
    template <std::size_t Length>
        requires(Length >= 2 && Length - 1 <= Capacity)
    consteval AbsolutePathText(char const (&literal)[Length]) noexcept {
        if (literal[0] != '/') detail::absolute_path_literal_does_not_start_with_a_slash();
        if (path_.append(core::CText{literal}).is_err()) detail::absolute_path_literal_does_not_start_with_a_slash();
    }

    // The path of the characters of text, which is absolute by its type, or
    // enametoolong when they do not fit Capacity.  The return type is
    // deduced, so the Result is named only where this class is complete.
    [[nodiscard]] static constexpr auto copy_of(AbsoluteCText text) noexcept {
        using Copied = core::Result<AbsolutePathText, Errno>;
        PathText<Capacity> path{};
        if (path.append(text.c_text()).is_err()) return Copied{core::err(Errno::enametoolong)};
        return Copied{AbsolutePathText{static_cast<PathText<Capacity>&&>(path)}};
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept { return path_.size(); }

    // The appends of a PathText.  Each one writes after the first character,
    // so the path stays absolute.
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(char character) noexcept {
        return path_.append(character);
    }
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(core::TextView text) noexcept {
        return path_.append(text);
    }
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append(core::CText text) noexcept {
        return path_.append(text);
    }
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append_decimal(std::uint64_t value) noexcept {
        return path_.append_decimal(value);
    }
    template <std::size_t Digits>
        requires(Digits >= 1 && Digits <= 16)
    [[nodiscard]] constexpr core::Result<core::Unit, Errno> append_hex(std::uint64_t value) noexcept {
        return path_.template append_hex<Digits>(value);
    }

    // The characters, with the zero after them.  The text borrows this
    // buffer, so the text of a temporary path is refused.
    [[nodiscard]] constexpr AbsoluteCText c_text() const& noexcept { return AbsoluteCText{path_.c_text()}; }
    AbsoluteCText c_text() const&& = delete("the text of a temporary AbsolutePathText points into an object that the "
                                            "full expression ends");
};

// The absolute path of path, or einval when its first character is not "/"
// or it is empty.  Complexity: one compare.
template <class Path>
    requires IsPathText<Path>
[[nodiscard]] constexpr auto mint_absolute_path_text(Path path) noexcept
    -> core::Result<AbsolutePathText<Path::capacity>, Errno> {
    using Absolute = core::Result<AbsolutePathText<Path::capacity>, Errno>;
    bool is_absolute = false;
    for (char const first : path.c_text().view()) {
        is_absolute = first == '/';
        break;
    }
    if (!is_absolute) return Absolute{core::err(Errno::einval)};
    return Absolute{AbsolutePathText<Path::capacity>{static_cast<Path&&>(path)}};
}

// The absolute path "/" and the characters of each part after it, as
// join_path gives them.  The slash comes first by construction, so the join
// has no check and no Result.  Complexity: one store for each character.
template <std::size_t Capacity, PathPart... Parts>
    requires((core::detail::TextBoundSum{1} + ... + core::detail::TextBoundSum{Parts::capacity}).fits(Capacity))
[[nodiscard]] constexpr auto join_absolute_path(Parts const&... parts) noexcept -> AbsolutePathText<Capacity> {
    return AbsolutePathText<Capacity>{join_path<Capacity>(core::TextLiteral{"/"}, parts...)};
}

}  // namespace foundation::os
