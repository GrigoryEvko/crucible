#pragma once

// The text types of the Region family: a borrowed run of characters, a
// borrowed run with a terminating zero, and a buffer of characters with a
// fixed capacity.
//
//   TextView        a borrowed run of characters: a pointer and a count
//   CText           a borrowed run of characters with a zero after the last
//                   one, for a call of the kernel that reads up to the zero
//   FixedText<N>    an owned buffer of N characters and the count of the
//                   characters that it holds
//   ForeignText     a borrowed run of characters that a foreign ABI gives,
//                   which keeps that source in its type
//
// A CText comes from a string literal.  The consteval constructor proves the
// zero at the end and refuses a zero before it, so a reader that stops at the
// first zero reads each character of the text and no other byte.  A CText of
// a path that a program builds at run time comes from
// foundation::os::PathText, which keeps the same two facts.  mint_c_text
// gives the CText of a view whose last character is its only zero, such as
// the view of an owner that keeps a zero after its characters.
//
// A TextView comes from a string literal or from an owner of the base, such
// as FixedText::view().  The constructor from a literal is consteval, so
// the literal has static storage and the view never dangles.  The
// constructor from raw parts is private, and the seal refuses std::bit_cast,
// so no pointer that a caller holds and no bytes become a TextView.
//
// A FixedText starts empty, or holds the characters of a literal that fits
// it.  append() of a character or of a text and the free append_hex<Digits>()
// put characters after the last one, and format() of
// foundation/core/Format.h writes a text into it from its start.  A write
// that does not fit gives Full<char> of foundation/core/Full.h, the error of
// each full owner of the Region family.  A FixedText never holds more than N
// characters, and no operation reads past its count.
//
// Reads of the characters
//   A TextView gives the reads of a View: size(), the loop
//   `for (char c : text)` and window(offset, count), which gives the count
//   characters from offset, or no value when they do not fit.
//   prefix_up_to(count) and suffix_after(count) cut a text in two parts at a
//   count, with no Option: a count past the end gives the whole text and
//   the empty rest.  The free
//   operations of foundation/core/Algorithms.h search and compare texts.
//
//   The Report family takes a TextView as an argument of a report, so
//   foundation/core/Report.h includes this header.  The loop gives the
//   cursor of foundation/core/Cursor.h, and the window gives an Option of
//   the Choice family.  These two headers end the process through
//   foundation/core/Fatal.h, which names no text type, so this header
//   includes them and defines begin(), end() and window() itself.  Each
//   member and each friend of a class of this header has its definition in
//   this header, so no other file can define one with the access of the
//   class.
//
// Name of an enumerator
//   enum_name_text(value) gives the identifier of the enumerator that holds
//   value, and enum_words_text<E, Separator>(value) gives it in lower-case
//   words.  A value that no enumerator holds gives unknown_enum_text<E>,
//   "<unknown E>".  enumerator_name_text(value) gives the identifier, or no
//   value when no enumerator holds the value.  for_each_enumerator_text<E>(f)
//   calls f with each value and the TextView of its identifier.  These forms
//   take the characters of each name from foundation/reflect/EnumName.h.
//   identifier_text(entity) gives the identifier of any reflected entity,
//   and display_text(entity) gives its display string.
//   That header is on a lower layer than this one, so it cannot name a
//   TextView itself.  Each text has static storage and a zero after its last
//   character, so the view never dangles.  enumerator_named<E>(name) is the
//   search in the other direction:
//   at compile time, the enumerator of E whose identifier is name, or no
//   value.  has_enumerator_named<E>(name) asks only if E declares it, with
//   no Option over E, for a foreign enum.
//
//   foundation/core/BuildText.h makes a TextView of a text that a constant
//   evaluation builds, and gives a TextView to a static_assert as its message.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Cursor.h>
#include <foundation/core/Full.h>
#include <foundation/core/MemoryCalls.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

