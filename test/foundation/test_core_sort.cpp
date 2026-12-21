// Tests of foundation/core/Sort.h: each network of up to 20 elements on each
// input of zeros and ones, the networks and the stable sort against a naive
// sort of the total order of IEEE 754, the stability of the stable sort, the
// paths of driftsort (few keys, runs of the input, the fallback of the
// quicksort under the adversary of McIlroy), the error of an order that is
// not a strict weak order, the radix sort and the orders by key
// against the comparator form, the runs of each sort entry inside buffers of
// their exact count, and the ordered searches against a scan.
//
// Each sort of a Philox input prints the digest of its sorted runs through
// output_digest of fixy/check/Check.h, one name for each sort form.  The
// runner of repetitions compares the digests across runs, and the level leg
// compares them across x86 levels.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include "golden_digest.h"
#include "philox_stream.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::crucible::test::golden::fold_output;
using ::crucible::test::golden::fold_outputs;
using ::crucible::test::golden::kFnvOffset;
using ::foundation::core::HeapArray;
using ::foundation::core::View;

using ::fixy::check::output_digest;
using ::fixy::check::OutputDigest;

[[nodiscard]] ::foundation::effects::Alloc test_alloc() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The wire words of a batch of 64 inputs of zeros and ones: bit l of wire w
// is bit w of the input base + l.
[[nodiscard]] std::uint64_t wire_word(std::size_t wire, std::uint64_t base) noexcept {
    ::fixy::FixedArray<std::uint64_t, 6> const low_wires{0xAAAAAAAAAAAAAAAAu, 0xCCCCCCCCCCCCCCCCu, 0xF0F0F0F0F0F0F0F0u,
                                                         0xFF00FF00FF00FF00u, 0xFFFF0000FFFF0000u, 0xFFFFFFFF00000000u};
    if (wire < 6) return *low_wires.get(wire).expect("a test reads an element at or past the count of its array");
    return ((base >> wire) & 1u) != 0 ? ~std::uint64_t{0} : std::uint64_t{0};
}

// The network of N sorts each of the 2^N inputs of zeros and ones.  Each
// wire holds the bits of 64 inputs, so a comparator is an and and an or.
template <std::size_t N>
[[nodiscard]] bool network_sorts_each_binary_input() noexcept {
    constexpr auto plan = ::foundation::core::plan_sort_network<N>();
    std::uint64_t const inputs = std::uint64_t{1} << N;
    std::uint64_t const lanes = inputs < 64 ? ((std::uint64_t{1} << inputs) - 1) : ~std::uint64_t{0};
    auto const [is_sorted,
                wires] = ::fixy::build_fixed_array<std::uint64_t, N>([&plan, inputs, lanes](auto run) noexcept {
        View<std::uint64_t const> const wire_view = run.view();
        for (std::uint64_t base = 0; base < inputs; base += 64) {
            for (std::size_t wire = 0; wire < N; ++wire) {
                auto element = run.get_mut(wire).expect("a test reads an element at or past the count of its View");
                *element = wire_word(wire, base);
            }
            for (::foundation::core::Comparator const step : plan) {
                auto low = run.get_mut(step.low).expect("a test reads an element at or past the count of its View");
                auto high = run.get_mut(step.high).expect("a test reads an element at or past the count of its View");
                std::uint64_t const minimum = *low & *high;
                *high = *low | *high;
                *low = minimum;
            }
            for (std::size_t wire = 0; wire + 1 < N; ++wire) {
                std::uint64_t const below =
                    *wire_view.get(wire).expect("a test reads an element at or past the count of its View");
                std::uint64_t const above =
                    *wire_view.get(wire + 1).expect("a test reads an element at or past the count of its View");
                if ((below & ~above & lanes) != 0) return false;
            }
        }
        return true;
    });
    return is_sorted;
}

template <std::size_t... N>
[[nodiscard]] bool networks_sort(std::index_sequence<N...> /*counts*/) noexcept {
    return (network_sorts_each_binary_input<N + 2>() && ...);
}

void test_networks_sort_each_binary_input() {
    CRUCIBLE_TEST_ASSERT(kTest, networks_sort(std::make_index_sequence<19>{}));
}

// A float of each class: a NaN of each sign and some payloads, an infinity,
// a zero of each sign, a subnormal, and a normal number.
[[nodiscard]] float draw_special_float(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint32_t const word = stream.next_word();
    std::uint32_t const sign = word & 0x80000000u;
    switch (stream.below(6)) {
        case 0:
            return ::fixy::bit_cast<float>(sign | 0x7FC00000u | (word & 0x3Fu));
        case 1:
            return ::fixy::bit_cast<float>(sign | 0x7F800000u);
        case 2:
            return ::fixy::bit_cast<float>(sign);
        case 3:
            return ::fixy::bit_cast<float>(sign | (word & 0x7Fu));
        default:
            return ::fixy::bit_cast<float>(sign | (0x3F800000u + (word & 0x00FFFFFFu)));
    }
}

[[nodiscard]] std::uint32_t bits_of(float value) noexcept { return ::fixy::bit_cast<std::uint32_t>(value); }

// The naive sort: an insertion sort of the total order, by its key.
template <class Brand, std::size_t Extent>
void naive_sort(::foundation::core::ViewMut<float, Brand, Extent> values) noexcept {
    for (std::size_t index = 1; index < values.size(); ++index) {
        float const moving = *values.get(index).expect("a test reads an element at or past the count of its View");
        std::size_t position = index;
        while (position > 0
               && ::foundation::core::encode_total_order_key(moving) < ::foundation::core::encode_total_order_key(
                      *values.get(position - 1).expect("a test reads an element at or past the count of its View"))) {
            auto shifted = values.get_mut(position).expect("a test reads an element at or past the count of its View");
            *shifted = *values.get(position - 1).expect("a test reads an element at or past the count of its View");
            --position;
        }
        auto placed = values.get_mut(position).expect("a test reads an element at or past the count of its View");
        *placed = moving;
    }
}

