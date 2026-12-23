// Tests of foundation/core/Text.h, foundation/core/Format.h and
// foundation/core/TextJoin.h: a TextView compares its characters, a FixedText
// holds at most its capacity, format() writes each kind of argument and
// refuses a text that does not fit, and a join writes each part in order.

#include <foundation/core/Format.h>
#include <foundation/core/Region.h>
#include <foundation/core/TextJoin.h>
#include <foundation/os/PathText.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::foundation::core::FixedText;
using ::foundation::core::format;
using ::foundation::core::TextView;
using ::foundation::core::Full;

// The text of a format() that fits its buffer.
[[nodiscard]] TextView text_of(::foundation::core::Result<TextView, Full<char>> result) {
    return std::move(result).expect("the text fits the buffer of the test");
}

void test_text_view_compares_its_characters() {
    TextView const queue{"queue"};
    CRUCIBLE_TEST_ASSERT(kTest, queue.size() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, queue == TextView{"queue"});
    CRUCIBLE_TEST_ASSERT(kTest, !(queue == TextView{"queues"}));
    CRUCIBLE_TEST_ASSERT(kTest, !(queue == TextView{"quell"}));
    CRUCIBLE_TEST_ASSERT(kTest, TextView{} == TextView{""});
    CRUCIBLE_TEST_ASSERT(kTest, TextView{}.size() == 0);
}

// 129 characters, with no '#'.
constexpr TextView kLongName{"the_quick_brown_fox_jumps_over_the_lazy_dog_0123456789_the_quick_brown_fox"
                             "_jumps_over_the_lazy_dog_9876543210_and_the_dog_sleeps_"};
constexpr std::size_t kLongCount = kLongName.size();

// The same text, whose characters and count the compiler does not know.
[[nodiscard, gnu::noipa]] TextView hide(TextView text) noexcept { return text; }

// The == of known and a text of the same characters in a different buffer, in
// the two orders, and the == of known with each text that differs from it in
// one character or in its count.  A == that GCC expands in line for the count
// of known stands in the function that instantiates this one.
[[gnu::always_inline]] inline void check_equality_of(TextView known) {
    FixedText<kLongCount + 1> same;
    CRUCIBLE_TEST_ASSERT(kTest, same.append(known).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, known == hide(same.view()));
    CRUCIBLE_TEST_ASSERT(kTest, hide(same.view()) == known);
    for (std::size_t position = 0; position < known.size(); ++position) {
        FixedText<kLongCount + 1> changed;
        CRUCIBLE_TEST_ASSERT(kTest, changed.append(known.prefix_up_to(position)).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, changed.append('#').is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, changed.append(known.suffix_after(position + 1)).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, !(known == hide(changed.view())));
        CRUCIBLE_TEST_ASSERT(kTest, !(hide(changed.view()) == known));
        CRUCIBLE_TEST_ASSERT(kTest, !(known == hide(same.view().prefix_up_to(position))));
    }
    CRUCIBLE_TEST_ASSERT(kTest, same.append('#').is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, !(known == hide(same.view())));
}

// Each count from 0 to Count as a count that GCC knows.
template <std::size_t Count>
void check_known_counts() {
    if constexpr (Count > 0) check_known_counts<Count - 1>();
    check_equality_of(kLongName.prefix_up_to(Count));
}

// The == finds a difference at each position, for each count that stands in
// line in its caller, for the next counts, and for each count that only the run
// knows.
void test_text_equality_finds_each_difference() {
    check_known_counts<36>();
    for (std::size_t count = 0; count <= kLongCount; ++count) {
        check_equality_of(hide(kLongName.prefix_up_to(count)));
    }
}

void test_fixed_text_starts_empty() {
    FixedText<8> const text;
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{""});
    CRUCIBLE_TEST_ASSERT(kTest, FixedText<8>::capacity == 8);
}