class TextView;
class CText;
class ForeignText;

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity <= static_cast<std::size_t>(__PTRDIFF_MAX__))
class FixedText;

namespace detail {

// check_text_literal_ calls one of these functions when a literal breaks a
// rule.  No function has a definition, so the call is no constant expression,
// and the error of the compiler names the rule.
void text_literal_has_no_terminating_zero() noexcept;
void text_literal_holds_a_zero_byte_before_its_end() noexcept;

// The rule of a string literal of a text: the literal ends with its zero and
// holds no zero before it, because a reader that stops at a zero would cut
// the text there.  The consteval constructor of a TextView, of a CText, of a
// FixedText and of a StaticText calls it.  Complexity: linear in the length,
// at compile time only.
//
// The compiler folds __builtin_strlen of a string literal and of a named
// array in one step, and each step of the loop costs about 12 k instructions.
// It does not fold the builtin for a member of an object or for an array that
// the evaluation itself writes, so the loop reads such an array.
template <std::size_t Length>
consteval void check_text_literal_(char const (&literal)[Length]) noexcept {
    if (literal[Length - 1] != '\0') text_literal_has_no_terminating_zero();
    if (__builtin_constant_p(__builtin_strlen(literal))) {
        if (__builtin_strlen(literal) != Length - 1) text_literal_holds_a_zero_byte_before_its_end();
        return;
    }
    for (std::size_t index = 0; index + 1 < Length; ++index) {
        if (literal[index] == '\0') text_literal_holds_a_zero_byte_before_its_end();
    }
}

// The reads of the base of the parts of a text.  A read makes no text.  The
// rule owners keeps each caller outside the base out.
[[nodiscard]] constexpr char const* text_first_(TextView text) noexcept;
[[nodiscard]] constexpr char const* c_text_first_(CText text) noexcept;

template <std::size_t Capacity>
[[nodiscard]] constexpr char* text_bytes_(FixedText<Capacity>& text) noexcept;

template <std::size_t Capacity>
constexpr void text_resize_(FixedText<Capacity>& text, std::size_t count) noexcept;

// The largest count of characters for which the == of two texts stands in line in
// its caller, when GCC knows the count.
inline constexpr std::size_t kInlineTextBytes = 32;

// The door of the mints and the reads of this header to the raw constructors
// of a TextView and a CText.  This header defines it after CText.
class TextPartsDoor;

// The door of TextView to the key of a cursor (the doors of the key of
// foundation/core/Cursor.h).  Its one member is private, and TextView is its
// one friend, so no other code of the base builds a cursor over characters
// that it names.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class TextCursorDoor final : ::foundation::NoObject<TextCursorDoor> {
    friend class ::foundation::core::TextView;

    [[nodiscard]] static constexpr ViewCursorKey key() noexcept { return ViewCursorKey{}; }
};

}  // namespace detail

// Doors of a text
// The constructors of a TextView and of a CText from raw parts check
// nothing.  Each road to them names the proof of its characters:
//   - mint_static_text takes a run of static storage, which the compiler
//     proves at the compile.
//   - mint_c_text checks the zero at the end of a TextView.
//   - The reads of the names of enumerators in this header give the names
//     that foundation/reflect/EnumName.h keeps in static storage.
//   - These mints and reads reach the constructors through
//     detail::TextPartsDoor, whose friends they are.
//   - An owner above this header, such as a GrowText, has a plain door class
//     that TextView or CText names as a friend.  This header declares the
//     class.  The header of the owner defines it, the owner is its friend, and
//     the comment of the door states the invariant that the owner holds.  A
//     home owner row of utils/rule-table.txt keeps the one definition of each
//     door in that header.
//   - mint_foreign_text of foundation/core/Region.h checks the parts that a
//     foreign ABI or a raw parameter gives, through ForeignTextDoor.
//     mint_text_of_bytes takes the parts of a View, which proves them.
class StaticTextDoor;
class GrowTextDoor;
class PathTextDoor;
class RowMismatchTextDoor;
class SurfaceVerdictTextDoor;
class LineReaderTextDoor;
class ForeignTextDoor;