[[nodiscard]] bool same_bits(View<float const> left, View<float const> right) noexcept {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (bits_of(*left.get(index).expect("a test reads an element at or past the count of its View"))
            != bits_of(*right.get(index).expect("a test reads an element at or past the count of its View"))) {
            return false;
        }
    }
    return true;
}

// True when two holders of floats hold elements of the same bits, through the
// read door of each.  The two arguments can swap with no change of meaning.
template <class Left, class Right>
[[nodiscard]] bool have_same_bits(Left const& left, Right const& right) noexcept {
    return left.with_view([&right](auto left_run) noexcept {
        return right.with_view([left_run](auto right_run) noexcept {
            return same_bits(View<float const>{left_run}, View<float const>{right_run});
        });
    });
}

// The network of N gives the bits of the naive sort, for floats of each
// class.  The result is the digest of the sorted runs of the trials.
template <std::size_t N>
[[nodiscard]] std::uint64_t check_network_on_floats(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t digest = kFnvOffset;
    for (int trial = 0; trial < 64; ++trial) {
        auto values = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, N>);
        values.with_mut([&stream](auto run) noexcept {
            for (float& value : run) {
                value = draw_special_float(stream);
            }
        });
        auto expected = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, N>);
        values.with_view([&expected](auto drawn) noexcept {
            expected.with_mut([drawn](auto run) noexcept { ::fixy::copy(std::move(run), drawn); });
        });
        expected.with_mut([](auto run) noexcept { naive_sort(std::move(run)); });
        values.with_mut([](auto out) noexcept { ::foundation::core::sort_by_network(std::move(out)); });
        CRUCIBLE_TEST_ASSERT(kTest, have_same_bits(values, expected));
        digest = values.with_view(
            [digest](auto sorted) noexcept { return fold_outputs(digest, View<float const>{sorted}); });
    }
    return digest;
}

void test_networks_agree_with_the_naive_sort() {
    ::crucible::test::PhiloxStream stream{0x50470001u};
    std::uint64_t digest = kFnvOffset;
    digest = fold_output(digest, check_network_on_floats<2>(stream));
    digest = fold_output(digest, check_network_on_floats<3>(stream));
    digest = fold_output(digest, check_network_on_floats<5>(stream));
    digest = fold_output(digest, check_network_on_floats<8>(stream));
    digest = fold_output(digest, check_network_on_floats<13>(stream));
    digest = fold_output(digest, check_network_on_floats<16>(stream));
    digest = fold_output(digest, check_network_on_floats<31>(stream));
    digest = fold_output(digest, check_network_on_floats<32>(stream));
    digest = fold_output(digest, check_network_on_floats<33>(stream));
    digest = fold_output(digest, check_network_on_floats<64>(stream));
    digest = fold_output(digest, check_network_on_floats<100>(stream));
    digest = fold_output(digest, check_network_on_floats<256>(stream));
    output_digest(kTest, ::fixy::TextView{"sort_by_network of special floats"}, OutputDigest{digest});
}

// The stable sort of owner with the scratch of scratch, through a frame of
// each.  True when the sort gave no error.
template <class Owner, class... Less>
[[nodiscard]] bool sort_through_frames(Owner& owner, Owner& scratch, Less const&... less) noexcept {
    bool is_sorted = false;
    owner = ::foundation::core::with_mut(std::move(owner), [&](auto elements) noexcept {
        scratch = ::foundation::core::with_mut(std::move(scratch), [&](auto room) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(elements), std::move(room), less...).is_ok();
        });
    });
    return is_sorted;
}

// A record with a key that many records share, and the position of the
// record in the input.
struct Keyed {
    std::uint32_t key = 0;
    std::uint32_t position = 0;
};

[[nodiscard]] bool is_below(Keyed const& left, Keyed const& right) noexcept { return left.key < right.key; }

// The digest of a run of records: the key and the position of each record, in
// the order of the run.
[[nodiscard]] std::uint64_t digest_of_records(View<Keyed const> records) noexcept {
    std::uint64_t digest = kFnvOffset;
    for (Keyed const& record : records) {
        digest = fold_output(digest, (std::uint64_t{record.key} << 32) | record.position);
    }
    return digest;
}

// The stable sort orders the records by key, keeps the input order of the
// records of one key, and keeps each record, for each count to 300 and the
// counts around each power of two to 2^16.
void test_sort_stably_is_stable() {
    ::crucible::test::PhiloxStream stream{0x50470002u};
    std::uint64_t digest = kFnvOffset;
    auto const by_key = [](Keyed const& left, Keyed const& right) noexcept { return is_below(left, right); };
    auto const check_count = [&](std::size_t count) noexcept {
        std::uint32_t position = 0;
        HeapArray<Keyed> records = ::foundation::core::mint_heap_array_with<Keyed>(
            test_alloc(),
            ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"),
            [&stream, &position, count](std::size_t) noexcept {
                Keyed const record{static_cast<std::uint32_t>(stream.below(1 + count / 4)), position};
                ++position;
                return record;
            });
        HeapArray<Keyed> scratch = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"), Keyed{});
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(records, scratch, by_key));
        HeapArray<std::uint8_t> seen = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint8_t>::expect_fits(count, "the count of the test fits a layout"),
            std::uint8_t{0});
        View<Keyed const> const sorted{records.view()};
        seen = ::foundation::core::with_mut(std::move(seen), [sorted, count](auto marks) noexcept {
            for (std::size_t index = 0; index < count; ++index) {
                Keyed const record =
                    *sorted.get(index).expect("a test reads an element at or past the count of its View");
                auto writer =
                    marks.get_mut(record.position).expect("a test reads an element at or past the count of its View");
                std::uint8_t& mark = *writer;
                CRUCIBLE_TEST_ASSERT(kTest, mark == 0);
                mark = 1;
                if (index == 0) continue;
                Keyed const before =
                    *sorted.get(index - 1).expect("a test reads an element at or past the count of its View");
                CRUCIBLE_TEST_ASSERT(kTest, before.key < record.key
                                                || (before.key == record.key && before.position < record.position));
            }
        });
        digest = fold_output(digest, digest_of_records(sorted));
    };
    for (std::size_t count = 0; count <= 300; ++count) {
        check_count(count);
    }
    for (std::size_t power = 512; power <= std::size_t{1} << 16; power *= 2) {
        check_count(power - 1);
        check_count(power);
        check_count(power + 1);
    }
    output_digest(kTest, ::fixy::TextView{"sort_stably of records with shared keys"}, OutputDigest{digest});
}

