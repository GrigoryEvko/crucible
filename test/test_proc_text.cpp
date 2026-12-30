// The number reads of crucible/perf/ProcText.h, which read the counts of /proc
// text.  A count that does not fit 64 bits gives no value, and so do a sum and
// a product of counts.  A text with no count at its place gives no value too:
// a sign, a missing line and a missing column do not read as zero.

#include <crucible/perf/ProcText.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace proc_text = crucible::perf::proc_text;

// The value of the decimal read at the start of text, and the characters
// after it.
struct Taken {
    ::fixy::Option<std::uint64_t> value{};
    ::fixy::TextView rest{};
};

[[nodiscard]] Taken taken_decimal(::fixy::TextView text) noexcept {
    ::fixy::Option<std::uint64_t> value = proc_text::take_decimal(text);
    return Taken{.value = value, .rest = text};
}

[[nodiscard]] Taken taken_hex(::fixy::TextView text) noexcept {
    ::fixy::Option<std::uint64_t> value = proc_text::take_hex(text);
    return Taken{.value = value, .rest = text};
}

[[nodiscard]] bool holds(::fixy::Option<std::uint64_t> const& value, std::uint64_t expected) noexcept {
    return value.is_some_and([expected](std::uint64_t given) noexcept { return given == expected; });
}

void test_decimal_reads() {
    const Taken plain = taken_decimal(::fixy::TextView{"  4096 rest"});
    CRUCIBLE_TEST_ASSERT(kTest, holds(plain.value, 4096) && plain.rest == ::fixy::TextView{" rest"});
    CRUCIBLE_TEST_ASSERT(kTest, holds(taken_decimal(::fixy::TextView{"0"}).value, 0));
    const Taken word = taken_decimal(::fixy::TextView{" word"});
    CRUCIBLE_TEST_ASSERT(kTest, word.value.is_none() && "a text with no digit is not the count zero");
    CRUCIBLE_TEST_ASSERT(kTest, word.rest == ::fixy::TextView{"word"});
    CRUCIBLE_TEST_ASSERT(kTest, taken_decimal(::fixy::TextView{"-1"}).value.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, taken_decimal(::fixy::TextView{""}).value.is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest, holds(taken_decimal(::fixy::TextView{"18446744073709551615"}).value, ::fixy::max_of<std::uint64_t>));
    const Taken wide = taken_decimal(::fixy::TextView{"123456789012345678901 rest"});
    CRUCIBLE_TEST_ASSERT(kTest, wide.value.is_none() && "a count of 21 digits does not fit 64 bits");
    CRUCIBLE_TEST_ASSERT(kTest, wide.rest == ::fixy::TextView{" rest"} && "the read moves past each digit");
    CRUCIBLE_TEST_ASSERT(kTest, taken_decimal(::fixy::TextView{"18446744073709551616"}).value.is_none());
    ::fixy::check::pass(kTest, "  decimal_reads: PASSED\n");
}

void test_hex_reads() {
    const Taken counter = taken_hex(::fixy::TextView{"00ff3a:rest"});
    CRUCIBLE_TEST_ASSERT(kTest, holds(counter.value, 0xff3a) && counter.rest == ::fixy::TextView{":rest"});
    CRUCIBLE_TEST_ASSERT(kTest,
                         holds(taken_hex(::fixy::TextView{"FFFFFFFFFFFFFFFF"}).value, ::fixy::max_of<std::uint64_t>));
    const Taken wide = taken_hex(::fixy::TextView{"1FFFFFFFFFFFFFFFF "});
    CRUCIBLE_TEST_ASSERT(kTest, wide.value.is_none() && "17 hexadecimal digits do not fit 64 bits");
    CRUCIBLE_TEST_ASSERT(kTest, wide.rest == ::fixy::TextView{" "});
    CRUCIBLE_TEST_ASSERT(kTest, holds(taken_hex(::fixy::TextView{"00000000"}).value, 0));
    CRUCIBLE_TEST_ASSERT(kTest, taken_hex(::fixy::TextView{":00"}).value.is_none()
                                    && "a text with no digit is not the count zero");
    ::fixy::check::pass(kTest, "  hex_reads: PASSED\n");
}

