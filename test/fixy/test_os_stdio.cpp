// Tests of fixy/os/Stdio.h.  The line reader lends each line of its input to
// a body without the newline, tells the end of the input from an empty line,
// gives a last line with no newline, refuses a line longer than its buffer
// and then gives the line after it, and gives the error of a read.  A read
// step over a fixed input stands in the place of standard input, and gives
// the input in parts of a stated size, so each line crosses the end of a
// read.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The answer of one line to a body that compares it with an expected line.
using LineAnswer = ::fixy::Result<::fixy::Option<bool>, ::fixy::os::LineError>;

// The count of the bytes that one read of a test input gives at most.
using PartBytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

// A read step over a fixed input.  Each read gives at most the part size,
// and a read at the end of the input gives zero.
class InputSteps final {
    ::fixy::TextView input_{};
    PartBytes part_{1};
    std::size_t position_ = 0;

public:
    InputSteps(::fixy::TextView input, PartBytes part) noexcept : input_{input}, part_{part} {}

    [[nodiscard]] ::fixy::Result<std::size_t, ::foundation::os::Errno> read(::fixy::View<char> room) noexcept {
        std::size_t const count = ::fixy::min(::fixy::min(input_.size() - position_, part_.raw()), room.size());
        ::fixy::TextView const part = input_.window(position_, count).expect("the part is inside the input");
        auto source = part.begin();
        for (char& slot : room.window(0, count).expect("the part fits the room")) {
            slot = *source;
            ++source;
        }
        position_ += count;
        return count;
    }
};

// The next line of the reader, lent to a body that compares it with expected.
template <std::size_t Capacity, class Step>
[[nodiscard]] LineAnswer next_is(::fixy::os::LineReader<Capacity>& reader, Step step,
                                 ::fixy::TextView expected) noexcept {
    return reader.with_next_line_from_(step, [expected](::fixy::TextView line) noexcept { return line == expected; });
}

// True when the answer is a line equal to the line expected.
[[nodiscard]] bool gives_line(LineAnswer answer) noexcept {
    return std::move(answer).match(
        [](::fixy::Option<bool> is_expected) noexcept { return std::move(is_expected).value_or(false); },
        [](::fixy::os::LineError) noexcept { return false; });
}

// True when the answer is the end of the input.
[[nodiscard]] bool gives_end(LineAnswer answer) noexcept {
    return std::move(answer).match([](::fixy::Option<bool> line) noexcept { return line.is_none(); },
                                   [](::fixy::os::LineError) noexcept { return false; });
}

// True when the answer is the error of a line that does not fit.
[[nodiscard]] bool gives_too_long(LineAnswer answer) noexcept {
    return std::move(answer).match([](::fixy::Option<bool>) noexcept { return false; },
                                   [](::fixy::os::LineError error) noexcept {
                                       return error.match([](::foundation::os::Errno) noexcept { return false; },
                                                          [](::fixy::os::LineTooLong) noexcept { return true; });
                                   });
}

// True when the answer is the error expected of the kernel.
[[nodiscard]] bool gives_errno(LineAnswer answer, ::foundation::os::Errno expected) noexcept {
    return std::move(answer).match(
        [](::fixy::Option<bool>) noexcept { return false; },
        [expected](::fixy::os::LineError error) noexcept {
            return error.match([expected](::foundation::os::Errno code) noexcept { return code == expected; },
                               [](::fixy::os::LineTooLong) noexcept { return false; });
        });
}

// An empty line, a last line with no newline, and the end, which stays the
// end on the next call.  Each part size gives the same lines.
void test_lines_and_the_end(::fixy::check::Tally& checks, PartBytes part) {
    ::fixy::os::LineReader<8> reader;
    InputSteps input{::fixy::TextView{"ab\n\ncd"}, part};
    auto step = [&input](::fixy::View<char> room) noexcept { return input.read(room); };
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"ab"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{})));
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"cd"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_end(next_is(reader, step, ::fixy::TextView{})));
    CRUCIBLE_TEST_EXPECT(checks, gives_end(next_is(reader, step, ::fixy::TextView{})));
}