// The stable sort of floats of each class gives the bits of the naive sort.
void test_sort_stably_agrees_with_the_naive_sort() {
    ::crucible::test::PhiloxStream stream{0x50470003u};
    std::uint64_t digest = kFnvOffset;
    ::fixy::FixedArray<std::size_t, 8> const counts{0, 1, 2, 31, 32, 33, 100, 1500};
    for (std::size_t const count : counts) {
        HeapArray<float> values = ::foundation::core::mint_heap_array_with<float>(
            test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
            [&stream](std::size_t) noexcept { return draw_special_float(stream); });
        HeapArray<float> expected =
            ::foundation::core::mint_heap_array_copy<float>(test_alloc(), View<float const>{values.view()});
        expected =
            ::foundation::core::with_mut(std::move(expected), [](auto run) noexcept { naive_sort(std::move(run)); });
        HeapArray<float> scratch = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0f);
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(values, scratch));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(View<float const>{values.view()}, View<float const>{expected.view()}));
        digest = fold_outputs(digest, View<float const>{values.view()});
    }
    output_digest(kTest, ::fixy::TextView{"sort_stably of special floats"}, OutputDigest{digest});
}

// Records in key order stay in place, and records in the reverse key order
// come out in key order with the input order of each key.  An input in key
// order is one sorted run of the merge tree.  The reverse order with ties has
// no strictly descending run longer than one key, so it takes the small sorts
// and the quicksort.
void test_sort_stably_of_ordered_runs() {
    auto const by_key = [](Keyed const& left, Keyed const& right) noexcept { return is_below(left, right); };
    ::fixy::FixedArray<std::size_t, 9> const counts{1, 31, 32, 33, 64, 65, 300, 1000, 4097};
    for (std::size_t const count : counts) {
        std::uint32_t position = 0;
        HeapArray<Keyed> records = ::foundation::core::mint_heap_array_with<Keyed>(
            test_alloc(),
            ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"),
            [&position](std::size_t) noexcept {
                Keyed const record{position / 3, position};
                ++position;
                return record;
            });
        HeapArray<Keyed> scratch = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"), Keyed{});
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(records, scratch, by_key));
        position = 0;
        for (Keyed const record : records) {
            CRUCIBLE_TEST_ASSERT(kTest, record.key == position / 3 && record.position == position);
            ++position;
        }
        auto const last = static_cast<std::uint32_t>(count - 1);
        position = 0;
        records = ::foundation::core::with_mut(std::move(records), [last, &position](auto cells) noexcept {
            for (Keyed& record : cells) {
                record = Keyed{(last - position) / 3, position};
                ++position;
            }
        });
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(records, scratch, by_key));
        View<Keyed const> const sorted{records.view()};
        for (std::size_t index = 1; index < count; ++index) {
            Keyed const before =
                *sorted.get(index - 1).expect("a test reads an element at or past the count of its View");
            Keyed const record = *sorted.get(index).expect("a test reads an element at or past the count of its View");
            CRUCIBLE_TEST_ASSERT(kTest, before.key < record.key
                                            || (before.key == record.key && before.position < record.position));
        }
    }
}

// True when the records are in key order, the records of one key are in
// their input order, and each position of the input is there once.
[[nodiscard]] bool is_stable_order(View<Keyed const> sorted) noexcept {
    HeapArray<std::uint8_t> seen = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<std::uint8_t>::expect_fits(sorted.size(), "the count of the test fits a layout"),
        std::uint8_t{0});
    auto [is_stable, marked] = ::foundation::core::with_mut(std::move(seen), [sorted](auto marks) noexcept {
        for (std::size_t index = 0; index < sorted.size(); ++index) {
            Keyed const record = *sorted.get(index).expect("a test reads an element at or past the count of its View");
            if (record.position >= sorted.size()) return false;
            auto writer =
                marks.get_mut(record.position).expect("a test reads an element at or past the count of its View");
            std::uint8_t& mark = *writer;
            if (mark != 0) return false;
            mark = 1;
            if (index == 0) continue;
            Keyed const before =
                *sorted.get(index - 1).expect("a test reads an element at or past the count of its View");
            if (before.key > record.key || (before.key == record.key && before.position > record.position))
                return false;
        }
        return true;
    });
    static_cast<void>(marked.size());
    return is_stable;
}

// The records of count positions with the key of each position from a rule.
template <class KeyRule>
[[nodiscard]] HeapArray<Keyed> draw_records(std::size_t count, KeyRule rule) noexcept {
    std::uint32_t position = 0;
    return ::foundation::core::mint_heap_array_with<Keyed>(
        test_alloc(), ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"),
        [&rule, &position](std::size_t) noexcept {
            Keyed const record{rule(position), position};
            ++position;
            return record;
        });
}

// The stable sort of the records by key, and whether the result is in stable
// order.
[[nodiscard]] bool sorts_stably(HeapArray<Keyed>& records) noexcept {
    auto const by_key = [](Keyed const& left, Keyed const& right) noexcept { return is_below(left, right); };
    HeapArray<Keyed> scratch = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<Keyed>::expect_fits(records.size(), "the count of the test fits a layout"),
        Keyed{});
    return sort_through_frames(records, scratch, by_key) && is_stable_order(View<Keyed const>{records.view()});
}