// A borrowed run of characters.  The characters need no terminating zero,
// and a zero byte inside the run is a character as each other byte is.
class TextView {
    char const* first_ = nullptr;
    std::size_t size_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <std::size_t Capacity>
        requires(Capacity > 0 && Capacity <= static_cast<std::size_t>(__PTRDIFF_MAX__))
    friend class FixedText;
    friend class CText;
    friend constexpr char const* detail::text_first_(TextView text) noexcept;

    // The doors of a text (the comment above this class).
    friend class detail::TextPartsDoor;
    friend class StaticTextDoor;
    friend class GrowTextDoor;
    friend class RowMismatchTextDoor;
    friend class SurfaceVerdictTextDoor;
    friend class LineReaderTextDoor;
    friend class ForeignTextDoor;

    constexpr TextView(char const* first, std::size_t size) noexcept : first_{first}, size_{size} {}

public:
    // The empty text.
    constexpr TextView() noexcept = default;

    // The characters of a string literal, without its terminating zero.  A
    // zero byte before the end would cut the text for a reader that stops
    // at a zero, so it is no constant expression, and the build stops at
    // the call.
    template <std::size_t Length>
    consteval TextView(char const (&literal)[Length]) noexcept : first_{literal}, size_{Length - 1} {
        detail::check_text_literal_(literal);
    }

    // Each door gives the characters of one object, and GCC bounds the size
    // of an object at __PTRDIFF_MAX__.  The optimizer reads that bound, so
    // a window of the text is never the empty value of an Option, with no
    // check.
    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = size_;
        [[assume(count <= static_cast<std::size_t>(__PTRDIFF_MAX__))]];
        return count;
    }

    // The loop `for (char c : text)` reads each character one time, in
    // order.  The cursor holds the place and the end of the text, as the
    // cursor of a View does, so it never leaves the text.
    [[nodiscard]] constexpr ViewCursor<char const> begin() const noexcept {
        return ViewCursor<char const>{detail::TextCursorDoor::key(), first_, first_ + size()};
    }
    // The End of the loop: it gives no read and no step.
    [[nodiscard]] constexpr ViewCursor<char const>::End end() const noexcept {
        char const* const last = first_ + size();
        return detail::end_of_view_run_(detail::TextCursorDoor::key(), last);
    }

    // The count characters from offset, as an Option<TextView>, or no value
    // when they do not fit.  One branch.  The return type is deduced, so the
    // Option is named only where this class and its niche are complete.
    [[nodiscard]] constexpr auto window(std::size_t offset, std::size_t count) const noexcept;

    // The first count characters, or each character when this text holds
    // count characters or fewer: a total prefix, with no Option, as
    // prefix_up_to of a View.  One compare.  Use it where a count past the
    // end has a meaning, or where the count comes from a walk of this text.
    // suffix_after(count) gives the rest.
    [[nodiscard]] constexpr TextView prefix_up_to(std::size_t count) const noexcept {
        std::size_t const kept = count < size() ? count : size();
        return TextView{first_, kept};
    }

    // The characters after the first count, or no character when this text
    // holds count characters or fewer: a total suffix, with no Option, as
    // suffix_after of a View.  One compare.  Use it where a count past the
    // end has a meaning.  Where a test bounds the count, use window with a
    // check.
    [[nodiscard]] constexpr TextView suffix_after(std::size_t count) const noexcept {
        std::size_t const dropped = count < size() ? count : size();
        return TextView{first_ + dropped, size() - dropped};
    }

    // Two texts are equal when they hold the same characters in the same
    // order.  A compare with a text of at most 32 characters whose count GCC
    // knows, such as a literal, stands in line in the caller: a test of the
    // counts and a compare of one or two units with constants.  Each other
    // compare is a test of the counts and one call of the equality of the
    // memory floor (equal_bytes_ of foundation/core/MemoryCalls.h).
    // Complexity: linear in the count.
    [[nodiscard, gnu::always_inline]] friend constexpr bool operator==(TextView left, TextView right) noexcept {
        if (left.size_ != right.size_) return false;
        if !consteval {
            // The two counts are the same here, so the one that GCC knows is the count of both.  A literal
            // becomes a TextView before the call, so its count is in no type.
            std::size_t const count = ::foundation::os::detail::is_known_count_(right.size_) ? right.size_ : left.size_;
            return ::foundation::os::detail::equal_bytes_<detail::kInlineTextBytes>(left.first_, right.first_, count);
        }
        for (std::size_t index = 0; index < left.size_; ++index) {
            if (left.first_[index] != right.first_[index]) return false;
        }
        return true;
    }

    // The niche of an Option of a TextView (the niche protocol of
    // foundation/core/Choice.h): the largest count, which no TextView holds,
    // because each door gives the characters of one object.  The members
    // stand in the class, so each Option and each Result of a TextView sees
    // them.
    [[nodiscard]] static constexpr TextView niche_empty(niche_key<TextView> const& /*key*/) noexcept {
        return TextView{nullptr, ~std::size_t{0}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<TextView> const& /*key*/) const noexcept {
        return size_ == ~std::size_t{0};
    }
};