// The loop reads each character of a text one time, in order, and a window
// gives the characters from its offset.
void test_text_view_reads_its_characters() {
    TextView const list{"0-3,8"};
    std::size_t digits = 0;
    std::size_t position = 0;
    for (char const character : list) {
        if (character >= '0' && character <= '9') ++digits;
        ++position;
    }
    CRUCIBLE_TEST_ASSERT(kTest, digits == 3 && position == 5);
    CRUCIBLE_TEST_ASSERT(kTest, list.window(2, 3).expect("the window fits") == TextView{"3,8"});
    CRUCIBLE_TEST_ASSERT(kTest, list.window(5, 0).expect("the empty window fits") == TextView{});
    CRUCIBLE_TEST_ASSERT(kTest, list.window(5, 1).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, list.window(6, 0).is_none());
    // A prefix and its rest hold each character one time, for each count.
    for (std::size_t count = 0; count <= list.size() + 1; ++count) {
        TextView const front = list.prefix_up_to(count);
        TextView const rest = list.suffix_after(count);
        CRUCIBLE_TEST_ASSERT(kTest, front.size() + rest.size() == list.size());
        CRUCIBLE_TEST_ASSERT(kTest, front == list.window(0, front.size()).expect("a prefix is a window"));
    }
    int turns = 0;
    for ([[maybe_unused]] char const character : TextView{}) {
        ++turns;
    }
    CRUCIBLE_TEST_ASSERT(kTest, turns == 0);
}

// A FixedText gives the loop over the characters that it holds, and clear()
// empties it.
void test_fixed_text_loop_and_clear() {
    FixedText<16> text;
    CRUCIBLE_TEST_ASSERT(kTest, format(text, "{}{}", 12, TextView{"ab"}).is_ok());
    std::size_t count = 0;
    for ([[maybe_unused]] char const character : text) {
        ++count;
    }
    CRUCIBLE_TEST_ASSERT(kTest, count == 4);
    text.clear();
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 0 && text.view() == TextView{});
}

// A FixedText from a literal, and from append() of a character and of a text
// at run time.  A refused write keeps the characters of the buffer.
void test_fixed_text_builds_from_characters() {
    FixedText<8> text{"cub"};
    char volatile letter = 'i';
    CRUCIBLE_FATAL_INVARIANT(text.append(letter).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, text.append(TextView{"c"}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{"cubic"});
    CRUCIBLE_TEST_ASSERT(kTest, text.append(TextView{"_wide"}).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{"cubic"});
    CRUCIBLE_TEST_ASSERT(kTest, text.append(TextView{"bbr"}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 8);
    CRUCIBLE_FATAL_INVARIANT(text.append(letter).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{"cubicbbr"});
}

enum class Lane : std::uint8_t {
    Send,
    ReceiveQueue,
};

// The name of an enumerator comes from a value that only the run knows, so
// the call runs at run time.  A value that no enumerator holds gives the
// sentinel.
void test_enum_name_text_at_run_time() {
    std::uint8_t volatile raw = 1;
    Lane const queue = static_cast<Lane>(raw);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::enum_name_text(queue) == TextView{"ReceiveQueue"});
    CRUCIBLE_TEST_ASSERT(kTest, (::foundation::core::enum_words_text<Lane, '_'>(queue) == TextView{"receive_queue"}));
    raw = 7;
    Lane const unknown = static_cast<Lane>(raw);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::enum_name_text(unknown) == TextView{"<unknown Lane>"});
    CRUCIBLE_TEST_ASSERT(kTest,
                         (::foundation::core::enum_words_text<Lane, '-'>(unknown) == TextView{"<unknown Lane>"}));
}

// A cursor of a text never leaves the text: a read at the end and a step
// past the end end the process in each build.  Each one runs in a child
// through expect_dies of the Check family.
void test_text_cursor_at_the_end_aborts(::fixy::TestRunnerCtx const& test) {
    TextView const pair{"ab"};
    ::fixy::check::expect_dies(
        test,
        [&pair] noexcept {
            ::foundation::core::ViewCursor<char const> const cursor{pair.end()};
            static_cast<void>(*cursor);
        },
        ::fixy::TextView{"foundation: fatal: a read through the end cursor of a View"});
    ::fixy::check::expect_dies(
        test,
        [&pair] noexcept {
            auto cursor = pair.begin();
            ++cursor;
            ++cursor;
            ++cursor;
        },
        ::fixy::TextView{"foundation: fatal: a step past the end cursor of a View"});
}