// Records of two or four keys take the partition of the elements equivalent
// to the pivot, in the part of the quicksort above the small sorts.
void test_sort_stably_of_few_keys() {
    ::crucible::test::PhiloxStream stream{0x50470006u};
    std::uint64_t digest = kFnvOffset;
    ::fixy::FixedArray<std::size_t, 3> const counts{65536, 100003, 262147};
    for (std::size_t const count : counts) {
        HeapArray<Keyed> two =
            draw_records(count, [&](std::uint32_t) noexcept { return static_cast<std::uint32_t>(stream.below(2)); });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(two));
        digest = fold_output(digest, digest_of_records(View<Keyed const>{two.view()}));
        HeapArray<Keyed> four =
            draw_records(count, [&](std::uint32_t) noexcept { return static_cast<std::uint32_t>(stream.below(4)); });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(four));
        digest = fold_output(digest, digest_of_records(View<Keyed const>{four.view()}));
        HeapArray<Keyed> one = draw_records(count, [](std::uint32_t) noexcept { return std::uint32_t{7}; });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(one));
    }
    output_digest(kTest, ::fixy::TextView{"sort_stably of records with few keys"}, OutputDigest{digest});
}

// The runs of the input: one strictly descending run, which the merge tree
// reverses, runs of 500 records in alternate orders, which it merges, a saw of
// short runs, and an input in order with one record out of order.
void test_sort_stably_of_input_runs() {
    ::fixy::FixedArray<std::size_t, 4> const counts{4095, 4097, 65536, 100003};
    for (std::size_t const count : counts) {
        auto const last = static_cast<std::uint32_t>(count);
        HeapArray<Keyed> descending =
            draw_records(count, [&](std::uint32_t position) noexcept { return last - position; });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(descending));
        HeapArray<Keyed> alternate = draw_records(count, [&](std::uint32_t position) noexcept {
            return (position / 500) % 2 == 0 ? position : last - position;
        });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(alternate));
        HeapArray<Keyed> saw = draw_records(count, [](std::uint32_t position) noexcept { return position % 97; });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(saw));
        HeapArray<Keyed> almost = draw_records(
            count, [&](std::uint32_t position) noexcept { return position == last / 2 ? std::uint32_t{0} : position; });
        CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(almost));
    }
}

// The adversary of McIlroy (A Killer Adversary for Quicksort, 1999).  A gas
// key is above each solid key.  A compare of two gas keys first gives one of
// them the next solid key, so each answer agrees with the final keys.  The
// candidate is the gas key of the last compare that held one, and a compare of
// the candidate with a gas key freezes the candidate.  A quicksort with a
// pivot from a few samples then meets a pivot near an end of each run.
//
// The scan of the runs of driftsort compares neighbors, and that rule then
// gives the keys in order, one sorted run.  So the keys of the odd positions
// start solid: each run of the scan then ends after two elements, the input
// is one unsorted run, and the gas keys of the even positions, above each
// solid key, meet the adversary in the quicksort.
template <class Brand, std::size_t Extent>
class QuicksortAdversary {
public:
    explicit QuicksortAdversary(::foundation::core::ViewMut<std::uint32_t, Brand, Extent> keys) noexcept
        : keys_{std::move(keys)}, gas_{keys_.size()} {
        for (std::size_t index = 0; index < keys_.size(); ++index) {
            auto key = keys_.get_mut(index).expect("a test reads an element at or past the count of its View");
            *key = index % 2 == 0 ? static_cast<std::uint32_t>(gas_) : solid_++;
        }
    }

    [[nodiscard]] bool is_below(Keyed const& left, Keyed const& right) noexcept {
        auto left_writer =
            keys_.get_mut(left.position).expect("a test reads an element at or past the count of its View");
        auto right_writer =
            keys_.get_mut(right.position).expect("a test reads an element at or past the count of its View");
        std::uint32_t& left_key = *left_writer;
        std::uint32_t& right_key = *right_writer;
        if (left_key == gas_ && right_key == gas_) {
            if (left.position == candidate_) {
                left_key = solid_++;
            } else {
                right_key = solid_++;
            }
        }
        if (left_key == gas_) {
            candidate_ = left.position;
        } else if (right_key == gas_) {
            candidate_ = right.position;
        }
        return left_key < right_key;
    }

    // Gives each key that is still gas the next solid key, in the order of
    // the positions.
    void freeze_each() noexcept {
        for (std::size_t index = 0; index < keys_.size(); ++index) {
            auto writer = keys_.get_mut(index).expect("a test reads an element at or past the count of its View");
            std::uint32_t& key = *writer;
            if (key == gas_) key = solid_++;
        }
    }

private:
    ::foundation::core::ViewMut<std::uint32_t, Brand, Extent> keys_;
    std::size_t gas_ = 0;
    std::uint32_t solid_ = 0;
    std::uint32_t candidate_ = 0;
};