// The window fits, so its count is at most the count of this text, which
// size() bounds.  The optimizer then knows that the count is not the empty
// value of the niche, and the Option needs no test.
constexpr auto TextView::window(std::size_t offset, std::size_t count) const noexcept {
    using Result = Option<TextView>;
    if (offset > size() || count > size() - offset) [[unlikely]] {
        return Result{none};
    }
    [[assume(count <= static_cast<std::size_t>(__PTRDIFF_MAX__))]];
    return Result::some(TextView{first_ + offset, count});
}

// A borrowed run of characters with a zero after its last character.  A
// call of the kernel that takes a path reads it up to the zero, so a door
// takes a CText where it gives a text to the kernel.
class CText {
    char const* first_ = "";
    std::size_t size_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend constexpr char const* detail::c_text_first_(CText text) noexcept;

    // The doors of a CText (the doors of a text above TextView).
    friend class detail::TextPartsDoor;
    friend class PathTextDoor;

    constexpr CText(char const* first, std::size_t size) noexcept : first_{first}, size_{size} {}

public:
    // The empty text.
    constexpr CText() noexcept = default;

    // The characters of a string literal.  The literal must end with its
    // zero and hold no zero before it, or the call is no constant expression
    // and the build stops at it.
    template <std::size_t Length>
    consteval CText(char const (&literal)[Length]) noexcept : first_{literal}, size_{Length - 1} {
        detail::check_text_literal_(literal);
    }

    // The count of the characters, without the zero.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

    // The characters, without the zero.
    [[nodiscard]] constexpr TextView view() const noexcept { return TextView{first_, size_}; }
};

// The characters of a run that a foreign ABI or a file gives, which
// mint_foreign_text, mint_foreign_c_text and mint_text_of_bytes of
// foundation/core/Region.h make.  The type keeps the source of the
// characters: no door that takes a TextView takes a ForeignText, and the
// provenance door of fixy/Tagged.h gives the characters only a tag that names
// a boundary, such as ABIBoundary or External.  So no foreign text carries
// the tag of an internal source.  characters() gives the TextView for a read
// that claims no source: a hash, a print, or a parse that checks each
// character.
class ForeignText {
    TextView characters_{};

    // The door of those three mints (the doors of a text above TextView).
    friend class ForeignTextDoor;

    constexpr explicit ForeignText(TextView characters) noexcept : characters_{characters} {}

public:
    [[nodiscard]] constexpr TextView characters() const noexcept { return characters_; }
};

