// Tests of the question about a known count (is_known_count_ of
// foundation/core/MemoryCalls.h) in the shape that loses an arm.
//
// A door that puts a short known count in line and calls a body for each other
// count asks GCC if it knows the count.  With a plain __builtin_constant_p the
// inliner of GCC 16 without the patch 0019 of utils/toolchain/gcc/patches removes
// the call of the body, and a later pass can still run into it.  The program then
// gives a wrong answer with no message.  The doors must be right with and without
// the patch.  Each probe below has the shape that the defect needs:
//   - The count is a constant inside an object that goes by value through two
//     functions.
//   - A static object with a guard stands between the constant and its reads, so
//     the count comes to the door across some branches.
//   - The door stands in a loop, in a function that GCC puts in line late.  Such
//     a function has one caller, so each probe is a template with its own number
//     and its own static object.
// GCC puts these functions in line only at -O2 and -O3.  So only a Release
// build can fail here, and a debug build shows nothing.
//
// test/shape/check_constant_question.py watches the compiler itself.

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/MemoryBodies.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::foundation::core::FixedArray;
using ::foundation::core::FixedText;
using ::foundation::core::none;
using ::foundation::core::Option;
using ::foundation::core::some;
using ::foundation::core::TextView;
using ::foundation::core::View;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A list of names with a value.  A semicolon ends each of the four parts.
struct NameList {
    FixedText<4096> text{};
    bool is_read = false;
};

[[nodiscard, gnu::noipa]] bool read_names(FixedText<4096>& text) noexcept {
    return text.append(TextView{"HOME=/x;NAME_WITH_THIRTY_ONE_CHARACTERS=1;CRUCIBLE_BENCH_CORE_ORDER=5;C=7;"}).is_ok();
}

// The list of one probe, which its first reader fills.  The guard of the static
// object puts the branches between a constant count and the reads of the count.
template <class Probe>
[[nodiscard]] inline TextView start_names() noexcept {
    static NameList const names = []() noexcept {
        NameList read;
        read.is_read = read_names(read.text);
        return read;
    }();
    return names.text.view();
}

[[nodiscard]] constexpr TextView part_after(TextView text, std::size_t count) noexcept {
    return count >= text.size() ? TextView{} : text.window(count, text.size() - count).value_or(TextView{});
}

// How a probe compares a part of the list with the name.
enum class NameTest : std::uint8_t {
    by_prefix,
    by_equality
};

// The doors that write zero to a count of bytes and ask GCC for the count.
enum class ZeroDoor : std::uint8_t {
    clear_kept,
    fill_past_caches,
};

// The names of the static objects of the probes.
template <NameTest Test, std::size_t Number>
struct NameProbe;
template <std::size_t Number>
struct ViewProbe;
template <ZeroDoor Door, std::size_t Number>
struct ZeroProbe;

// The value of a name, or no value when the list does not hold it.
template <NameTest Test, std::size_t Number>
[[nodiscard]] inline Option<TextView> find_value(TextView names, TextView name) noexcept {
    TextView rest = names;
    while (rest.size() != 0) {
        std::size_t const end = ::foundation::core::find(rest, ';').value_or(rest.size());
        TextView const variable = rest.prefix_up_to(end);
        rest = part_after(rest, end + 1);
        bool is_named = false;
        if constexpr (Test == NameTest::by_prefix) {
            is_named = ::foundation::core::starts_with(variable, name);
        } else {
            is_named = variable.prefix_up_to(name.size()) == name;
        }
        if (is_named && ::foundation::core::starts_with(part_after(variable, name.size()), TextView{"="})) {
            return some(part_after(variable, name.size() + 1));
        }
    }
    return none;
}

template <NameTest Test, std::size_t Number>
[[nodiscard]] inline Option<TextView> value_of(TextView name) noexcept {
    return find_value<Test, Number>(start_names<NameProbe<Test, Number>>(), name);
}

// The one character of a value, or a question mark for each other value.
[[nodiscard]] inline char letter_of(Option<TextView> value) noexcept {
    TextView const text = std::move(value).value_or(TextView{});
    if (text.size() != 1) return '?';
    for (char const letter : text)
        return letter;
    return '?';
}

template <NameTest Test>
void test_name_is_found() {
    CRUCIBLE_TEST_ASSERT(kTest, letter_of(value_of<Test, 0>(TextView{"CRUCIBLE_BENCH_CORE_ORDER"})) == '5');
    CRUCIBLE_TEST_ASSERT(kTest, letter_of(value_of<Test, 1>(TextView{"NAME_WITH_THIRTY_ONE_CHARACTERS"})) == '1');
    CRUCIBLE_TEST_ASSERT(kTest, letter_of(value_of<Test, 2>(TextView{"C"})) == '7');
    CRUCIBLE_TEST_ASSERT(kTest, letter_of(value_of<Test, 3>(TextView{"CRUCIBLE_BENCH_CORE_OTHER"})) == '?');
}

