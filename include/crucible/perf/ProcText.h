#pragma once

// The reads of the numbers of /proc and /sys text: a decimal or a hexadecimal
// count at the start of a text, the count of a named line, a named column of
// /proc/net/snmp, and the hit ratio of the NUMA counters.  The kernel writes
// the text, and a count can be any value of 64 bits.  So each read and each sum
// or product of counts is checked, and a value that does not fit 64 bits gives
// no value.  A text with no number gives no value too, and not zero, because
// zero is a count that the kernel can report.
//
// Each function borrows the characters of a TextView of the base, and reads
// no file.  crucible/perf/ProcGauges.h reads the files.

#include <crucible/topology/TextFields.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::proc_text {

[[nodiscard]] constexpr bool is_blank(char character) noexcept { return character == ' ' || character == '\t'; }

[[nodiscard]] constexpr bool is_decimal_digit(char character) noexcept { return character >= '0' && character <= '9'; }

[[nodiscard]] constexpr bool is_hex_digit(char character) noexcept {
    return is_decimal_digit(character) || (character >= 'a' && character <= 'f')
        || (character >= 'A' && character <= 'F');
}

// The count of the leading characters of text that satisfy predicate.
// Complexity: linear in that count.
template <class Predicate>
[[nodiscard]] constexpr std::size_t leading_count(::fixy::TextView text, Predicate predicate) noexcept {
    std::size_t count = 0;
    for (char const character : text) {
        if (!predicate(character)) break;
        ++count;
    }
    return count;
}

// The first count characters of text.  The caller keeps count at most the
// size of the text.
[[nodiscard]] constexpr ::fixy::TextView prefix(::fixy::TextView text, std::size_t count) noexcept {
    return text.window(0, count).value_or(::fixy::TextView{});
}

// The characters of text after its first count characters, or no character
// when the text holds fewer.
[[nodiscard]] constexpr ::fixy::TextView suffix(::fixy::TextView text, std::size_t count) noexcept {
    std::size_t const start = ::fixy::min(count, text.size());
    return text.window(start, text.size() - start).value_or(::fixy::TextView{});
}

constexpr void skip_blanks(::fixy::TextView& text) noexcept { text = suffix(text, leading_count(text, is_blank)); }

// The decimal number after the blanks at the start of text, or no value when no
// digit follows them or the digits do not fit 64 bits.  The text then starts
// after the last digit, so a read at a sign or at a letter does not move past
// it.  Complexity: linear in the count of the digits.
[[nodiscard]] constexpr ::fixy::Option<std::uint64_t> take_decimal(::fixy::TextView& text) noexcept {
    skip_blanks(text);
    std::size_t const count = leading_count(text, is_decimal_digit);
    ::fixy::TextView const digits = prefix(text, count);
    text = suffix(text, count);
    return ::fixy::parse<std::uint64_t>(digits).ok();
}

// The hexadecimal digits at the start of text, the form in which
// /proc/net/softnet_stat and /proc/net/tcp write their counters, or no value
// when no digit is there or the digits do not fit 64 bits.  The text then
// starts after the last digit.  Complexity: linear in the count of the digits.
[[nodiscard]] constexpr ::fixy::Option<std::uint64_t> take_hex(::fixy::TextView& text) noexcept {
    std::size_t const count = leading_count(text, is_hex_digit);
    ::fixy::TextView const digits = prefix(text, count);
    text = suffix(text, count);
    return ::foundation::core::parse_hex<std::uint64_t>(digits).ok();
}

// The words after label on the first line of text whose first word is label,
// or no value when no line starts with it.  The text then starts at the line
// after that one.  Complexity: linear in the characters that it passes.
[[nodiscard]] constexpr ::fixy::Option<::fixy::TextView> take_line_of(::fixy::TextView& text,
                                                                      ::fixy::TextView label) noexcept {
    while (text.size() > 0) {
        ::fixy::TextView line = topology::text::take_line(text);
        if (topology::text::take_word(line) == label) return ::fixy::some(line);
    }
    return ::fixy::none;
}

// The count on the line "<name> <count>" of text, the form of /proc/vmstat, or
// no value when no line has the name or its word is not a count of 64 bits.
[[nodiscard]] constexpr ::fixy::Option<std::uint64_t> count_of_line(::fixy::TextView text,
                                                                    ::fixy::TextView name) noexcept {
    return take_line_of(text, name).and_then([](::fixy::TextView words) noexcept {
        return ::fixy::parse<std::uint64_t>(topology::text::take_word(words)).ok();
    });
}