void test_format_writes_integers_in_decimal() {
    FixedText<96> text;
    CRUCIBLE_TEST_ASSERT(kTest,
                         text_of(format(text, "{} {} {} {}", 0, 7, -7, 123456789)) == TextView{"0 7 -7 123456789"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{} {}", INT64_MIN, INT64_MAX))
                                    == TextView{"-9223372036854775808 9223372036854775807"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", UINT64_MAX)) == TextView{"18446744073709551615"});
    std::int8_t const small_signed = -128;
    std::uint8_t const small_unsigned = 255;
    unsigned short const short_value = 65535;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}|{}|{}", small_signed, small_unsigned, short_value))
                                    == TextView{"-128|255|65535"});
}

void test_format_writes_bools_and_texts() {
    FixedText<64> text;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{} {}", true, false)) == TextView{"true false"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "[{}]", TextView{"the queue"})) == TextView{"[the queue]"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "[{}]", TextView{})) == TextView{"[]"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{} holds {} of {}", TextView{"ring"}, 3, 4))
                                    == TextView{"ring holds 3 of 4"});
}

// A brace in an argument is written as it is, and `{{` and `}}` write one
// brace each.
void test_format_writes_escapes_and_braces_of_arguments() {
    FixedText<64> text;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{{}}")) == TextView{"{}"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{{{}}}", 5)) == TextView{"{5}"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", TextView{"{}"})) == TextView{"{}"});
}

// A text that fills the buffer exactly fits.  A text one character longer
// gives Full<char>, and the buffer holds the first characters of the text.
void test_format_refuses_a_text_that_does_not_fit() {
    FixedText<5> text;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", 12345)) == TextView{"12345"});
    auto const longer = format(text, "{}", 123456);
    CRUCIBLE_TEST_ASSERT(kTest, longer.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{"12345"});
    auto const much_longer = format(text, "the queue holds {} items", 3);
    CRUCIBLE_TEST_ASSERT(kTest, much_longer.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, text.view() == TextView{"the q"});
}

// A second format() writes from the start of the buffer.
void test_format_writes_from_the_start() {
    FixedText<16> text;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "a long text")) == TextView{"a long text"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", 1)) == TextView{"1"});
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 1);
}

// A text longer than one window of the cold formatter keeps each byte.
void test_format_keeps_a_long_text() {
    FixedText<1200> text;
    TextView const tens{"0123456789"};
    auto const result = format(text, "{}{}{}{}{}{}{}{}{}{}|{}{}{}{}{}{}{}{}{}{}", tens, tens, tens, tens, tens, tens,
                               tens, tens, tens, tens, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
    CRUCIBLE_TEST_ASSERT(kTest, result.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 112);
}

// A static text gives a view of its characters before its zero, which a
// report then writes as each other TextView.
void test_static_text_gives_its_characters() {
    constexpr TextView text = ::foundation::core::mint_static_text("the static text");
    CRUCIBLE_TEST_ASSERT(kTest, text == TextView{"the static text"});
    CRUCIBLE_TEST_ASSERT(kTest, text.size() == 15);
    FixedText<32> written;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(written, "[{}]", text)) == TextView{"[the static text]"});

    // The static mint of a run gives the count of characters that it names.
    constexpr TextView part = ::foundation::core::mint_static_text("the static text", 3);
    CRUCIBLE_TEST_ASSERT(kTest, part == TextView{"the"});
}