// The keys of the adversary make an input on which the quicksort meets a
// pivot near an end of each run, so it spends the budget of each path, and
// the eager merge tree sorts the rest.  The sort of that input stays stable
// and makes at most 3 n log2 n compares.  Each pivot of the adversary takes
// about 28 samples, so a quicksort with no budget makes about n^2 / 56
// compares: 5.1 n log2 n for 2^14 records, and about four times more for
// 2^16.  With the budget, 2^16 records take 1.53 n log2 n.
void test_sort_stably_bounds_the_adversary() {
    constexpr std::size_t count = std::size_t{1} << 16;
    HeapArray<std::uint32_t> keys = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<std::uint32_t>::expect_fits(count, "the count of the test fits a layout"),
        std::uint32_t{0});
    HeapArray<Keyed> probe = draw_records(count, [](std::uint32_t) noexcept { return std::uint32_t{0}; });
    HeapArray<Keyed> probe_scratch = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"),
        Keyed{});
    // The adversary keeps the ViewMut of the keys, so its whole life runs in the
    // frame of the keys.
    keys = ::foundation::core::with_mut(std::move(keys), [&probe, &probe_scratch](auto key_run) noexcept {
        QuicksortAdversary adversary{std::move(key_run)};
        auto const by_adversary = [&adversary](Keyed const& left, Keyed const& right) noexcept {
            return adversary.is_below(left, right);
        };
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(probe, probe_scratch, by_adversary));
        adversary.freeze_each();
    });
    View<std::uint32_t const> const frozen{keys.view()};
    HeapArray<Keyed> records = draw_records(count, [&](std::uint32_t position) noexcept {
        return *frozen.get(position).expect("a test reads an element at or past the count of its View");
    });
    std::size_t compares = 0;
    auto const by_counted_key = [&](Keyed const& left, Keyed const& right) noexcept {
        ++compares;
        return left.key < right.key;
    };
    HeapArray<Keyed> scratch = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<Keyed>::expect_fits(count, "the count of the test fits a layout"),
        Keyed{});
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(records, scratch, by_counted_key));
    CRUCIBLE_TEST_ASSERT(kTest, is_stable_order(View<Keyed const>{records.view()}));
    CRUCIBLE_TEST_ASSERT(kTest, compares <= 3 * count * 16);
}

// An enumeration of a signed base, and one of an unsigned base, for the keys
// of the radix sort.
enum class SignedTag : std::int16_t {
};
enum class ByteTag : std::uint8_t {
};

// The element of a word: the low bytes of the word, as T.
template <class T>
[[nodiscard]] T element_of_word(std::uint64_t word) noexcept {
    if constexpr (sizeof(T) == 1) {
        return ::fixy::bit_cast<T>(static_cast<std::uint8_t>(word));
    } else if constexpr (sizeof(T) == 2) {
        return ::fixy::bit_cast<T>(static_cast<std::uint16_t>(word));
    } else if constexpr (sizeof(T) == 4) {
        return ::fixy::bit_cast<T>(static_cast<std::uint32_t>(word));
    } else {
        return ::fixy::bit_cast<T>(word);
    }
}

// The bits of an element, in a word.
template <class T>
[[nodiscard]] std::uint64_t word_of_element(T value) noexcept {
    if constexpr (sizeof(T) == 1) {
        return ::fixy::bit_cast<std::uint8_t>(value);
    } else if constexpr (sizeof(T) == 2) {
        return ::fixy::bit_cast<std::uint16_t>(value);
    } else if constexpr (sizeof(T) == 4) {
        return ::fixy::bit_cast<std::uint32_t>(value);
    } else {
        return ::fixy::bit_cast<std::uint64_t>(value);
    }
}

// An element of T with many ties: a small value, a value with each high bit
// set, or a random word.  A float is a float of each class, and a double is
// a float of each class or a random word.
template <class T>
[[nodiscard]] T draw_element(::crucible::test::PhiloxStream& stream) noexcept {
    if constexpr (std::same_as<T, float>) {
        return draw_special_float(stream);
    } else {
        std::uint64_t const word = stream.next_wide();
        if constexpr (std::same_as<T, double>) {
            if (word % 2 == 0) return static_cast<double>(draw_special_float(stream));
            return ::fixy::bit_cast<double>(stream.next_wide());
        } else {
            switch (word % 3) {
                case 0:
                    return element_of_word<T>(word >> 60);
                case 1:
                    return element_of_word<T>(~(word >> 60));
                default:
                    return element_of_word<T>(stream.next_wide());
            }
        }
    }
}

// The radix sort of Ascending and the comparator form of the same order as a
// function of the caller give the same bits, for counts below and above
// stable_sort_radix_count, and on each side of radix_wide_digit_count, where
// a key of four bytes takes digits of 11 bits.  The result is the digest of
// the runs of the radix sort.
//
// The order of Ascending as a function of the caller.  It states its total
// order, so a sort of floats takes it.
struct AscendingOfCaller {
    static constexpr ::foundation::core::total_order_statement states_total_order{};

    template <class T>
    [[nodiscard]] constexpr bool operator()(T const& left, T const& right) const noexcept {
        return ::foundation::core::Ascending{}(left, right);
    }
};

template <class T>
[[nodiscard]] std::uint64_t check_radix_against_merge(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t digest = kFnvOffset;
    AscendingOfCaller const by_order{};
    ::fixy::FixedArray<std::size_t, 10> const counts{1, 255, 256, 257, 300, 1000, 4095, 4096, 4097, 20000};
    for (std::size_t const count : counts) {
        HeapArray<T> radix = ::foundation::core::mint_heap_array_with<T>(
            test_alloc(), ::foundation::core::HeapCount<T>::expect_fits(count, "the count of the test fits a layout"),
            [&stream](std::size_t) noexcept { return draw_element<T>(stream); });
        HeapArray<T> merged = ::foundation::core::mint_heap_array_copy<T>(test_alloc(), View<T const>{radix.view()});
        HeapArray<T> scratch = ::foundation::core::mint_heap_array(
            test_alloc(), ::foundation::core::HeapCount<T>::expect_fits(count, "the count of the test fits a layout"),
            T{});
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(radix, scratch));
        CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(merged, scratch, by_order));
        View<T const> const radix_view{radix.view()};
        View<T const> const merged_view{merged.view()};
        for (std::size_t index = 0; index < count; ++index) {
            T const value = *radix_view.get(index).expect("a test reads an element at or past the count of its View");
            CRUCIBLE_TEST_ASSERT(kTest, word_of_element(value)
                                            == word_of_element(*merged_view.get(index).expect(
                                                "a test reads an element at or past the count of its View")));
            if (index > 0)
                CRUCIBLE_TEST_ASSERT(kTest,
                                     !by_order(value, *radix_view.get(index - 1).expect(
                                                          "a test reads an element at or past the count of its View")));
            digest = fold_output(digest, word_of_element(value));
        }
    }
    return digest;
}

