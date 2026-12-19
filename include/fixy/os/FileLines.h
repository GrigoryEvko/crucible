#pragma once

// The lines of one file: the scoped read of foundation/os/FileReads.h gives
// the bytes of the file to the line reader of fixy/os/Stdio.h.
//
//   for_each_file_line<Capacity>(io, block, path, visit)
//                  gives each line of the file at path to visit, without its
//                  newline, in the order of the file, until the end of the
//                  file or a stop of visit
//
// Lines
//   A line of more than Capacity characters goes to no visit.  The door
//   counts it, drops it up to its newline, and goes on with the next line.  A
//   file of procfs can hold a line that no reader needs, such as the line
//   intr of /proc/stat, so a long line is no error.  A last line with no
//   newline is a line, and an empty line gives an empty view.  A line borrows
//   the buffer of the reader, so it is valid only in the call of visit.  The
//   visitor holds no linear value, stores no borrow outside the call, and
//   reaches no line reader of the same capacity (ReachesNoLineReader of
//   fixy/os/Stdio.h).
//
// Errors
//   FileLinesError holds the step that failed, the open or a read, and its
//   Errno.  The lines that a visitor got before an error stay given.
//
// Bounds
//   The line reader holds Capacity + 1 bytes on the stack of the caller.  The
//   cost is one read of the kernel for each part of the file that it gives,
//   one compare for each byte, and one call of visit for each line.
//
// The door takes the tags IO and Block of foundation/core/IoTag.h, as the
// scoped read does.

#include <fixy/os/Stdio.h>
#include <foundation/Linear.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FileReads.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::os {

// The step of a read of lines that failed (the errors).
enum class FileLinesStep : std::uint8_t {
    open,
    read,
};

// The error of a read of lines: the step that failed and its Errno.
struct FileLinesError final {
    FileLinesStep step = FileLinesStep::open;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;

    [[nodiscard]] friend constexpr bool operator==(FileLinesError, FileLinesError) noexcept = default;
};

// How a read of lines ended: each line went to the visitor, or the visitor
// answered stop.
enum class LinesEnd : std::uint8_t {
    read_all,
    stopped,
};

// The domain of the count of the lines that pass the capacity of a read.
struct LongLine final {};

// The end of a read of lines and the count of its long lines (the lines).
struct FileLinesRead final {
    LinesEnd end = LinesEnd::read_all;
    ::foundation::core::CountOf<LongLine, std::uint32_t> long_lines{0U};
};

// A visitor of the lines of a file (the lines).
template <class Visitor, std::size_t Capacity>
concept FileLineVisitor =
    std::is_nothrow_invocable_r_v<::foundation::os::Visit, Visitor&, ::foundation::core::TextView>
    && !std::is_const_v<std::remove_reference_t<Visitor>> && ::foundation::linear::HoldsNoLinearValue<Visitor>
    && ::foundation::core::StoresNoBorrowOutside<Visitor> && ReachesNoLineReader<Visitor, Capacity>;

namespace detail {

// The kind of the answer of one call of the line reader.
enum class NextLine : std::uint8_t {
    line,
    end,
    long_line,
    failed,
};

}  // namespace detail

// Gives each line of the file at path to visit (the header).
template <std::size_t Capacity, class Visitor>
    requires FileLineVisitor<Visitor, Capacity>
[[nodiscard]] ::foundation::core::Result<FileLinesRead, FileLinesError>
for_each_file_line(::foundation::core::IO io, ::foundation::core::Block block, ::foundation::os::AbsoluteCText path,
                   Visitor&& visit) noexcept {
    namespace core = ::foundation::core;
    namespace os_door = ::foundation::os;
    ::foundation::linear::lend_kept(visit);
    using ReadLines = core::Result<FileLinesRead, os_door::Errno>;
    auto read_lines = [&visit](os_door::FileReads& reads) noexcept -> ReadLines {
        LineReader<Capacity> reader{};
        FileLinesRead read{};
        auto step = [&reads](core::View<char> room) noexcept { return reads.read_into(room); };
        while (true) {
            os_door::Visit answer = os_door::Visit::proceed;
            auto give = [&visit, &answer](core::TextView line) noexcept {
                answer = ::foundation::linear::call_lent(visit, line);
            };
            detail::NextLine next = detail::NextLine::end;
            os_door::Errno failure = os_door::Errno::eio;
            reader.with_next_line_from_(step, give)
                .match(
                    [&next](core::Option<core::Unit> line) noexcept {
                        next = line.is_some() ? detail::NextLine::line : detail::NextLine::end;
                    },
                    [&next, &failure](LineError error) noexcept {
                        error.match(
                            [&next, &failure](os_door::Errno code) noexcept {
                                next = detail::NextLine::failed;
                                failure = code;
                            },
                            [&next](LineTooLong) noexcept { next = detail::NextLine::long_line; });
                    });
            if (next == detail::NextLine::end) return ReadLines{read};
            if (next == detail::NextLine::failed) return ReadLines{core::err(failure)};
            if (next == detail::NextLine::long_line) {
                read.long_lines = core::saturating_add(read.long_lines, core::CountOf<LongLine, std::uint32_t>{1U});
            } else if (answer == os_door::Visit::stop) {
                read.end = LinesEnd::stopped;
                return ReadLines{read};
            }
        }
    };
    using Lines = core::Result<FileLinesRead, FileLinesError>;
    return os_door::with_file_reads(io, block, path, read_lines)
        .match(
            [](ReadLines lines) noexcept -> Lines {
                return static_cast<ReadLines&&>(lines).map_err([](os_door::Errno error) noexcept {
                    return FileLinesError{.step = FileLinesStep::read, .error = error};
                });
            },
            [](os_door::Errno error) noexcept -> Lines {
                return core::err(FileLinesError{.step = FileLinesStep::open, .error = error});
            });
}

// A visitor that holds a linear value by value, and a visitor that can store
// a line outside the call, bind to these overloads, so each refusal gives its
// reason.
template <std::size_t Capacity, class Visitor>
    requires std::is_invocable_r_v<::foundation::os::Visit, Visitor&, ::foundation::core::TextView>
              && (!::foundation::linear::HoldsNoLinearValue<Visitor>)
void for_each_file_line(::foundation::core::IO io, ::foundation::core::Block block,
                        ::foundation::os::AbsoluteCText path, Visitor&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <std::size_t Capacity, class Visitor>
    requires std::is_invocable_r_v<::foundation::os::Visit, Visitor&, ::foundation::core::TextView>
              && ::foundation::linear::HoldsNoLinearValue<Visitor>
              && (!::foundation::core::StoresNoBorrowOutside<Visitor>)
void for_each_file_line(::foundation::core::IO io, ::foundation::core::Block block,
                        ::foundation::os::AbsoluteCText path, Visitor&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace fixy::os