// A Hex writes its width in lower-case digits with the zeros that lead, and
// the digits are the digits of append_hex for the same value.
void test_format_writes_hex_digits() {
    using ::foundation::core::Hex;
    FixedText<64> text;
    CRUCIBLE_TEST_ASSERT(kTest,
                         text_of(format(text, "{}", Hex<16>{std::uint64_t{0xABCDU}})) == TextView{"000000000000abcd"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", Hex<16>{UINT64_MAX})) == TextView{"ffffffffffffffff"});
    CRUCIBLE_TEST_ASSERT(kTest,
                         text_of(format(text, "0x{}", Hex<8>{std::uint32_t{0xDEADBEEFU}})) == TextView{"0xdeadbeef"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", Hex<4>{std::uint16_t{0}})) == TextView{"0000"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}|{}", Hex<2>{std::uint8_t{0x0FU}}, Hex<3>{std::uint8_t{5}}))
                                    == TextView{"0f|005"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{} {}", Hex<16>{std::uint8_t{0xA0U}}, 160))
                                    == TextView{"00000000000000a0 160"});
    std::uint64_t const value = 0x0123456789ABCDEFULL;
    FixedText<16> appended;
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::append_hex<16>(appended, value).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(text, "{}", Hex<16>{value})) == appended.view());
    CRUCIBLE_TEST_ASSERT(kTest, appended.view() == TextView{"0123456789abcdef"});
}

// A HexBytes writes two digits for each byte, in the order of the View.  A
// text past one window of the cold formatter keeps each digit, and a buffer
// that is too small gives Full<char> and holds the first digits.
void test_format_writes_hex_bytes() {
    using ::foundation::core::HexBytes;
    using ::foundation::core::View;
    ::foundation::core::FixedArray<std::byte, 4> four{};
    four.set(::foundation::core::index<1>(), std::byte{0x01});
    four.set(::foundation::core::index<2>(), std::byte{0xAB});
    four.set(::foundation::core::index<3>(), std::byte{0xFF});
    FixedText<16> small;
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(small, "[{}]", HexBytes{four.view()})) == TextView{"[0001abff]"});
    CRUCIBLE_TEST_ASSERT(kTest, text_of(format(small, "[{}]", HexBytes{View<std::byte const>{}})) == TextView{"[]"});

    ::foundation::core::FixedArray<std::byte, 300> many{};
    for (::foundation::core::Index<300> const index : many.indices())
        many.set(index, static_cast<std::byte>(index.raw() & 0xFFU));
    FixedText<700> text;
    TextView const digits = text_of(format(text, "{}", HexBytes{many.view()}));
    CRUCIBLE_TEST_ASSERT(kTest, digits.size() == 600);
    CRUCIBLE_TEST_ASSERT(kTest, digits.window(0, 8).expect("eight digits fit") == TextView{"00010203"});
    CRUCIBLE_TEST_ASSERT(kTest, digits.window(510, 6).expect("six digits fit") == TextView{"ff0001"});
    CRUCIBLE_TEST_ASSERT(kTest, digits.window(592, 8).expect("eight digits fit") == TextView{"28292a2b"});

    FixedText<9> cut;
    CRUCIBLE_TEST_ASSERT(kTest, format(cut, "{}", HexBytes{many.view()}).is_err());
    CRUCIBLE_TEST_ASSERT(kTest, cut.view() == TextView{"000102030"});
}

// A join writes the digits of values of the run time in order, with no check
// of room, and a FixedText part gives each character that it holds.
void test_join_text_writes_each_part() {
    using ::foundation::core::DecimalText;
    using ::foundation::core::HexText;
    using ::foundation::core::join_text;
    using ::foundation::core::TextLiteral;
    std::uint64_t const hash = 0x0123456789abcdefULL;
    std::int32_t const step = -40;
    FixedText<16> const digits = join_text<16>(HexText<16>{hash});
    CRUCIBLE_TEST_ASSERT(kTest, digits.view() == TextView{"0123456789abcdef"});
    FixedText<64> const line = join_text<64>(DecimalText{step}, TextLiteral{","}, digits, TextLiteral{","},
                                             DecimalText{hash}, TextLiteral{"\n"});
    CRUCIBLE_TEST_ASSERT(kTest, line.view() == TextView{"-40,0123456789abcdef,81985529216486895\n"});
    FixedText<4> const low = join_text<4>(HexText<4>{hash});
    CRUCIBLE_TEST_ASSERT(kTest, low.view() == TextView{"cdef"});
}