void test_radix_sort_agrees_with_the_comparator_form() {
    ::crucible::test::PhiloxStream stream{0x50470005u};
    std::uint64_t digest = kFnvOffset;
    digest = fold_output(digest, check_radix_against_merge<std::uint8_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::int8_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<char>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::uint16_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::int16_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::uint32_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::int32_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::uint64_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<std::int64_t>(stream));
    digest = fold_output(digest, check_radix_against_merge<SignedTag>(stream));
    digest = fold_output(digest, check_radix_against_merge<ByteTag>(stream));
    digest = fold_output(digest, check_radix_against_merge<float>(stream));
    digest = fold_output(digest, check_radix_against_merge<double>(stream));
    output_digest(kTest, ::fixy::TextView{"radix sort of each key type"}, OutputDigest{digest});
}

// A less function of random answers is not a strict weak order, so it breaks
// the precondition of sort_stably.  The two ends of a merge then take a
// different count of the elements of one half, and sort_stably gives
// SortError::order_not_strict.  ASan ends the test on a read or a write
// outside the run and its scratch.  The seed of each count is fixed.
void test_sort_stably_refuses_a_random_order(::fixy::TestRunnerCtx const& test) {
    ::fixy::FixedArray<std::size_t, 3> const counts{40, 1000, 65536};
    std::uint32_t seed = 0x50470010u;
    for (std::size_t const count : counts) {
        ::crucible::test::PhiloxStream stream{seed};
        std::uint32_t next = 0;
        HeapArray<std::uint32_t> values = ::foundation::core::mint_heap_array_with<std::uint32_t>(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint32_t>::expect_fits(count, "the count of the test fits a layout"),
            [&next](std::size_t) noexcept {
                std::uint32_t const value = next;
                ++next;
                return value;
            });
        HeapArray<std::uint32_t> scratch = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint32_t>::expect_fits(count, "the count of the test fits a layout"),
            std::uint32_t{0});
        auto const coin = [&stream](std::uint32_t const& /*left*/, std::uint32_t const& /*right*/) noexcept {
            return stream.below(2) == 0;
        };
        ::foundation::core::SortError error = ::foundation::core::SortError::length_mismatch;
        values = ::foundation::core::with_mut(std::move(values), [&](auto elements) noexcept {
            scratch = ::foundation::core::with_mut(std::move(scratch), [&](auto room) noexcept {
                error = ::foundation::core::sort_stably(std::move(elements), std::move(room), coin)
                            .err()
                            .value_or(::foundation::core::SortError::length_mismatch);
            });
        });
        CRUCIBLE_TEST_ASSERT(test, error == ::foundation::core::SortError::order_not_strict);
        ++seed;
    }
}

// A record of a float key, a short key and its position, for the orders by
// key.  The member spare holds the two bytes between the short key and the
// position, so the record has no padding byte.
struct KeyedRecord {
    float key = 0.0f;
    std::int16_t short_key = 0;
    std::uint16_t spare = 0;
    std::uint32_t position = 0;
};

[[nodiscard]] bool has_same_records(View<KeyedRecord const> left, View<KeyedRecord const> right) noexcept {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        KeyedRecord const one = *left.get(index).expect("a test reads an element at or past the count of its View");
        KeyedRecord const other = *right.get(index).expect("a test reads an element at or past the count of its View");
        if (bits_of(one.key) != bits_of(other.key) || one.short_key != other.short_key
            || one.position != other.position) {
            return false;
        }
    }
    return true;
}

// sort_stably by an order by key gives the records of the comparator form of
// the same order.  The result is the digest of the records in the order by
// key: the bits of the float key, the short key and the position of each.
template <class Order, class Comparator>
[[nodiscard]] std::uint64_t check_order_by_key(HeapArray<KeyedRecord> const& input, Order order,
                                               Comparator comparator) noexcept {
    View<KeyedRecord const> const source{input.view()};
    HeapArray<KeyedRecord> by_key = ::foundation::core::mint_heap_array_copy<KeyedRecord>(test_alloc(), source);
    HeapArray<KeyedRecord> by_comparator = ::foundation::core::mint_heap_array_copy<KeyedRecord>(test_alloc(), source);
    HeapArray<KeyedRecord> scratch = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<KeyedRecord>::expect_fits(input.size(), "the count of the test fits a layout"),
        KeyedRecord{});
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(by_key, scratch, order));
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(by_comparator, scratch, comparator));
    CRUCIBLE_TEST_ASSERT(
        kTest, has_same_records(View<KeyedRecord const>{by_key.view()}, View<KeyedRecord const>{by_comparator.view()}));
    std::uint64_t digest = kFnvOffset;
    for (KeyedRecord const& record : View<KeyedRecord const>{by_key.view()}) {
        digest = fold_output(digest, (std::uint64_t{bits_of(record.key)} << 32) | record.position);
        digest = fold_output(digest, std::uint64_t{::fixy::bit_cast<std::uint16_t>(record.short_key)});
    }
    return digest;
}

