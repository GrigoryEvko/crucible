// Tests of foundation/core/Algorithms.h: equal, find, the scans with a
// predicate, the lower bound of a key and the bytes of an object, over the
// View of a FixedArray, and the text forms over a TextView, with the query of
// a window of a text.  The properties against the std forms run on
// fixy/check/Property.h, which shrinks a failure to a small input.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedArray;
using ::foundation::core::TextView;

struct Record {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

enum class Shade : std::uint8_t {
    dark,
    light,
    bright
};

void test_equal_of_views() {
    FixedArray<std::uint32_t, 5> const first{1, 2, 3, 4, 5};
    FixedArray<std::uint32_t, 5> const second{1, 2, 3, 4, 5};
    FixedArray<std::uint32_t, 5> const third{1, 2, 3, 4, 6};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal(first.view(), second.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::foundation::core::equal(first.view(), third.view()));
    CRUCIBLE_TEST_ASSERT(
        kTest, !::foundation::core::equal(first.view(), first.view().window(0, 4).expect("four elements fit")));
    FixedArray<Shade, 3> const shades{Shade::dark, Shade::bright, Shade::light};
    FixedArray<Shade, 3> const same_shades{Shade::dark, Shade::bright, Shade::light};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal(shades.view(), same_shades.view()));
}

// Two classes of one layout.  The own == of the first reads each byte, so equal
// compares a run of it with one compare of bytes.  The own == of the second
// reads one of its two members, so equal calls it for each element.
struct ReadsEachByte {
    std::uint32_t key = 0;
    std::uint32_t note = 0;
    bool operator==(ReadsEachByte const&) const noexcept = default;
};
struct ReadsItsKey {
    std::uint32_t key = 0;
    std::uint32_t note = 0;
    bool operator==(ReadsItsKey const& other) const noexcept { return key == other.key; }
};
static_assert(::foundation::core::CompareElement<ReadsEachByte>);
static_assert(!::foundation::core::CompareElement<ReadsItsKey>);

// Two runs that differ only in the note of the last element.
template <class Element>
[[nodiscard]] bool agrees_with_another_note() noexcept {
    FixedArray<Element, 3> const first{Element{1, 2}, Element{3, 4}, Element{5, 6}};
    FixedArray<Element, 3> const second{Element{1, 2}, Element{3, 4}, Element{5, 7}};
    return ::foundation::core::equal(first.view(), second.view());
}

void test_equal_follows_the_element() {
    CRUCIBLE_TEST_ASSERT(kTest, !agrees_with_another_note<ReadsEachByte>());
    CRUCIBLE_TEST_ASSERT(kTest, agrees_with_another_note<ReadsItsKey>());
}

void test_find_and_scans() {
    FixedArray<int, 6> const numbers{4, 8, 15, 16, 23, 42};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(numbers.view(), 16).expect("16 is in the run") == 3);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(numbers.view(), 5).is_none());
    auto const is_even = [](int value) noexcept { return value % 2 == 0; };
    auto const is_odd = [](int value) noexcept { return value % 2 != 0; };
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find_if(numbers.view(), is_odd).expect("15 is odd") == 2);
    CRUCIBLE_TEST_ASSERT(kTest, numbers.view().walk().filter(is_even).count() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, numbers.view().walk().any_of(is_odd));
    CRUCIBLE_TEST_ASSERT(kTest, !numbers.view().walk().all_of(is_even));
    auto const below_fifty = [](int value) noexcept { return value < 50; };
    CRUCIBLE_TEST_ASSERT(kTest, numbers.view().walk().all_of(below_fifty));
}

void test_find_lower_bound_by_key() {
    FixedArray<Record, 5> const records{Record{2, 0, 0}, Record{4, 0, 0}, Record{4, 1, 0}, Record{9, 0, 0},
                                        Record{12, 0, 0}};
    auto const key_of = [](Record const& record) noexcept { return record.key; };
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::find_lower_bound_by_key(records.view(), key_of, std::uint64_t{4}) == 1);
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::find_lower_bound_by_key(records.view(), key_of, std::uint64_t{5}) == 3);
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::find_lower_bound_by_key(records.view(), key_of, std::uint64_t{1}) == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::find_lower_bound_by_key(records.view(), key_of, std::uint64_t{13}) == 5);
}