// A newline at the end of the input gives no empty line after it, and an
// empty input gives the end at once.
void test_a_newline_at_the_end(::fixy::check::Tally& checks) {
    ::fixy::os::LineReader<8> reader;
    InputSteps input{::fixy::TextView{"x\n"}, PartBytes{4}};
    auto step = [&input](::fixy::View<char> room) noexcept { return input.read(room); };
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"x"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_end(next_is(reader, step, ::fixy::TextView{})));

    ::fixy::os::LineReader<8> empty_reader;
    InputSteps empty{::fixy::TextView{}, PartBytes{4}};
    auto empty_step = [&empty](::fixy::View<char> room) noexcept { return empty.read(room); };
    CRUCIBLE_TEST_EXPECT(checks, gives_end(next_is(empty_reader, empty_step, ::fixy::TextView{})));
}

// A line of the capacity fits.  A longer line gives one error, also when it
// spans some reads, and the next call gives the line after it.  A long last
// line with no newline gives the error, and then the end.
void test_a_long_line(::fixy::check::Tally& checks, PartBytes part) {
    ::fixy::os::LineReader<4> reader;
    InputSteps input{::fixy::TextView{"abcd\nabcde\nfg\naaaaaaaaaaaaaaaaaaaa\nh\nabcdef"}, part};
    auto step = [&input](::fixy::View<char> room) noexcept { return input.read(room); };
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"abcd"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_too_long(next_is(reader, step, ::fixy::TextView{})));
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"fg"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_too_long(next_is(reader, step, ::fixy::TextView{})));
    CRUCIBLE_TEST_EXPECT(checks, gives_line(next_is(reader, step, ::fixy::TextView{"h"})));
    CRUCIBLE_TEST_EXPECT(checks, gives_too_long(next_is(reader, step, ::fixy::TextView{})));
    CRUCIBLE_TEST_EXPECT(checks, gives_end(next_is(reader, step, ::fixy::TextView{})));
}

// An error of the read comes out as its Errno.
void test_an_error_of_the_read(::fixy::check::Tally& checks) {
    ::fixy::os::LineReader<8> reader;
    auto step = [](::fixy::View<char>) noexcept {
        return ::fixy::Result<std::size_t, ::foundation::os::Errno>{::fixy::err(::foundation::os::Errno::eio)};
    };
    CRUCIBLE_TEST_EXPECT(checks, gives_errno(next_is(reader, step, ::fixy::TextView{}), ::foundation::os::Errno::eio));
}

// The value of a body stays after the next call moves the unread bytes over
// the line, and a body that gives nothing gives Unit.  The first read gives
// "ab\nc", so the second call moves "c" to the start of the buffer.
void test_a_value_after_the_next_line(::fixy::check::Tally& checks) {
    ::fixy::os::LineReader<8> reader;
    InputSteps input{::fixy::TextView{"ab\ncd\n"}, PartBytes{4}};
    auto step = [&input](::fixy::View<char> room) noexcept { return input.read(room); };
    LineAnswer first = next_is(reader, step, ::fixy::TextView{"ab"});
    bool const is_unit = reader.with_next_line_from_(step, [](::fixy::TextView) noexcept {})
                             .match([](::fixy::Option<::fixy::Unit> value) noexcept { return value.is_some(); },
                                    [](::fixy::os::LineError) noexcept { return false; });
    CRUCIBLE_TEST_EXPECT(checks, is_unit);
    CRUCIBLE_TEST_EXPECT(checks, gives_line(std::move(first)));
}

}  // namespace

int main() {
    ::fixy::check::run_counted_checks(kTest, "test_os_stdio", [](::fixy::check::Tally& checks) noexcept {
        test_lines_and_the_end(checks, PartBytes{1});
        test_lines_and_the_end(checks, PartBytes{3});
        test_lines_and_the_end(checks, PartBytes{64});
        test_a_newline_at_the_end(checks);
        test_a_long_line(checks, PartBytes{1});
        test_a_long_line(checks, PartBytes{3});
        test_a_long_line(checks, PartBytes{64});
        test_an_error_of_the_read(checks);
        test_a_value_after_the_next_line(checks);
    });
    ::fixy::check::pass(kTest, "test_os_stdio: all tests passed\n");
    return 0;
}
