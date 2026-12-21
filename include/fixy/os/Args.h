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
// Reserved arguments
//   A launcher of the tree puts its reserved arguments at the end of the
//   command of a program, each of the form --crucible-NAME=VALUE.  The test
//   launcher (utils/assay/loop/teststep.py) gives each test that the build
//   made the first two below, and loop bench gives each bench the third.  The
//   start-up hook counts the run of reserved arguments at the end of argv,
//   and args() gives only the arguments before that run, so a program never
//   sees a reserved argument.  A reserved argument before the end is an
//   ordinary argument.  Each reader below checks the value of its argument,
//   and a value that fails the check counts as absent.  A program that ctest
//   runs gets the arguments through the launcher, and a program that a person
//   runs by hand gets none.
//     --crucible-heap-pad=N
//         reserved_heap_pad: the bytes of the heap pad of a test with a digest
//         line (src/fixy/check/Digest.cpp), a decimal count above zero, below
//         kTestHeapPadBound and a multiple of kTestHeapPadStep.  The runner of
//         repetitions gives each round its own pad.  Absent: no heap pad
//     --crucible-temporary-directory=PATH
//         reserved_temporary_directory: the temporary directory of the root
//         set of a test (mint_test_root_set of fixy/os/Fs.h), the scratch
//         directory that the launcher removes after the test.  Absent: /tmp,
//         where the temporary directory door makes each directory of the test
//         and removes it at its end
//     --crucible-host-profile-directory=PATH
//         reserved_host_profile_directory: the directory of the host profiles
//         of a bench (bench/bench_harness.h), which loop bench gives from the
//         cache of the user.  Absent: no directory, and the bench reads no
//         host profile
//   Each PATH is an absolute path with no ".." part, of at most
//   kDirectoryPathBytes characters (check_directory_path).  The value of
//   each reader is a view of the storage of the C runtime, which lives for
//   the process.
//
// This header includes no system header.

#include <fixy/os/Path.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace fixy::os {

// The largest count of the characters of the path of a directory that a
// reserved argument names.  A program makes paths under such a directory, so
// the bound keeps most of the kPathBytes characters of a path for them.
inline constexpr std::size_t kDirectoryPathBytes = 1024;

// The checked path of a directory that a reserved argument names.
using DirectoryPath = ::foundation::os::PathText<kDirectoryPathBytes>;

// The checked path of value: an absolute path with no ".." part, of at most
// kDirectoryPathBytes characters, or no value when a check fails.
// Complexity: linear in the size of the value.
[[nodiscard]] constexpr ::foundation::core::Option<DirectoryPath>
check_directory_path(::foundation::core::TextView value) noexcept {
    if (!::foundation::core::starts_with(value, "/")) return ::foundation::core::none;
    if (::fixy::sanitize::path_traversal::check_no_dotdot(value).is_err()) return ::foundation::core::none;
    DirectoryPath path{};
    if (path.append(value).is_err()) return ::foundation::core::none;
    return ::foundation::core::Option<DirectoryPath>::some(path);
}

// The bound and the step of the heap pad of a test process.  A pad below one
// page moves the bits of an address below 12, and a step of 16 bytes keeps the
// alignment of each later block.
inline constexpr std::size_t kTestHeapPadBound = 4096;
inline constexpr std::size_t kTestHeapPadStep = 16;

// The heap pad of value: a decimal count of bytes above zero, below
// kTestHeapPadBound, and a multiple of kTestHeapPadStep.  Each other value
// gives no value, zero too.  Complexity: linear in the size of the value.
[[nodiscard]] constexpr ::foundation::core::Option<::foundation::core::ByteCount>
check_test_heap_pad(::foundation::core::TextView value) noexcept {
    using Pad = ::foundation::core::Option<::foundation::core::ByteCount>;
    return ::foundation::core::parse<std::size_t>(value).match(
        [](std::size_t bytes) noexcept -> Pad {
            bool const is_pad = bytes != 0 && bytes < kTestHeapPadBound && bytes % kTestHeapPadStep == 0;
            if (!is_pad) return ::foundation::core::none;
            return Pad::some(::foundation::core::ByteCount{bytes});
        },
        [](::foundation::core::ParseError) noexcept -> Pad { return ::foundation::core::none; });
}

// The reserved arguments (the reserved arguments above).
enum class ReservedArgument : std::uint8_t {
    heap_pad,
    temporary_directory,
    host_profile_directory,
};

// The value of the reserved argument --crucible-NAME=VALUE of which at the
// end of argv, the first of its name, or no value.  The view lives for the
// process.  Complexity: linear in the characters of the reserved arguments.
[[nodiscard]] ::foundation::core::Option<::foundation::core::TextView>
reserved_argument(ReservedArgument which) noexcept;

// The heap pad of the reserved argument --crucible-heap-pad, or no value.
[[nodiscard]] inline ::foundation::core::Option<::foundation::core::ByteCount> reserved_heap_pad() noexcept {
    using Pad = ::foundation::core::Option<::foundation::core::ByteCount>;
    return reserved_argument(ReservedArgument::heap_pad)
        .match([](::foundation::core::TextView value) noexcept { return check_test_heap_pad(value); },
               [] noexcept -> Pad { return ::foundation::core::none; });
}

// The checked path of the reserved argument of which, a directory, or no
// value.
[[nodiscard]] inline ::foundation::core::Option<DirectoryPath> reserved_directory(ReservedArgument which) noexcept {
    using Directory = ::foundation::core::Option<DirectoryPath>;
    return reserved_argument(which).match(
        [](::foundation::core::TextView value) noexcept { return check_directory_path(value); },
        [] noexcept -> Directory { return ::foundation::core::none; });
}

// The temporary directory of the reserved argument
// --crucible-temporary-directory, or no value.
[[nodiscard]] inline ::foundation::core::Option<DirectoryPath> reserved_temporary_directory() noexcept {
    return reserved_directory(ReservedArgument::temporary_directory);
}

// The directory of the host profiles of the reserved argument
// --crucible-host-profile-directory, or no value.
[[nodiscard]] inline ::foundation::core::Option<DirectoryPath> reserved_host_profile_directory() noexcept {
    return reserved_directory(ReservedArgument::host_profile_directory);
}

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