// An owned buffer of Capacity characters.  The count of the characters that
// it holds is at most Capacity in each state, so view() never reads past
// the buffer.
template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity <= static_cast<std::size_t>(__PTRDIFF_MAX__))
class FixedText {
    char bytes_[Capacity]{};
    std::size_t size_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <std::size_t OtherCapacity>
    friend constexpr char* detail::text_bytes_(FixedText<OtherCapacity>& text) noexcept;
    template <std::size_t OtherCapacity>
    friend constexpr void detail::text_resize_(FixedText<OtherCapacity>& text, std::size_t count) noexcept;

public:
    static constexpr std::size_t capacity = Capacity;

    // The empty text.
    constexpr FixedText() noexcept = default;

    // The characters of a string literal, without its terminating zero.  A
    // literal of more than Capacity characters builds no FixedText.  A
    // literal with no terminating zero, or with a zero before its end, is no
    // constant expression, and the build stops at the call.
    template <std::size_t Length>
        requires(Length - 1 <= Capacity)
    consteval explicit FixedText(char const (&literal)[Length]) noexcept : size_{Length - 1} {
        detail::check_text_literal_(literal);
        for (std::size_t index = 0; index + 1 < Length; ++index)
            bytes_[index] = literal[index];
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = size_;
        [[assume(count <= Capacity)]];
        return count;
    }

    // The characters that the buffer holds.  The view borrows this buffer,
    // so a view of a temporary buffer is refused: it would dangle at the end
    // of the full expression.
    [[nodiscard]] constexpr TextView view() const& noexcept { return TextView{bytes_, size()}; }
    TextView
    view() const&& = delete("a view of a temporary FixedText points into an object that the full expression ends");

    // The loop `for (char c : text)` reads each character that the buffer
    // holds.  A loop over a temporary binds it to a reference first, and a
    // cursor of an rvalue is refused.
    [[nodiscard]] constexpr ViewCursor<char const> begin() const& noexcept { return view().begin(); }
    [[nodiscard]] constexpr ViewCursor<char const>::End end() const& noexcept { return view().end(); }
    void
    begin() const&& = delete("a cursor of a temporary FixedText points into an object that the full expression ends");
    void
    end() const&& = delete("a cursor of a temporary FixedText points into an object that the full expression ends");

    // The buffer then holds no character, so each view of its characters ends.
    [[= ::foundation::linear::displaces_elements{}]] constexpr void clear() noexcept { size_ = 0; }

    // Puts character after the last character, or gives Full<char> when the
    // buffer holds Capacity characters.  One compare.
    [[nodiscard]] constexpr Result<Unit, Full<char>> append(char character) & noexcept {
        if (size_ == Capacity) [[unlikely]] {
            return err(Full<char>{});
        }
        bytes_[size_] = character;
        ++size_;
        return Unit{};
    }

    // Puts each character of text after the last character.  When they do
    // not fit, it gives Full<char>, and the buffer keeps the characters that
    // it held.  One compare, and one copy for each character.
    [[nodiscard]] constexpr Result<Unit, Full<char>> append(TextView text) & noexcept {
        std::size_t const count = text.size();
        if (count > Capacity - size()) [[unlikely]] {
            return err(Full<char>{});
        }
        for (std::size_t index = 0; index < count; ++index) {
            bytes_[size_ + index] = text.first_[index];
        }
        size_ += count;
        return Unit{};
    }

    // True when the two buffers hold the same characters.  The bytes after
    // the count take no part.  Complexity: one compare for each character.
    [[nodiscard]] friend constexpr bool operator==(FixedText const& left, FixedText const& right) noexcept {
        return left.view() == right.view();
    }
};