// A column of /proc/net/snmp: the first word of the two lines of its protocol,
// such as "Tcp:", and the name of the column, such as "CurrEstab".
struct SnmpColumn {
    ::fixy::TextView protocol{};
    ::fixy::TextView name{};
};

// The count in a column of /proc/net/snmp.  The file has two lines for each
// protocol: the names of its columns, and then their values.  A value can have
// a sign, such as the -1 of MaxConn for a host with no limit, so the walk goes
// from word to word.  It gives no value when the text has no such column, or
// when its word is not a count of 64 bits.  Complexity: linear in the text.
[[nodiscard]] constexpr ::fixy::Option<std::uint64_t> snmp_count(::fixy::TextView text, SnmpColumn column) noexcept {
    ::fixy::TextView names = take_line_of(text, column.protocol).value_or(::fixy::TextView{});
    ::fixy::TextView values = take_line_of(text, column.protocol).value_or(::fixy::TextView{});
    while (names.size() > 0) {
        ::fixy::TextView const name = topology::text::take_word(names);
        ::fixy::TextView const value = topology::text::take_word(values);
        if (name == column.name) return ::fixy::parse<std::uint64_t>(value).ok();
    }
    return ::fixy::none;
}

// The sum of a count and the value of a read, or no value when the read has
// no value or the sum does not fit 64 bits.  A gauge that sums its counts
// folds each read with it, so one count past 64 bits makes the gauge give no
// reading.  The sum is commutative, so the two arguments can swap with no
// change of meaning.
[[nodiscard]] constexpr ::fixy::Option<std::uint64_t> add_read(::fixy::Option<std::uint64_t> total,
                                                               ::fixy::Option<std::uint64_t> read) noexcept {
    return std::move(total).and_then([&read](std::uint64_t sum) noexcept {
        return std::move(read).and_then(
            [sum](std::uint64_t value) noexcept { return ::fixy::checked_add(sum, value); });
    });
}

// The two NUMA counters of /proc/vmstat: the allocations that got memory of
// their own node, and the allocations that did not.
struct NumaCounts {
    std::uint64_t hit = 0;
    std::uint64_t miss = 0;
};

// The share of the hits in the allocations, in hundredths of a percent, and
// zero when no allocation is counted.  The function halves the two counts
// until the hits times 10000 and the sum of the two counts fit 64 bits.  A
// halving occurs only for a count of at least 2^50, so it changes the ratio
// by far less than one hundredth of a percent.  Complexity: at most 64
// halvings.
[[nodiscard]] constexpr std::uint64_t numa_hit_ratio_x100(NumaCounts counts) noexcept {
    constexpr std::uint64_t kHundredthsOfAPercent = 10000;
    std::uint64_t hit = counts.hit;
    std::uint64_t miss = counts.miss;
    while (::fixy::checked_mul(hit, kHundredthsOfAPercent).is_none() || ::fixy::checked_add(hit, miss).is_none()) {
        hit >>= 1U;
        miss >>= 1U;
    }
    std::uint64_t const denominator = hit + miss;
    return denominator == 0 ? 0 : (hit * kHundredthsOfAPercent) / denominator;
}

// One poll of counts that the kernel holds in 32 bits each: their sum, and how many they are.
struct CountPoll final {
    std::uint64_t sum = 0;
    std::uint64_t counts = 0;
};

// The total of such counts over the polls, which never goes back.
//
// A count starts again at zero after 2^32 events, and the sum of the counts then goes back.
// The sum and the sum of the true counts are equal modulo 2^32.  So a sum that went back tells
// the growth modulo 2^32, which is the growth itself while all counts together grow by less
// than 2^32 between two polls.
//
// The kernel lists the counts of the CPUs that are online.  A poll with more or fewer counts
// than the one before it tells no growth, so it adds nothing.
class GrowingTotal final {
public:
    // The total after poll.  The first poll gives its sum.
    [[nodiscard]] constexpr std::uint64_t advance(CountPoll poll) noexcept {
        constexpr std::uint64_t kLowBits = 0xFFFFFFFF;
        if (last_.counts == 0) {
            total_ = poll.sum;
        } else if (poll.counts == last_.counts) {
            std::uint64_t const grown = ::fixy::wrapping_sub(poll.sum, last_.sum);
            total_ = ::fixy::saturating_add(total_, poll.sum < last_.sum ? grown & kLowBits : grown);
        }
        last_ = poll;
        return total_;
    }

private:
    std::uint64_t total_ = 0;
    // No counts before the first poll.
    CountPoll last_{};
};

}  // namespace crucible::perf::proc_text
