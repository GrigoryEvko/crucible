// The probes of the == of two texts.
//
// test/shape/check_text_equal.py compiles this unit with its own command of
// the compile database, and it reads the calls and the count of the
// instructions of each probe below.  is_prefix_of_letters<Count> compares a
// text with a text of Count characters that GCC knows.  A count of at most 32
// stands in line, so the probe holds no call.  A count of 33 is the control:
// the check must see its call.  find_option compares one text with ten names,
// as a program that reads its arguments does.  is_same_text compares two
// texts whose counts only the run knows, with one call.  The last four probes
// ask for a prefix or a suffix, one time with 13 characters that GCC knows and
// one time with a text that only the run knows.
//
// Each probe takes its text by value, so the optimizer cannot fold the text
// into the code.  Each probe is [[gnu::used]] and [[gnu::noinline]], so the
// compiler emits it, and it is static, so its name stays in this unit.

#include <foundation/core/Algorithms.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

using ::foundation::core::TextView;

// 33 characters that differ, so no unit of a compare holds the bytes of another unit.
inline constexpr TextView kLetters{"abcdefghijklmnopqrstuvwxyz0123456"};

template <std::size_t Count>
    requires(Count <= kLetters.size())
[[gnu::used, gnu::noinline]] static bool is_prefix_of_letters(TextView text) noexcept {
    return text == kLetters.prefix_up_to(Count);
}

// The count of the prefixes that the text equals.  The calls make the probe of each
// count, and the check reads the probes and not this function.
template <std::size_t... Counts>
[[nodiscard]] static std::uint32_t count_equal_prefixes(TextView text) noexcept {
    return (std::uint32_t{is_prefix_of_letters<Counts>(text)} + ...);
}

[[gnu::used, gnu::noinline]] static std::uint32_t use_each_count(TextView text) noexcept {
    return count_equal_prefixes<1, 2, 3, 4, 7, 8, 13, 16, 20, 31, 32, 33>(text);
}

// The position of the name of an option, or 0 for a text that is no option.
[[gnu::used, gnu::noinline]] static std::uint32_t find_option(TextView text) noexcept {
    if (text == TextView{"-j"}) return 1;
    if (text == TextView{"--help"}) return 2;
    if (text == TextView{"--jobs"}) return 3;
    if (text == TextView{"--base"}) return 4;
    if (text == TextView{"--tree"}) return 5;
    if (text == TextView{"--parallel"}) return 6;
    if (text == TextView{"--keep-going"}) return 7;
    if (text == TextView{"--older-than"}) return 8;
    if (text == TextView{"--budget-reason"}) return 9;
    if (text == TextView{"--all-configurations"}) return 10;
    return 0;
}

[[gnu::used, gnu::noinline]] static bool is_same_text(TextView left, TextView right) noexcept { return left == right; }

[[gnu::used, gnu::noinline]] static bool is_after_known_prefix(TextView text) noexcept {
    return ::foundation::core::starts_with(text, kLetters.prefix_up_to(13));
}

[[gnu::used, gnu::noinline]] static bool is_before_known_suffix(TextView text) noexcept {
    return ::foundation::core::ends_with(text, kLetters.prefix_up_to(13));
}

[[gnu::used, gnu::noinline]] static bool is_after_prefix(TextView text, TextView prefix) noexcept {
    return ::foundation::core::starts_with(text, prefix);
}

[[gnu::used, gnu::noinline]] static bool is_before_suffix(TextView text, TextView suffix) noexcept {
    return ::foundation::core::ends_with(text, suffix);
}

}  // namespace crucible::shape