// The bytes of a plain record are its bytes in memory, in order.
void test_bytes_of_a_record() {
    Record const record{0x0102030405060708u, 0x0A0B0C0Du, 0x11121314u};
    auto const image = ::foundation::core::bytes(record);
    static_assert(decltype(image)::extent == sizeof(Record));
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[memcpy-model-bytes]: memcpy is the model of the bytes of an object")
    unsigned char copied[sizeof(Record)]{};
    std::memcpy(copied, &record, sizeof(Record));
    std::size_t position = 0;
    for (std::byte const byte : image) {
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<unsigned char>(byte) == copied[position]);
        ++position;
    }
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_TEST_ASSERT(kTest, position == sizeof(Record));
}

void test_text_search() {
    TextView const path{"/sys/devices/system/node/node3/cpulist"};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(path, '/').expect("the path holds a slash") == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::find(path, TextView{"node3"}).expect("the path names the node") == 25);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(path, TextView{"node9"}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::starts_with(path, TextView{"/sys/"}));
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::ends_with(path, TextView{"cpulist"}));
    CRUCIBLE_TEST_ASSERT(kTest, !::foundation::core::ends_with(path, TextView{"cpumap"}));
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::core::equal(path.window(1, 3).expect("the window fits"), TextView{"sys"}));
}

// A text begins with its first characters and ends with its last ones, for
// each count.  A prefix or a suffix with one other character gives false for
// each place of that character, and so does a text that is shorter than its
// prefix or its suffix.
void test_prefix_and_suffix_of_each_count() {
    using ::foundation::core::ends_with;
    using ::foundation::core::FixedText;
    using ::foundation::core::starts_with;
    TextView const path{"/sys/devices/system/node/node3/cpu17/topology/thread_siblings_list"};
    for (std::size_t count = 0; count <= path.size(); ++count) {
        TextView const prefix = path.prefix_up_to(count);
        TextView const suffix = path.suffix_after(path.size() - count);
        CRUCIBLE_TEST_ASSERT(kTest, starts_with(path, prefix) && ends_with(path, suffix));
        bool const is_whole = count == path.size();
        CRUCIBLE_TEST_ASSERT(kTest, starts_with(prefix, path) == is_whole && ends_with(suffix, path) == is_whole);
        for (std::size_t position = 0; position < count; ++position) {
            FixedText<80> other_prefix;
            CRUCIBLE_TEST_ASSERT(kTest, other_prefix.append(prefix.prefix_up_to(position)).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, other_prefix.append('#').is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, other_prefix.append(prefix.suffix_after(position + 1)).is_ok());
            FixedText<80> other_suffix;
            CRUCIBLE_TEST_ASSERT(kTest, other_suffix.append(suffix.prefix_up_to(position)).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, other_suffix.append('#').is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, other_suffix.append(suffix.suffix_after(position + 1)).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, !starts_with(path, other_prefix.view()));
            CRUCIBLE_TEST_ASSERT(kTest, !ends_with(path, other_suffix.view()));
        }
    }
}

