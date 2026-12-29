#pragma once

// The text form of a framed log of the Cipher, for the tests.
//
// The Cipher writes each record of its log, and of the index of a session, as
// one frame of the framed log of fixy/os/Fs.h.  A test reads and writes such a
// file as text: each line is the payload of one frame, and a newline ends each
// line.  A last part of a text with no newline stands for a torn frame: its
// length word and its characters, with no trailer.  So the file ends inside
// the frame, as a crash in the middle of its append leaves it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The payloads of the framed log name under dir, each followed by a newline.
// dir is a DirectoryHandle or a TemporaryDirectory.  The text holds at most
// max_bytes characters.  A read that the framed log refuses ends the test.
// Complexity: linear in the bytes of the file.
template <class Directory>
[[nodiscard]] ::fixy::HeapText read_framed_text(::fixy::TestRunnerCtx const& ctx, Directory const& dir,
                                                ::fixy::CText name, std::size_t max_bytes) {
    ::fixy::GrowText text = ::fixy::mint_grow_text(max_bytes);
    const auto take_payload = [&ctx, &text](::fixy::View<std::byte const> payload) noexcept {
        for (const char character : ::foundation::core::mint_text_of_bytes(payload).characters()) {
            text.append(ctx.cap().alloc, character).expect("the text of the framed log fits its bound");
        }
        text.append(ctx.cap().alloc, '\n').expect("the text of the framed log fits its bound");
        return ::foundation::os::Visit::proceed;
    };
    CRUCIBLE_TEST_ASSERT(ctx, ::fixy::fs::read_frames_at(ctx, dir.ref(), name, take_payload).is_ok()
                                  && "the framed log of the store reads");
    return ::fixy::freeze(std::move(text));
}

// The log after an append of each line of rest, the characters before a
// newline, as one frame.  The characters after the last newline get no frame.
[[nodiscard]] inline ::fixy::Result<::fixy::fs::FramedLog, ::fixy::fs::DurableFault>
append_lines(::fixy::TestRunnerCtx const& ctx, ::fixy::fs::FramedLog&& log, ::fixy::TextView rest) {
    ::fixy::fs::FramedLog held{std::move(log)};
    const ::fixy::Option<std::size_t> newline = ::fixy::find(rest, '\n');
    if (newline.is_none()) return held;
    const std::size_t end = ::fixy::Option<std::size_t>{newline}.value_or(0);
    const ::fixy::TextView line = rest.window(0, end).expect("the line is inside the text");
    const ::fixy::TextView next = rest.window(end + 1, rest.size() - end - 1).expect("the rest is inside the text");
    return ::fixy::fs::append_frame(ctx, std::move(held), line)
        .and_then([&ctx, next](::fixy::fs::FramedLog appended) noexcept {
            return append_lines(ctx, std::move(appended), next);
        });
}

// Appends text to the framed log name under dir: each line as one frame, and
// the characters after the last newline as a torn frame.  dir is a
// DirectoryHandle or a TemporaryDirectory.
template <class Directory>
void append_framed_text(::fixy::TestRunnerCtx const& ctx, Directory const& dir, ::fixy::CText name,
                        ::fixy::TextView text) {
    const bool is_appended = ::fixy::fs::mint_framed_log_at(ctx, dir.ref(), name)
                                 .and_then([&ctx, text](::fixy::fs::FramedLog log) noexcept {
                                     return append_lines(ctx, std::move(log), text);
                                 })
                                 .match(
                                     [&ctx](::fixy::fs::FramedLog log) {
                                         ::fixy::fs::close_framed_log(ctx, std::move(log));
                                         return true;
                                     },
                                     [](::fixy::fs::DurableFault) { return false; });
    CRUCIBLE_TEST_ASSERT(ctx, is_appended && "the test appends the lines of its text to the framed log");
    std::size_t torn_start = 0;
    std::size_t position = 0;
    for (const char character : text) {
        ++position;
        if (character == '\n') torn_start = position;
    }
    const ::fixy::TextView torn =
        text.window(torn_start, text.size() - torn_start).expect("the torn part is inside the text");
    if (torn.size() == 0) return;
    const ::fixy::FixedArray<std::byte, 4> length_word =
        ::fixy::build_fixed_array<std::byte, 4>([count = torn.size()](auto run) noexcept {
            auto cursor = run.begin();
            for (std::size_t index = 0; index < 4; ++index) {
                *cursor = ::fixy::bit_cast<std::byte>(::fixy::wrapping_narrow<std::uint8_t>(count >> (8U * index)));
                ++cursor;
            }
        });
    using WriteAppend = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteAppend>;
    const ::fixy::fs::FileOf<WriteAppend> file = ::fixy::fs::mint_file_at<WriteAppend>(ctx, dir.ref(), name)
                                                     .expect("the test opens the framed log to tear a frame")
                                                     .consume();
    CRUCIBLE_TEST_ASSERT(ctx, ::fixy::fs::write_full(ctx, file.ref(), length_word.view()).is_ok()
                                  && ::fixy::fs::write_full(ctx, file.ref(), torn).is_ok());
}

// Writes text as the whole framed log name under dir, as append_framed_text
// appends it to an empty log.
template <class Directory>
void write_framed_text(::fixy::TestRunnerCtx const& ctx, Directory const& dir, ::fixy::CText name,
                       ::fixy::TextView text) {
    static_cast<void>(::fixy::fs::unlink_at(ctx, dir.ref(), name).is_ok());
    append_framed_text(ctx, dir, name, text);
}

}  // namespace crucible::test