// order_by_key and order_by_key_descending give the records of the comparator
// form of the same order, below and above stable_sort_radix_count: a float
// key of a data member with each class of float and with ties, and a signed
// short key of a function.
void test_order_by_key_agrees_with_the_comparator_form() {
    ::crucible::test::PhiloxStream stream{0x50470007u};
    std::uint64_t digest = kFnvOffset;
    ::fixy::FixedArray<std::size_t, 8> const counts{1, 255, 256, 1000, 4095, 4096, 4097, 65536};
    for (std::size_t const count : counts) {
        std::uint32_t position = 0;
        HeapArray<KeyedRecord> const input = ::foundation::core::mint_heap_array_with<KeyedRecord>(
            test_alloc(),
            ::foundation::core::HeapCount<KeyedRecord>::expect_fits(count, "the count of the test fits a layout"),
            [&stream, &position](std::size_t) noexcept {
                float const key = position % 5 == 0 ? 1.5f : draw_special_float(stream);
                auto const short_key = static_cast<std::int16_t>(static_cast<std::int32_t>(stream.below(600)) - 300);
                KeyedRecord const record{.key = key, .short_key = short_key, .spare = 0, .position = position};
                ++position;
                return record;
            });
        auto const by_short_key = [](KeyedRecord const& record) noexcept { return record.short_key; };
        auto const key_up = [](KeyedRecord const& left, KeyedRecord const& right) noexcept {
            return ::foundation::core::Ascending{}(left.key, right.key);
        };
        auto const key_down = [](KeyedRecord const& left, KeyedRecord const& right) noexcept {
            return ::foundation::core::Ascending{}(right.key, left.key);
        };
        auto const short_key_up = [](KeyedRecord const& left, KeyedRecord const& right) noexcept {
            return left.short_key < right.short_key;
        };
        auto const short_key_down = [](KeyedRecord const& left, KeyedRecord const& right) noexcept {
            return right.short_key < left.short_key;
        };
        namespace core = ::foundation::core;
        digest = fold_output(digest, check_order_by_key(input, core::order_by_key(&KeyedRecord::key), key_up));
        digest =
            fold_output(digest, check_order_by_key(input, core::order_by_key_descending(&KeyedRecord::key), key_down));
        digest = fold_output(digest, check_order_by_key(input, core::order_by_key(by_short_key), short_key_up));
        digest =
            fold_output(digest, check_order_by_key(input, core::order_by_key_descending(by_short_key), short_key_down));
    }
    output_digest(kTest, ::fixy::TextView{"order_by_key of records with float and short keys"}, OutputDigest{digest});
}

// The oracle of the runs of the sort.  Each run of the stable sort and of the
// radix sort is a part of the elements or of the scratch that the caller gave
// (SortRunDoor of foundation/core/Sort.h).  Each buffer of these tests holds
// exactly the count of its sort on the heap, so a run with a wrong count
// reads a redzone of ASan in the default build, and the process ends with no
// pass.  The edge counts are 0, 1, 2, 7, 8, 9, 15, 16 and 17, and each power
// of two from 4 to 4096 with its neighbors.

// The input patterns of the oracle of the runs.
enum class RunPattern : std::uint8_t {
    sorted,
    reversed,
    all_equal,
    two_values,
    random,
};

// The key of the element at position of a run of count elements in pattern.
[[nodiscard]] std::uint32_t pattern_key(RunPattern pattern, std::uint32_t position, std::uint32_t count,
                                        ::crucible::test::PhiloxStream& stream) noexcept {
    switch (pattern) {
        case RunPattern::sorted:
            return position;
        case RunPattern::reversed:
            return count - position;
        case RunPattern::all_equal:
            return 7;
        case RunPattern::two_values:
            return static_cast<std::uint32_t>(stream.below(2));
        case RunPattern::random:
            return stream.next_word();
        default:
            break;
    }
    ::fixy::unreachable();
}

// The float of the element at position: the key as a small integer, and a
// float of each class for the random pattern.
[[nodiscard]] float pattern_float(RunPattern pattern, std::uint32_t position, std::uint32_t count,
                                  ::crucible::test::PhiloxStream& stream) noexcept {
    if (pattern == RunPattern::random) return draw_special_float(stream);
    return static_cast<float>(pattern_key(pattern, position, count, stream));
}

// The total order of IEEE 754 as a less function of the caller, so that the
// stable sort of floats takes the merge tree of StableSort<float>.  It states
// its total order, so a sort of floats takes it.
struct BelowInTotalOrder {
    static constexpr ::foundation::core::total_order_statement states_total_order{};

    [[nodiscard]] bool operator()(float const& left, float const& right) const noexcept {
        return ::foundation::core::encode_total_order_key(left) < ::foundation::core::encode_total_order_key(right);
    }
};

// Each sort entry over count elements of pattern: the stable sort of records
// by key, the radix sort of keys of four bytes against the comparator form,
// and the radix sort of floats against the merge tree of StableSort<float>.
void check_runs_of_pattern(std::size_t count, RunPattern pattern, ::crucible::test::PhiloxStream& stream) noexcept {
    auto const last = static_cast<std::uint32_t>(count);
    HeapArray<Keyed> records = draw_records(
        count, [&](std::uint32_t position) noexcept { return pattern_key(pattern, position, last, stream); });
    CRUCIBLE_TEST_ASSERT(kTest, sorts_stably(records));

    std::uint32_t position = 0;
    HeapArray<std::uint32_t> keys = ::foundation::core::mint_heap_array_with<std::uint32_t>(
        test_alloc(),
        ::foundation::core::HeapCount<std::uint32_t>::expect_fits(count, "the count of the test fits a layout"),
        [&](std::size_t) noexcept {
            std::uint32_t const key = pattern_key(pattern, position, last, stream);
            ++position;
            return key;
        });
    HeapArray<std::uint32_t> keys_by_order =
        ::foundation::core::mint_heap_array_copy<std::uint32_t>(test_alloc(), View<std::uint32_t const>{keys.view()});
    HeapArray<std::uint32_t> key_scratch = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<std::uint32_t>::expect_fits(count, "the count of the test fits a layout"),
        std::uint32_t{0});
    auto const key_order = [](std::uint32_t const& left, std::uint32_t const& right) noexcept { return left < right; };
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(keys, key_scratch));
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(keys_by_order, key_scratch, key_order));
    View<std::uint32_t const> const by_radix{keys.view()};
    View<std::uint32_t const> const by_order{keys_by_order.view()};
    for (std::size_t index = 0; index < count; ++index) {
        std::uint32_t const key =
            *by_radix.get(index).expect("a test reads an element at or past the count of its View");
        CRUCIBLE_TEST_ASSERT(
            kTest, key == *by_order.get(index).expect("a test reads an element at or past the count of its View"));
        if (index > 0)
            CRUCIBLE_TEST_ASSERT(kTest, key >= *by_radix.get(index - 1).expect(
                                            "a test reads an element at or past the count of its View"));
    }

    position = 0;
    HeapArray<float> values = ::foundation::core::mint_heap_array_with<float>(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [&](std::size_t) noexcept {
            float const value = pattern_float(pattern, position, last, stream);
            ++position;
            return value;
        });
    HeapArray<float> values_by_order =
        ::foundation::core::mint_heap_array_copy<float>(test_alloc(), View<float const>{values.view()});
    HeapArray<float> value_scratch = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        0.0f);
    BelowInTotalOrder const total_order{};
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(values, value_scratch));
    CRUCIBLE_TEST_ASSERT(kTest, sort_through_frames(values_by_order, value_scratch, total_order));
    CRUCIBLE_TEST_ASSERT(kTest, same_bits(View<float const>{values.view()}, View<float const>{values_by_order.view()}));
}