// is_window_of reads the addresses of two texts: a part lies inside a whole
// when it starts at or after the whole and ends at or before its end.
void test_is_window_of() {
    using ::foundation::core::FixedText;
    using ::foundation::core::is_window_of;
    using ::foundation::core::WindowPartText;
    using ::foundation::core::WindowWholeText;
    FixedText<8> const letters{"abcdefgh"};
    FixedText<8> const same_letters{"abcdefgh"};
    TextView const text = letters.view();
    auto const window_at = [text](std::size_t offset, std::size_t count) noexcept {
        return text.window(offset, count).expect("the window fits the letters");
    };
    TextView const whole = window_at(2, 4);
    auto const is_inside = [whole](TextView part) noexcept {
        return is_window_of(WindowPartText{part}, WindowWholeText{whole});
    };

    // A part inside, a part equal to the whole, and a part at each edge.
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(3, 2)));
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(whole));
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(2, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(5, 1)));

    // A part that starts one character before the whole, a part that ends one
    // character after it, the larger text, and a part of a second buffer with
    // the same characters.
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(window_at(1, 3)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(window_at(3, 4)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(text));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(same_letters.view().window(2, 4).expect("the part fits the letters")));

    // An empty part at the start of the whole, inside it and at its end is a
    // window.  An empty part outside the whole, of the second buffer, or with
    // no address is no window.
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(2, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(4, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, is_inside(window_at(6, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(window_at(1, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(window_at(7, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(same_letters.view().window(4, 0).expect("the part fits the letters")));
    CRUCIBLE_TEST_ASSERT(kTest, !is_inside(TextView{}));
    CRUCIBLE_TEST_ASSERT(kTest, is_window_of(WindowPartText{TextView{}}, WindowWholeText{TextView{}}));
}

// The search of a needle and of a character at each place of each text of at most 100
// characters.  A text of more than 32 characters takes other steps from x86-64-v3 on.  Each
// place before the match holds the two ends of the needle with a wrong character between
// them, and the characters behind the text go on with the needle.  So a search that stops
// early or that reads too far gives a wrong place.
void test_find_at_each_place() {
    constexpr std::size_t most = 100;
    constexpr TextView needles{"#=abcdefghijklmnopqrstuvwxyz"};
    for (std::size_t const needle_size : FixedArray<std::size_t, 10>{1, 2, 3, 4, 7, 8, 12, 16, 17, 28}) {
        TextView const needle = needles.prefix_up_to(needle_size);
        for (std::size_t size = needle_size; size <= most; ++size) {
            // The place past the last one is a text with no needle.
            for (std::size_t place = 0; place <= size - needle_size + 1; ++place) {
                bool const has_needle = place <= size - needle_size;
                ::foundation::core::FixedText<2 * most> held;
                while (needle_size > 2 && held.size() + needle_size <= place) {
                    // The wrong character moves through the inner characters of the needle.
                    std::size_t const wrong = 1 + (place + held.size()) % (needle_size - 2);
                    static_cast<void>(held.append(needle.prefix_up_to(wrong)));
                    static_cast<void>(held.append('.'));
                    static_cast<void>(held.append(needle.suffix_after(wrong + 1)));
                }
                while (held.size() < place || held.size() < size)
                    static_cast<void>(held.size() == place && has_needle ? held.append(needle) : held.append('.'));
                static_cast<void>(held.append(needle));
                TextView const text = held.view().prefix_up_to(size);
                auto const found = ::foundation::core::find(text, needle);
                CRUCIBLE_TEST_ASSERT(kTest, found.is_some() == has_needle);
                for (std::size_t const position : found)
                    CRUCIBLE_TEST_ASSERT(kTest, position == place);
                if (needle_size != 1) continue;
                CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(text, '#') == found);
            }
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(needles, TextView{}).expect("at the start") == 0);
        }
    }
}

// The letters of the property.  The ORACLE region holds the same text as a
// std::string_view.
constexpr TextView letters{"abcabbacbbcabacccababcbbaacbcabcbacabbbcaacbabcabbcaaabcbcbacbbacaabccbabacbcaabbcab"
                           "cabacbbbacaccbabcabcbaabcbcacbbaacbcbacabcaabbcbacbacbcabcaabcbcabbcaacbabcbacbaacb"};
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[std-string-view]: std::string_view is the model of the text operations")
constexpr std::string_view model_letters =
    "abcabbacbbcabacccababcbbaacbcabcbacabbbcaacbabcabbcaaabcbcbacbbacaabccbabacbcaabbcab"
    "cabacbbbacaccbabcabcbaabcbcacbbaacbcbacabcaabbcbacbacbcabcaabcbcabbcaacbabcbacbaacb";
constexpr std::size_t model_size = model_letters.size();
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The property: find, starts_with, ends_with and equal of random windows of
// the letters give the answers of std::string_view.
void test_text_operations_agree_with_std(PropertyPlan const& plan) {
    CRUCIBLE_TEST_ASSERT(kTest, letters.size() == model_size);
    property(kTest, plan, "the text operations agree with std::string_view", RunCount{4096}, [](Draw& draw) noexcept {
        std::size_t const offset = draw.integer<std::size_t>(0, letters.size());
        std::size_t const size = draw.integer<std::size_t>(0, letters.size() - offset);
        std::size_t const needle_offset = draw.integer<std::size_t>(0, letters.size() - 5);
        std::size_t const needle_size = draw.integer<std::size_t>(0, 4);
        TextView const text = letters.window(offset, size).expect("the window fits the letters");
        TextView const needle = letters.window(needle_offset, needle_size).expect("the needle fits the letters");
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[text-operations-agree-std]: std::string_view is the model of the text operations")
        std::string_view const model = model_letters.substr(offset, size);
        std::string_view const needle_model = model_letters.substr(needle_offset, needle_size);
        std::size_t const model_char = model.find('b');
        std::size_t const model_text = model.find(needle_model);
        bool const model_starts = model.starts_with(needle_model);
        bool const model_ends = model.ends_with(needle_model);
        bool const model_equal = model == needle_model;
        bool const is_model_char_found = model_char != std::string_view::npos;
        bool const is_model_text_found = model_text != std::string_view::npos;
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        auto const found_char = ::foundation::core::find(text, 'b');
        bool is_agreed = found_char.is_some() == is_model_char_found;
        for (std::size_t const position : found_char) {
            is_agreed = is_agreed && position == model_char;
        }
        auto const found_text = ::foundation::core::find(text, needle);
        is_agreed = is_agreed && found_text.is_some() == is_model_text_found;
        for (std::size_t const position : found_text) {
            is_agreed = is_agreed && position == model_text;
        }
        return is_agreed && ::foundation::core::starts_with(text, needle) == model_starts
            && ::foundation::core::ends_with(text, needle) == model_ends
            && ::foundation::core::equal(text, needle) == model_equal;
    });
}

// The property: is_window_of of two random windows of the letters agrees
// with the compare of their offsets and their ends.
void test_is_window_of_agrees_with_offsets(PropertyPlan const& plan) {
    property(kTest, plan, "is_window_of agrees with the offsets", RunCount{4096}, [](Draw& draw) noexcept {
        std::size_t const part_offset = draw.integer<std::size_t>(0, letters.size());
        std::size_t const part_size = draw.integer<std::size_t>(0, letters.size() - part_offset);
        std::size_t const whole_offset = draw.integer<std::size_t>(0, letters.size());
        std::size_t const whole_size = draw.integer<std::size_t>(0, letters.size() - whole_offset);
        TextView const part = letters.window(part_offset, part_size).expect("the part fits the letters");
        TextView const whole = letters.window(whole_offset, whole_size).expect("the whole fits the letters");
        bool const is_inside = part_offset >= whole_offset && part_offset + part_size <= whole_offset + whole_size;
        return ::foundation::core::is_window_of(::foundation::core::WindowPartText{part},
                                                ::foundation::core::WindowWholeText{whole})
            == is_inside;
    });
}

// The property: find, find_if and count_if of random runs of integers give
// the answers of the std algorithms.  A run draws its values first, so a
// failure shrinks to a short window of small values.
void test_view_scans_agree_with_std(PropertyPlan const& plan) {
    property(kTest, plan, "the scans of a View agree with the std algorithms", RunCount{2048}, [](Draw& draw) noexcept {
        FixedArray<std::uint32_t, 64> values{};
        for (auto const position : values.indices()) {
            std::uint32_t const value = draw.integer<std::uint32_t>(0, 7);
            values.set(position, value);
        }
        std::size_t const size = draw.integer<std::size_t>(0, 64);
        auto const run =
            ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint32_t, 64>, values);
        auto const is_small = [](std::uint32_t value) noexcept { return value < 2; };
        // The read door of the run lends the elements to the check of a run.
        return run.with_view([&is_small, size](auto elements) noexcept {
            auto const window = ::foundation::core::View<std::uint32_t const>{elements}.window(0, size).expect(
                "the size is at most 64");
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[std-algorithms-model]: the std algorithms are the model of the scans")
            std::uint32_t model[64]{};
            std::size_t position = 0;
            for (std::uint32_t const value : elements) {
                model[position] = value;
                ++position;
            }
            std::uint32_t const* const model_first = model;
            std::uint32_t const* const model_end = model_first + size;
            std::uint32_t const* const model_three = std::find(model_first, model_end, 3u);
            std::uint32_t const* const model_small = std::find_if(model_first, model_end, is_small);
            auto const model_count = static_cast<std::size_t>(std::count_if(model_first, model_end, is_small));
            bool const is_three_found = model_three != model_end;
            bool const is_small_found = model_small != model_end;
            auto const three_position = static_cast<std::size_t>(model_three - model_first);
            auto const small_position = static_cast<std::size_t>(model_small - model_first);
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            auto const found_three = ::foundation::core::find(window, 3u);
            bool is_agreed = found_three.is_some() == is_three_found;
            for (std::size_t const found : found_three) {
                is_agreed = is_agreed && found == three_position;
            }
            auto const found_small = ::foundation::core::find_if(window, is_small);
            is_agreed = is_agreed && found_small.is_some() == is_small_found;
            for (std::size_t const found : found_small) {
                is_agreed = is_agreed && found == small_position;
            }
            return is_agreed && window.walk().filter(is_small).count() == model_count
                && window.walk().any_of(is_small) == is_small_found;
        });
    });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_equal_of_views();
    test_equal_follows_the_element();
    test_find_and_scans();
    test_find_lower_bound_by_key();
    test_bytes_of_a_record();
    test_text_search();
    test_find_at_each_place();
    test_prefix_and_suffix_of_each_count();
    test_is_window_of();
    test_text_operations_agree_with_std(plan);
    test_is_window_of_agrees_with_offsets(plan);
    test_view_scans_agree_with_std(plan);
    ::fixy::check::pass(kTest, "test_core_algorithms: all tests passed\n");
    return 0;
}