using Numbers = FixedArray<std::uint32_t, 8>;
constexpr Numbers kNumbers{1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};

// The numbers of kNumbers, which GCC does not know.
[[nodiscard, gnu::noipa]] Numbers read_numbers() noexcept { return kNumbers; }

// The count of the semicolons of the list at which the first numbers are the
// wanted ones.
template <std::size_t Number>
[[nodiscard]] inline std::size_t count_equal_runs(TextView names, View<std::uint32_t const> wanted) noexcept {
    std::size_t runs = 0;
    for (char const letter : names) {
        if (letter != ';') continue;
        Numbers const numbers = read_numbers();
        View<std::uint32_t const> const first = numbers.view().prefix_up_to(wanted.size());
        if (::foundation::core::equal(first, wanted)) ++runs;
    }
    return runs;
}

template <std::size_t Number>
[[nodiscard]] inline std::size_t count_runs(View<std::uint32_t const> wanted) noexcept {
    return count_equal_runs<Number>(start_names<ViewProbe<Number>>(), wanted);
}

void test_view_is_equal() {
    CRUCIBLE_TEST_ASSERT(kTest, count_runs<0>(kNumbers.view().prefix_up_to(5)) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, count_runs<1>(kNumbers.view().prefix_up_to(8)) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, count_runs<2>(kNumbers.view().suffix_after(3)) == 0);
}

constexpr std::uint64_t kMark = 0x5A5A5A5A5A5A5A5A;
using MarkedWords = FixedArray<std::uint64_t, 8>;

[[nodiscard, gnu::noipa]] MarkedWords read_marks() noexcept {
    return MarkedWords{kMark, kMark, kMark, kMark, kMark, kMark, kMark, kMark};
}

struct ZeroPlan {
    std::uint64_t rounds = 0;
    std::uint64_t count = 0;
};

template <ZeroDoor Door>
[[gnu::always_inline]] inline void write_zeros(MarkedWords& words, ZeroPlan plan) noexcept {
    if constexpr (Door == ZeroDoor::clear_kept) {
        ::foundation::os::clear_kept(static_cast<void*>(__builtin_addressof(words)), plan.count);
    } else {
        ::foundation::os::fill_run<::foundation::os::StoreClass::past_caches>(
            static_cast<unsigned char*>(static_cast<void*>(__builtin_addressof(words))), static_cast<unsigned char>(0),
            plan.count);
    }
}

// The count of the marks that stay after the zeros at each semicolon of the list.
template <ZeroDoor Door, std::size_t Number>
[[nodiscard]] inline std::size_t count_marks_after(TextView names, ZeroPlan plan) noexcept {
    std::size_t marks = 0;
    for (char const letter : names) {
        if (letter != ';') continue;
        for (std::uint64_t round = 0; round != plan.rounds; ++round) {
            MarkedWords words = read_marks();
            write_zeros<Door>(words, plan);
            for (std::uint64_t const word : words) {
                if (word == kMark) ++marks;
            }
        }
    }
    return marks;
}

template <ZeroDoor Door, std::size_t Number>
[[nodiscard]] inline std::size_t count_marks(ZeroPlan plan) noexcept {
    return count_marks_after<Door, Number>(start_names<ZeroProbe<Door, Number>>(), plan);
}

// The list has four semicolons.  Zeros in 24 bytes leave five of the eight words,
// and a write that is gone leaves each word.
template <ZeroDoor Door>
void test_zeros_are_written() {
    CRUCIBLE_TEST_ASSERT(kTest, count_marks<Door, 0>(ZeroPlan{.rounds = 2, .count = 24}) == 4 * 2 * 5);
    CRUCIBLE_TEST_ASSERT(kTest, count_marks<Door, 1>(ZeroPlan{.rounds = 1, .count = 64}) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, count_marks<Door, 2>(ZeroPlan{.rounds = 3, .count = 64}) == 0);
}

}  // namespace

int main() {
    test_name_is_found<NameTest::by_prefix>();
    test_name_is_found<NameTest::by_equality>();
    test_view_is_equal();
    test_zeros_are_written<ZeroDoor::clear_kept>();
    test_zeros_are_written<ZeroDoor::fill_past_caches>();
    ::fixy::check::pass(kTest, "test_core_known_count: all tests passed\n");
    return 0;
}