// The mints and the reads of this header that detail::TextPartsDoor names as
// its friends.  This header defines them after the door.
[[nodiscard]] consteval TextView mint_static_text(char const* text) noexcept;
[[nodiscard]] consteval TextView mint_static_text(char const* first, std::size_t size) noexcept;
[[nodiscard]] constexpr Option<CText> mint_c_text(TextView text) noexcept;
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] constexpr TextView enum_name_text(E value) noexcept;
template <::foundation::reflect::ScopedEnum E, char Separator>
[[nodiscard]] constexpr TextView enum_words_text(E value) noexcept;
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] constexpr Option<TextView> enumerator_name_text(E value) noexcept;
template <::foundation::reflect::ScopedEnum E, typename F>
    requires ::foundation::linear::HoldsNoLinearValue<F>
constexpr void for_each_enumerator_text(F&& f);

namespace detail {

constexpr char const* text_first_(TextView text) noexcept { return text.first_; }

// The first character of a CText.  A zero follows its last character.
constexpr char const* c_text_first_(CText text) noexcept { return text.first_; }

// The door of the mints and the reads of this header to the raw constructors
// of a TextView and a CText (the doors of a text).  Its members are private.
// Its friends are mint_static_text, mint_c_text and the reads of the names of
// enumerators, so each text that it gives has the proof of one of them.  The
// class stands after CText, so the friends that give an Option of a text name
// a complete type.
class TextPartsDoor final : ::foundation::NoObject<TextPartsDoor> {
    friend consteval TextView foundation::core::mint_static_text(char const* text) noexcept;
    friend consteval TextView foundation::core::mint_static_text(char const* first, std::size_t size) noexcept;
    // A friend whose return type ends in a template-id takes a trailing
    // return type, or GCC 16 misparses the declaration.
    friend constexpr auto foundation::core::mint_c_text(TextView text) noexcept -> Option<CText>;
    template <::foundation::reflect::ScopedEnum E>
    friend constexpr TextView foundation::core::enum_name_text(E value) noexcept;
    template <::foundation::reflect::ScopedEnum E, char Separator>
    friend constexpr TextView foundation::core::enum_words_text(E value) noexcept;
    template <::foundation::reflect::ScopedEnum E>
    friend constexpr auto foundation::core::enumerator_name_text(E value) noexcept -> Option<TextView>;
    template <::foundation::reflect::ScopedEnum E, typename F>
        requires ::foundation::linear::HoldsNoLinearValue<F>
    friend constexpr void foundation::core::for_each_enumerator_text(F&& f);

    [[nodiscard]] static constexpr TextView text_(char const* first, std::size_t size) noexcept {
        return TextView{first, size};
    }
    [[nodiscard]] static constexpr CText c_text_(char const* first, std::size_t size) noexcept {
        return CText{first, size};
    }
};

template <std::size_t Capacity>
constexpr char* text_bytes_(FixedText<Capacity>& text) noexcept {
    return text.bytes_;
}

// Sets the count of the characters that text holds.  A count past the
// capacity becomes the capacity, so the count of a FixedText never leaves
// its buffer.
template <std::size_t Capacity>
constexpr void text_resize_(FixedText<Capacity>& text, std::size_t count) noexcept {
    text.size_ = count <= Capacity ? count : Capacity;
}

// Writes the low count hexadecimal digits of value at out, the most
// significant first, in lower case.  count is 1 to 16.
constexpr void put_hex_digits_(std::uint64_t value, std::size_t count, char* out) noexcept {
    for (std::size_t index = count; index != 0; --index) {
        out[index - 1] = "0123456789abcdef"[value & 0xFU];
        value >>= 4U;
    }
}

}  // namespace detail

// The CText of the characters of text before its last one, when the last
// character is a zero and no character before it is a zero.  The view holds
// the zero itself, and the mint reads only the characters of the view: a
// TextView does not own the byte after its last character.  An empty view, a
// view whose last character is not a zero, and a view with a zero before its
// last character give no value.  The CText borrows the owner of the view.
// Complexity: O(n).
[[nodiscard]] constexpr Option<CText> mint_c_text(TextView text) noexcept {
    std::size_t const size = text.size();
    if (size == 0) return none;
    char const* const first = detail::text_first_(text);
    if (first[size - 1] != '\0') return none;
    for (std::size_t index = 0; index + 1 < size; ++index) {
        if (first[index] == '\0') return none;
    }
    return Option<CText>::some(detail::TextPartsDoor::c_text_(first, size - 1));
}

