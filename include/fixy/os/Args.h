#pragma once

// The argument door of fixy: the arguments of the process.
//
//   args()             gives Args, a view of the array of the arguments that
//                      the C runtime gives the process
//   Args::size()       the count of the arguments
//   Args::get(i)       the CText of argument i, or no value at or past the
//                      count: one compare and a walk to the zero
//   for (CText a : args())
//                      each argument, in order
//
// Args copies nothing and allocates nothing.  The C runtime keeps the array
// and its texts for the life of the process, so an Args and each CText stay
// valid until the process ends.  A CText holds the count of its characters,
// which the door counts with a walk to the zero: the base calls no strlen
// of the C library.
//
// The door takes no count and no array from a caller.  A start-up hook of
// the door file src/fixy/os/Args.cpp keeps the two words that the C library
// gives each function of the init array, and args() reads them.  So no caller
// can give the door a count past its array.  The door takes no context: it
// reads no state of the kernel and changes nothing.
//
// This header includes no system header.

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>

#include <cstddef>

namespace fixy::os {

namespace detail {

// The CText of the text at first, which a zero ends.  The kernel gives each
// argument of the process with its zero, so the foreign view holds the zero,
// and mint_c_text finds it.  Complexity: O(n) in the characters.
[[nodiscard]] inline ::foundation::core::CText c_text_of_argument_(char const* first) noexcept {
    std::size_t count = 0;
    while (first[count] != '\0') {
        ++count;
    }
    return ::foundation::core::mint_c_text(
               ::foundation::core::mint_foreign_text(first, ::foundation::core::ElementCount{count + 1}).characters())
        .expect("an argument of the process ends with its zero");
}

}  // namespace detail

class Args;
class ArgsCursor;

// The arguments of the process (the door).  The first call after the start of
// the process gives them.  A call before the start-up hook of the door file
// ends the process.
[[nodiscard]] Args args() noexcept;

// The arguments of the process: a view of argv with its count.  Only args()
// makes one, from the two words that the start-up hook checked.
class Args {
public:
    // Each copy is user-provided, so an Args is neither trivially copyable
    // nor an implicit-lifetime type, and no copy of bytes builds one.
    Args(Args const& other) noexcept : first_{other.first_}, count_{other.count_} {}
    Args& operator=(Args const& other) noexcept {
        first_ = other.first_;
        count_ = other.count_;
        return *this;
    }
    ~Args() = default;

    [[nodiscard]] std::size_t size() const noexcept { return count_; }

    // The CText of the argument at position, or no value at or past the
    // count.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::CText> get(std::size_t position) const noexcept {
        if (position >= count_) {
            return ::foundation::core::none;
        }
        return ::foundation::core::Option<::foundation::core::CText>::some(
            detail::c_text_of_argument_(first_[position]));
    }

    [[nodiscard]] ArgsCursor begin() const noexcept;
    [[nodiscard]] ArgsCursor end() const noexcept;

private:
    Args(char const* const* first, std::size_t count) noexcept : first_{first}, count_{count} {}
    friend Args args() noexcept;

    char const* const* first_ = nullptr;
    std::size_t count_ = 0;
};

// The position in a loop over the arguments.  The dereference gives the
// CText of the argument at the position, and a position at or past the
// count ends the process.
class ArgsCursor {
public:
    ArgsCursor(Args const& arguments, std::size_t position) noexcept : arguments_{arguments}, position_{position} {}

    [[nodiscard]] ::foundation::core::CText operator*() const noexcept {
        return arguments_.get(position_).expect("a loop reads an argument at or past the count of its Args");
    }

    ArgsCursor& operator++() noexcept {
        ++position_;
        return *this;
    }

    // Two cursors of one loop are equal at the same position.
    [[nodiscard]] bool operator==(ArgsCursor const& other) const noexcept { return position_ == other.position_; }

private:
    Args arguments_;
    std::size_t position_ = 0;
};

inline ArgsCursor Args::begin() const noexcept { return ArgsCursor{*this, 0}; }
inline ArgsCursor Args::end() const noexcept { return ArgsCursor{*this, count_}; }

}  // namespace fixy::os