// Two protocols of /proc/net/snmp as Linux 7.2 prints them.  MaxConn of Tcp has the value
// -1, and CurrEstab stands after it.
constexpr ::fixy::TextView kSnmpText{
    "Ip: Forwarding DefaultTTL InReceives InHdrErrors InAddrErrors ForwDatagrams InUnknownProtos InDiscards "
    "InDelivers OutRequests OutDiscards OutNoRoutes\n"
    "Ip: 2 64 716613365 0 2 0 0 5 716612913 606647673 10188 430\n"
    "Tcp: RtoAlgorithm RtoMin RtoMax MaxConn ActiveOpens PassiveOpens AttemptFails EstabResets CurrEstab InSegs\n"
    "Tcp: 1 200 120000 -1 20814 3698 311 1385 37 233155663\n"};

[[nodiscard]] ::fixy::Option<std::uint64_t> snmp_of(::fixy::TextView text, ::fixy::TextView protocol,
                                                    ::fixy::TextView name) noexcept {
    return proc_text::snmp_count(text, {.protocol = protocol, .name = name});
}

void test_snmp_columns() {
    constexpr ::fixy::TextView kIp{"Ip:"};
    constexpr ::fixy::TextView kTcp{"Tcp:"};
    constexpr ::fixy::TextView kEstablished{"CurrEstab"};
    CRUCIBLE_TEST_ASSERT(kTest, holds(snmp_of(kSnmpText, kTcp, kEstablished), 37)
                                    && "a column after a value with a sign gives its own value");
    CRUCIBLE_TEST_ASSERT(kTest, holds(snmp_of(kSnmpText, kTcp, ::fixy::TextView{"InSegs"}), 233155663));
    CRUCIBLE_TEST_ASSERT(kTest, holds(snmp_of(kSnmpText, kIp, ::fixy::TextView{"InDiscards"}), 5));
    CRUCIBLE_TEST_ASSERT(kTest, holds(snmp_of(kSnmpText, kIp, ::fixy::TextView{"OutDiscards"}), 10188));
    CRUCIBLE_TEST_ASSERT(kTest, snmp_of(kSnmpText, kTcp, ::fixy::TextView{"MaxConn"}).is_none()
                                    && "a value with a sign is not a count");
    CRUCIBLE_TEST_ASSERT(kTest, snmp_of(kSnmpText, kIp, kEstablished).is_none()
                                    && "a column of another protocol is not in this one");
    CRUCIBLE_TEST_ASSERT(kTest, snmp_of(kSnmpText, ::fixy::TextView{"Udp:"}, kEstablished).is_none());
    // A text that ends inside of the protocol has the name and not the value.
    CRUCIBLE_TEST_ASSERT(kTest, snmp_of(::fixy::TextView{"Tcp: MaxConn CurrEstab\n"}, kTcp, kEstablished).is_none());
    CRUCIBLE_TEST_ASSERT(kTest,
                         snmp_of(::fixy::TextView{"Tcp: MaxConn CurrEstab\nTcp: -1\n"}, kTcp, kEstablished).is_none());
    ::fixy::check::pass(kTest, "  snmp_columns: PASSED\n");
}

void test_named_lines() {
    constexpr ::fixy::TextView kVmstat{"numa_hit 303889098586\nthp_split_page_failed 1492\nthp_split_page 1571878\n"
                                       "thp_split_pud 0\nnuma_miss 13389065841"};
    CRUCIBLE_TEST_ASSERT(kTest, holds(proc_text::count_of_line(kVmstat, ::fixy::TextView{"numa_hit"}), 303889098586));
    CRUCIBLE_TEST_ASSERT(kTest, holds(proc_text::count_of_line(kVmstat, ::fixy::TextView{"thp_split_page"}), 1571878)
                                    && "a longer name is another line");
    CRUCIBLE_TEST_ASSERT(kTest, holds(proc_text::count_of_line(kVmstat, ::fixy::TextView{"thp_split_pud"}), 0));
    CRUCIBLE_TEST_ASSERT(kTest, holds(proc_text::count_of_line(kVmstat, ::fixy::TextView{"numa_miss"}), 13389065841)
                                    && "the last line needs no newline");
    CRUCIBLE_TEST_ASSERT(kTest, proc_text::count_of_line(kVmstat, ::fixy::TextView{"thp_split_pmd"}).is_none()
                                    && "a missing line is not the count zero");
    CRUCIBLE_TEST_ASSERT(
        kTest, proc_text::count_of_line(::fixy::TextView{"numa_hit\n"}, ::fixy::TextView{"numa_hit"}).is_none());
    ::fixy::check::pass(kTest, "  named_lines: PASSED\n");
}