// The TextView of a static text: a run of characters with static storage
// and a zero after its last character, such as a string literal or a string
// that std::define_static_string gives.  The view holds the characters
// before the first zero.  The mint is consteval, so the text is a constant
// of the compile: a pointer that is no constant expression, a null pointer
// and a run with no zero before the end of its object stop the build, and a
// view of an object that ends before the compile ends is no constant result.
// So the view never dangles.  Complexity: linear in the length, at compile
// time only.
[[nodiscard]] consteval TextView mint_static_text(char const* text) noexcept {
    // A compare of the address of a static string with null is no constant
    // expression in GCC, so the mint does not test the pointer.  The read of
    // the first character through a null pointer stops the build itself.
    std::size_t size = 0;
    while (text[size] != '\0')
        ++size;
    return detail::TextPartsDoor::text_(text, size);
}

// The TextView of the size characters of static storage at first, such as a
// name that reflection gives with its count.  The mint reads the last
// character, so a run that does not fit in its object stops the build, as a
// null pointer with a count does.  The mint is consteval, so a pointer that
// is no constant expression stops the build, and a view of an object that
// ends before the compile ends is no constant result.  So the view never
// dangles.  A zero inside the run is a character of the view.  Complexity:
// constant, at compile time only.
[[nodiscard]] consteval TextView mint_static_text(char const* first, std::size_t size) noexcept {
    if (size != 0) {
        [[maybe_unused]] char const last = first[size - 1];
    }
    return detail::TextPartsDoor::text_(first, size);
}

// Puts the low Digits hexadecimal digits of value after the last character
// of text, the most significant first, in lower case and with the zeros
// that lead.  When they do not fit, it gives Full<char>, and text keeps the
// characters that it held.  One compare and Digits stores.
template <std::size_t Digits, std::size_t Capacity>
    requires(Digits >= 1 && Digits <= 16)
[[nodiscard]] constexpr Result<Unit, Full<char>> append_hex(FixedText<Capacity>& text, std::uint64_t value) noexcept {
    std::size_t const size = text.size();
    if (Digits > Capacity - size) [[unlikely]] {
        return err(Full<char>{});
    }
    detail::put_hex_digits_(value, Digits, detail::text_bytes_(text) + size);
    detail::text_resize_(text, size + Digits);
    return Unit{};
}

// The identifier of the enumerator that holds value, or "<unknown E>" when
// no enumerator holds it.  When two enumerators share a value, the first in
// declaration order wins.  Complexity: one compare for each enumerator.
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] constexpr TextView enum_name_text(E value) noexcept {
    ::foundation::reflect::detail::NameChars const name = ::foundation::reflect::detail::enum_name_chars(value);
    return detail::TextPartsDoor::text_(name.first, name.size);
}

// The identifier of the enumerator that holds value in lower-case words
// with Separator between two words, or "<unknown E>" when no enumerator
// holds it.  Complexity: one compare for each enumerator.
template <::foundation::reflect::ScopedEnum E, char Separator>
[[nodiscard]] constexpr TextView enum_words_text(E value) noexcept {
    ::foundation::reflect::detail::NameChars const words =
        ::foundation::reflect::detail::enum_words_chars<E, Separator>(value);
    return detail::TextPartsDoor::text_(words.first, words.size);
}

// The identifier of the entity that entity reflects, such as a class, an
// enumerator or a data member.  The identifier of a reflection has static
// storage and a zero after its last character, so the view never dangles.
// An entity with no identifier stops the build.  The function runs at
// compile time only.  Complexity: constant.
[[nodiscard]] consteval TextView identifier_text(std::meta::info entity) noexcept {
    ::foundation::reflect::detail::NameChars const name = ::foundation::reflect::detail::read_identifier_chars(entity);
    return mint_static_text(name.first, name.size);
}