// A join of a path keeps the zero after its last character, so its CText
// holds each part, and a path is a part of a longer path.
void test_join_path_keeps_its_zero() {
    using ::foundation::core::DecimalText;
    using ::foundation::core::HexText;
    using ::foundation::core::TextLiteral;
    using ::foundation::os::join_path;
    using ::foundation::os::PathText;
    std::uint32_t const cpu = 17;
    PathText<16> const shard = join_path<16>(HexText<2>{0xa7});
    PathText<64> const path = join_path<64>(TextLiteral{"cpu"}, DecimalText{cpu}, TextLiteral{"/"}, shard);
    CRUCIBLE_TEST_ASSERT(kTest, path.c_text().view() == TextView{"cpu17/a7"});
    CRUCIBLE_TEST_ASSERT(kTest, path.size() == 8);
}

// An absolute path starts with "/": a literal passes at the build, and a
// PathText passes at run time only with that first character.  An append
// keeps the proof.
void test_absolute_path_keeps_its_slash() {
    using ::foundation::os::AbsoluteCText;
    using ::foundation::os::AbsolutePathText;
    using ::foundation::os::Errno;
    using ::foundation::os::mint_absolute_path_text;
    using ::foundation::os::PathText;
    AbsoluteCText const proc{"/proc/self/stat"};
    CRUCIBLE_TEST_ASSERT(kTest, proc.view() == TextView{"/proc/self/stat"});
    AbsolutePathText<32> cpu{"/sys/devices/system/cpu/cpu"};
    CRUCIBLE_TEST_ASSERT(kTest, cpu.append_decimal(17).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, cpu.c_text().view() == TextView{"/sys/devices/system/cpu/cpu17"});
    auto const gives = [](auto&& result, Errno wanted) noexcept {
        return result.is_err_and([wanted](Errno error) noexcept { return error == wanted; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, gives(cpu.append(TextView{"/0123456789"}), Errno::enametoolong));
    PathText<8> relative{};
    CRUCIBLE_TEST_ASSERT(kTest, relative.append(TextView{"tmp"}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, gives(mint_absolute_path_text(relative), Errno::einval));
    CRUCIBLE_TEST_ASSERT(kTest, gives(mint_absolute_path_text(PathText<8>{}), Errno::einval));
    PathText<8> rooted{};
    CRUCIBLE_TEST_ASSERT(kTest, rooted.append(TextView{"/tmp"}).is_ok());
    CRUCIBLE_TEST_ASSERT(
        kTest, mint_absolute_path_text(rooted).match(
                   [](AbsolutePathText<8> absolute) noexcept { return absolute.c_text().view() == TextView{"/tmp"}; },
                   [](Errno) noexcept { return false; }));
}

}  // namespace

int main() {
    test_text_view_compares_its_characters();
    test_text_equality_finds_each_difference();
    test_fixed_text_starts_empty();
    test_text_view_reads_its_characters();
    test_fixed_text_loop_and_clear();
    test_fixed_text_builds_from_characters();
    test_enum_name_text_at_run_time();
    test_text_cursor_at_the_end_aborts(::fixy::TestRunnerCtx{::foundation::effects::testing::test()});
    test_format_writes_integers_in_decimal();
    test_format_writes_bools_and_texts();
    test_format_writes_escapes_and_braces_of_arguments();
    test_format_refuses_a_text_that_does_not_fit();
    test_format_writes_from_the_start();
    test_format_keeps_a_long_text();
    test_format_writes_hex_digits();
    test_format_writes_hex_bytes();
    test_static_text_gives_its_characters();
    test_join_text_writes_each_part();
    test_join_path_keeps_its_zero();
    test_absolute_path_keeps_its_slash();
    ::fixy::check::pass(kTest, "test_core_text: all tests passed\n");
    return 0;
}