void test_numa_hit_ratio() {
    using proc_text::NumaCounts;
    CRUCIBLE_TEST_ASSERT(kTest, proc_text::numa_hit_ratio_x100(NumaCounts{.hit = 3, .miss = 1}) == 7500);
    CRUCIBLE_TEST_ASSERT(kTest,
                         proc_text::numa_hit_ratio_x100(NumaCounts{}) == 0 && "no allocation gives the ratio zero");
    constexpr std::uint64_t kLarge = std::uint64_t{1} << 62U;
    CRUCIBLE_TEST_ASSERT(kTest, proc_text::numa_hit_ratio_x100(NumaCounts{.hit = kLarge, .miss = kLarge}) == 5000
                                    && "a numa_hit of 2^62 gives the ratio of its counts");
    CRUCIBLE_TEST_ASSERT(kTest, proc_text::numa_hit_ratio_x100(NumaCounts{.hit = kLarge, .miss = 0}) == 10000);
    CRUCIBLE_TEST_ASSERT(kTest, proc_text::numa_hit_ratio_x100(NumaCounts{.hit = ::fixy::max_of<std::uint64_t>,
                                                                          .miss = ::fixy::max_of<std::uint64_t>})
                                        == 5000
                                    && "a sum of two counts past 64 bits gives the ratio of its counts");
    ::fixy::check::pass(kTest, "  numa_hit_ratio: PASSED\n");
}

// The sum of true, a count for each CPU, as the kernel gives it: each count modulo 2^32.
template <std::size_t Cpus>
[[nodiscard]] proc_text::CountPoll poll_of(::fixy::FixedArray<std::uint64_t, Cpus> const& true_counts) {
    proc_text::CountPoll poll{.sum = 0, .counts = Cpus};
    for (std::uint64_t const count : true_counts)
        poll.sum += count % (std::uint64_t{1} << 32U);
    return poll;
}

void test_growing_total() {
    constexpr std::uint64_t kWrap = std::uint64_t{1} << 32U;
    proc_text::GrowingTotal total{};
    ::fixy::FixedArray<std::uint64_t, 3> counts{kWrap - 10, 500, kWrap - 1};
    std::uint64_t const first = total.advance(poll_of(counts));
    CRUCIBLE_TEST_ASSERT(kTest, first == 2 * kWrap + 489);
    // Two of the three counts wrap, and the sum of the kernel goes back.
    counts = ::fixy::FixedArray<std::uint64_t, 3>{kWrap + 90, 700, kWrap + 4};
    CRUCIBLE_TEST_ASSERT(kTest, poll_of(counts).sum < first);
    CRUCIBLE_TEST_ASSERT(kTest, total.advance(poll_of(counts)) == first + 100 + 200 + 5);
    // A growth of more than 2^32 with no wrap counts whole.
    counts = ::fixy::FixedArray<std::uint64_t, 3>{2 * kWrap - 1, kWrap - 1, 2 * kWrap - 1};
    std::uint64_t const large = total.advance(poll_of(counts));
    CRUCIBLE_TEST_ASSERT(kTest, large - first > 2 * kWrap);
    // A CPU goes off and takes its count with it, and later it comes back.
    ::fixy::FixedArray<std::uint64_t, 2> const fewer{5, 6};
    CRUCIBLE_TEST_ASSERT(kTest, total.advance(poll_of(fewer)) == large);
    CRUCIBLE_TEST_ASSERT(kTest, total.advance(poll_of(counts)) == large);
    CRUCIBLE_TEST_ASSERT(kTest, total.advance(poll_of(counts)) == large);
    ::fixy::check::pass(kTest, "  growing_total: PASSED\n");
}

}  // namespace

int main() {
    test_growing_total();
    test_decimal_reads();
    test_hex_reads();
    test_snmp_columns();
    test_named_lines();
    test_numa_hit_ratio();
    ::fixy::check::pass(kTest, "test_proc_text: all tests passed\n");
    return 0;
}