inline constexpr ::fixy::FixedArray<RunPattern, 5> kRunPatterns{
    RunPattern::sorted, RunPattern::reversed, RunPattern::all_equal, RunPattern::two_values, RunPattern::random};

void test_sort_runs_stay_inside_their_buffers() {
    ::crucible::test::PhiloxStream stream{0x50470011u};
    auto const check_count = [&stream](std::size_t count) noexcept {
        for (RunPattern const pattern : kRunPatterns) {
            check_runs_of_pattern(count, pattern, stream);
        }
    };
    ::fixy::FixedArray<std::size_t, 9> const edges{0, 1, 2, 7, 8, 9, 15, 16, 17};
    for (std::size_t const count : edges) {
        check_count(count);
    }
    for (std::size_t power = 4; power <= 4096; power *= 2) {
        check_count(power - 1);
        check_count(power);
        check_count(power + 1);
    }
}

// The network of N gives the bits of the naive sort on each pattern.  Its
// elements are on the stack, where ASan puts a redzone after the array.
template <std::size_t N>
void check_network_patterns(::crucible::test::PhiloxStream& stream) noexcept {
    for (RunPattern const pattern : kRunPatterns) {
        auto values = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, N>);
        values.with_mut([&stream, pattern](auto run) noexcept {
            std::uint32_t position = 0;
            for (float& value : run) {
                value = pattern_float(pattern, position, static_cast<std::uint32_t>(N), stream);
                ++position;
            }
        });
        auto expected = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, N>);
        values.with_view([&expected](auto drawn) noexcept {
            expected.with_mut([drawn](auto run) noexcept { ::fixy::copy(std::move(run), drawn); });
        });
        expected.with_mut([](auto run) noexcept { naive_sort(std::move(run)); });
        values.with_mut([](auto out) noexcept { ::foundation::core::sort_by_network(std::move(out)); });
        CRUCIBLE_TEST_ASSERT(kTest, have_same_bits(values, expected));
    }
}

void test_network_runs_stay_inside_their_buffers() {
    ::crucible::test::PhiloxStream stream{0x50470012u};
    check_network_patterns<2>(stream);
    check_network_patterns<7>(stream);
    check_network_patterns<8>(stream);
    check_network_patterns<9>(stream);
    check_network_patterns<15>(stream);
    check_network_patterns<16>(stream);
    check_network_patterns<17>(stream);
    check_network_patterns<31>(stream);
    check_network_patterns<32>(stream);
    check_network_patterns<33>(stream);
    check_network_patterns<63>(stream);
    check_network_patterns<64>(stream);
    check_network_patterns<65>(stream);
    check_network_patterns<127>(stream);
    check_network_patterns<128>(stream);
    check_network_patterns<129>(stream);
    check_network_patterns<255>(stream);
    check_network_patterns<256>(stream);
}

// find_lower_bound and find_equivalent give the first position that a scan finds.
void test_searches_agree_with_a_scan() {
    ::crucible::test::PhiloxStream stream{0x50470004u};
    for (int trial = 0; trial < 400; ++trial) {
        std::size_t const count = stream.below(80);
        std::int32_t next = -20;
        HeapArray<std::int32_t> const values = ::foundation::core::mint_heap_array_with<std::int32_t>(
            test_alloc(),
            ::foundation::core::HeapCount<std::int32_t>::expect_fits(count, "the count of the test fits a layout"),
            [&stream, &next](std::size_t) noexcept {
                next += static_cast<std::int32_t>(stream.below(3));
                return next;
            });
        View<std::int32_t const> const sorted{values.view()};
        for (std::int32_t probe = -22; probe <= next + 2; ++probe) {
            std::size_t first_not_below = count;
            for (std::size_t index = 0; index < count; ++index) {
                if (*sorted.get(index).expect("a test reads an element at or past the count of its View") >= probe) {
                    first_not_below = index;
                    break;
                }
            }
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find_lower_bound(sorted, probe) == first_not_below);
            bool const is_present =
                first_not_below < count
                && *sorted.get(first_not_below).expect("a test reads an element at or past the count of its View")
                       == probe;
            auto const found = ::foundation::core::find_equivalent(sorted, probe);
            CRUCIBLE_TEST_ASSERT(kTest, found.is_some() == is_present);
            for (std::size_t const position : found) {
                CRUCIBLE_TEST_ASSERT(kTest, position == first_not_below);
            }
        }
    }
}

}  // namespace

int main() {
    test_networks_sort_each_binary_input();
    test_networks_agree_with_the_naive_sort();
    test_sort_stably_is_stable();
    test_sort_stably_agrees_with_the_naive_sort();
    test_sort_stably_of_ordered_runs();
    test_sort_stably_of_few_keys();
    test_sort_stably_of_input_runs();
    test_sort_stably_bounds_the_adversary();
    test_radix_sort_agrees_with_the_comparator_form();
    test_order_by_key_agrees_with_the_comparator_form();
    test_sort_runs_stay_inside_their_buffers();
    test_network_runs_stay_inside_their_buffers();
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_sort_stably_refuses_a_random_order(test);
    test_searches_agree_with_a_scan();
    ::fixy::check::pass(kTest, "test_core_sort: all tests passed\n");
    return 0;
}