// The display string of the entity that entity reflects, such as a type with
// its scope and its template arguments.  An entity with no identifier has one
// too.  The string has static storage, so the view never dangles.  The text is
// for a reader and for no identity: its scope depends on the unit.  The
// function runs at compile time only.  Complexity: constant.
[[nodiscard]] consteval TextView display_text(std::meta::info entity) {
    ::foundation::reflect::detail::NameChars const name = ::foundation::reflect::detail::read_display_chars(entity);
    return mint_static_text(name.first, name.size);
}

// The text "<unknown E>" with the unqualified name of E: the name that
// enum_name_text and enum_words_text give for a value that no enumerator
// holds.  The text has static storage and a zero after its last character.
template <::foundation::reflect::ScopedEnum E>
inline constexpr TextView unknown_enum_text =
    mint_static_text(::foundation::reflect::detail::unknown_enum_chars<E>.first,
                     ::foundation::reflect::detail::unknown_enum_chars<E>.size);

// The identifier of the enumerator that holds value, or no value when no
// enumerator holds it.  When two enumerators share a value, the first in
// declaration order wins.  Complexity: one compare for each enumerator.
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] constexpr Option<TextView> enumerator_name_text(E value) noexcept {
    ::foundation::reflect::detail::FoundName const found = ::foundation::reflect::detail::enumerator_chars(value);
    if (!found.is_found) return Option<TextView>{none};
    return Option<TextView>::some(detail::TextPartsDoor::text_(found.name.first, found.name.size));
}

// Calls f(value, name) for each enumerator of E, in declaration order, with
// the identifier of the enumerator as a TextView.  Each text has static
// storage and a zero after its last character.  An alias is an enumerator of
// its own, so the walk gives its identifier too.  f holds no linear value by
// value (HoldsNoLinearValue of foundation/Linear.h): the walk calls it and
// ends it, and a call is no consume.  Complexity: one call of f for each
// enumerator.
template <::foundation::reflect::ScopedEnum E, typename F>
    requires ::foundation::linear::HoldsNoLinearValue<F>
constexpr void for_each_enumerator_text(F&& f) {
    ::foundation::reflect::detail::walk_enumerator_names<E>(
        [&f](E value, ::foundation::reflect::detail::NameChars name) {
            ::foundation::linear::call_lent(f, value, detail::TextPartsDoor::text_(name.first, name.size));
        });
}

// An f that holds a linear value by value binds to this overload, so the
// refusal gives its reason.
template <::foundation::reflect::ScopedEnum E, typename F>
    requires(!::foundation::linear::HoldsNoLinearValue<F>)
void for_each_enumerator_text(F&& f) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// True when E declares an enumerator whose identifier is name.  A patch of a
// foreign header can remove an enumerator, and a check of the patch asks this.
// The answer is a bool, so the search instantiates no Option over a foreign
// enum.  The search runs at compile time only.  Complexity: linear in the
// enumerators and the characters of the name.
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] consteval bool has_enumerator_named(TextView name) noexcept {
    std::size_t const position =
        ::foundation::reflect::detail::enumerator_position(^^E, detail::text_first_(name), name.size());
    return position != ::foundation::reflect::enum_count<E>;
}

// The enumerator of E whose identifier is name, or no value when E declares
// no such enumerator.  The search runs at compile time only.  Complexity:
// linear in the enumerators and the characters of the name.
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] consteval Option<E> enumerator_named(TextView name) noexcept {
    std::size_t const position =
        ::foundation::reflect::detail::enumerator_position(^^E, detail::text_first_(name), name.size());
    if (position == ::foundation::reflect::enum_count<E>) return Option<E>{none};
    return Option<E>::some(::foundation::reflect::detail::enumerator_at<E>(position));
}

}  // namespace foundation::core
