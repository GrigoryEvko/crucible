// The history and the window table of the detector give the links, the
// fingerprints and the compares that the keys of the held ops state, across
// trims, evictions and rebuilds.
//
// The oracle holds the letter of each op.  A window of K letters is one number,
// so the oracle knows the newest window of each number with no hash.

#include <crucible/IterationHistory.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::IterationHistory;
using crucible::IterationWindowSlot;
using crucible::IterationWindowTable;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

constexpr uint64_t K = IterationHistory::K;
constexpr uint64_t kMostOps = IterationHistory::MAX_OPS;

// The letters 0 to 15, so a window is a number of 20 bits.
constexpr uint64_t kLetterBits = 4;
constexpr size_t kWindows = size_t{1} << (kLetterBits * K);
constexpr size_t kLetters = size_t{1} << 20;

uint64_t next_random(uint64_t& state) { return ::foundation::reflect::fmix64(state += 0x9E3779B97F4A7C15ULL); }

uint64_t key_of(uint64_t letter) { return ::foundation::reflect::fmix64(letter + 1); }

template <class T>
T read(::fixy::HeapArray<T> const& array, uint64_t position) {
    return *array.get(position).expect("the test reads inside its arrays");
}

// The arrays of the oracle.  They have a million entries each, and most searches use some thousand of them.  So the
// searches of a test take turns with one oracle, and each search clears the entries that it used.
struct Oracle {
    ::fixy::HeapArray<uint8_t> letters =
        ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<uint8_t>::constant<kLetters>(), uint8_t{0});
    // The start plus one of the newest window of each number, and the held windows
    // of it.
    ::fixy::HeapArray<uint64_t> newest =
        ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<uint64_t>::constant<kWindows>(), uint64_t{0});
    ::fixy::HeapArray<uint32_t> held =
        ::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<uint32_t>::constant<kWindows>(), uint32_t{0});
};

// A history and its table with the steps of the search of the detector, beside
// the oracle.
class Search {
public:
    explicit Search(Oracle& oracle) : letters_{oracle.letters}, newest_{oracle.newest}, held_{oracle.held} {}
    Search(Search const&) = delete("one search at a time uses the oracle");
    Search& operator=(Search const&) = delete("one search at a time uses the oracle");
    ~Search() {
        for (uint64_t start = 0; start + K <= pos_; ++start) {
            const uint64_t window = window_of(start);
            newest_.set(window, 0);
            held_.set(window, 0);
        }
    }

    // Gives the next op to both, and compares the link of the window that it ends.
    void add(uint64_t letter) {
        if (pos_ + 1 - held_from() > kMostOps) forget_before(pos_ + 2 - kMostOps);
        CRUCIBLE_TEST_ASSERT(kTest, history_.try_append(kAlloc, key_of(letter)).is_ok());
        letters_.set(pos_, ::fixy::narrow<uint8_t>(letter).expect("a letter is below 16"));
        ++pos_;
        if (pos_ - base_ >= K) link(pos_ - K);
    }

    // Drops the search before new_base from both.
    void forget_before(uint64_t new_base) {
        for (uint64_t start = base_; start < new_base; ++start) {
            if (start + K > pos_) continue;
            table_.remove_newest(history_, base_, start);
            const uint64_t window = window_of(start);
            held_.set(window, read(held_, window) - 1);
            if (read(held_, window) == 0) --distinct_;
        }
        base_ = new_base;
        history_.drop_before(held_from());
        CRUCIBLE_TEST_ASSERT(kTest, table_.used() == distinct_);
    }

    // Builds the table again, as the detector does after a period broke, and compares
    // the link of each held window.  A later add compares the slots that the rebuild
    // left.
    void rebuild() {
        CRUCIBLE_TEST_ASSERT(kTest, table_.try_rebuild(kAlloc, history_, base_, pos_).is_ok());
        for (uint64_t start = base_; start + K <= pos_; ++start)
            newest_.set(window_of(start), 0);
        for (uint64_t start = base_; start + K <= pos_; ++start) {
            const uint64_t window = window_of(start);
            CRUCIBLE_TEST_ASSERT(kTest, history_.earlier_link(start) == read(newest_, window)
                                            && "a rebuild links each window to its newest earlier copy");
            newest_.set(window, start + 1);
        }
        CRUCIBLE_TEST_ASSERT(kTest, table_.used() == distinct_);
        // The buckets have room for a new fingerprint of each held op.
        CRUCIBLE_TEST_ASSERT(kTest, table_.bucket_count() == ((pos_ - base_) * 8 + 3 * 1024 - 1) / (3 * 1024));
    }

    // Empties the table and frees its buckets.  The next step is a rebuild.
    void clear_table() {
        table_.clear();
        CRUCIBLE_TEST_ASSERT(kTest, table_.used() == 0 && table_.bucket_count() == 0);
    }

    // Compares the reads of the history with the letters for two runs of held ops.
    void expect_reads(uint64_t left, uint64_t right, uint64_t length) const {
        bool is_equal = true;
        uint64_t left_sum = 0;
        uint64_t left_poly = 0;
        for (uint64_t offset = 0; offset < length; ++offset) {
            const uint64_t key = key_of(read(letters_, left + offset));
            is_equal = is_equal && read(letters_, left + offset) == read(letters_, right + offset);
            left_sum += ::foundation::reflect::fmix64(key ^ IterationHistory::SUM_SALT);
            left_poly = left_poly * IterationHistory::POLY_BASE + key;
        }
        CRUCIBLE_TEST_ASSERT(kTest, history_.windows_equal(left, right, length) == is_equal);
        CRUCIBLE_TEST_ASSERT(kTest, history_.window_sum(left, left + length) == left_sum);
        CRUCIBLE_TEST_ASSERT(kTest, history_.fingerprint_of(left, length) == left_poly);
        if (length == K) CRUCIBLE_TEST_ASSERT(kTest, history_.window_fingerprint(left) == left_poly);
        if (right == left + length) CRUCIBLE_TEST_ASSERT(kTest, history_.is_square(right + length, length) == is_equal);
    }

    [[nodiscard]] uint64_t base() const { return base_; }
    [[nodiscard]] uint64_t pos() const { return pos_; }
    [[nodiscard]] uint64_t buckets() const { return table_.bucket_count(); }
    [[nodiscard]] uint64_t chunks() const { return history_.chunk_count(); }

private:
    [[nodiscard]] uint64_t held_from() const { return base_ == 0 ? 0 : base_ - 1; }

    [[nodiscard]] uint64_t window_of(uint64_t start) const {
        uint64_t window = 0;
        for (uint64_t offset = 0; offset < K; ++offset)
            window = (window << kLetterBits) | read(letters_, start + offset);
        return window;
    }

    // The newest earlier window with the same letters is the link, unless it left
    // the history.  A link makes at most one bucket.
    void link(uint64_t start) {
        const uint64_t window = window_of(start);
        const uint64_t newest = read(newest_, window);
        const uint64_t expected = newest > base_ ? newest : 0;
        const uint64_t buckets_before = table_.bucket_count();
        const uint64_t given =
            table_.try_exchange(kAlloc, history_, base_, start).expect("the host has memory for the table");
        CRUCIBLE_TEST_ASSERT(kTest, given == expected && table_.bucket_count() <= buckets_before + 1);
        history_.set_earlier_link(start, given);
        CRUCIBLE_TEST_ASSERT(kTest, history_.earlier_link(start) == expected);
        newest_.set(window, start + 1);
        held_.set(window, read(held_, window) + 1);
        if (read(held_, window) == 1) ++distinct_;
        CRUCIBLE_TEST_ASSERT(kTest, table_.used() == distinct_);
    }

    IterationHistory history_{};
    IterationWindowTable table_{};
    ::fixy::HeapArray<uint8_t>& letters_;
    ::fixy::HeapArray<uint64_t>& newest_;
    ::fixy::HeapArray<uint32_t>& held_;
    uint64_t distinct_ = 0;
    uint64_t base_ = 0;
    uint64_t pos_ = 0;
};

void test_links_across_the_eviction(Oracle& oracle) {
    // Random letters fill the history.  Then each op evicts one, and the held ops
    // start inside a chunk, so they lie in one chunk more than the count needs.
    Search search{oracle};
    uint64_t state = 1;
    uint64_t most_chunks = 0;
    for (uint64_t n = 0; n < kMostOps + 60000; ++n) {
        search.add(next_random(state) % 16);
        most_chunks = ::fixy::max(most_chunks, search.chunks());
    }
    CRUCIBLE_TEST_ASSERT(kTest, search.pos() - search.base() == kMostOps - 1);
    CRUCIBLE_TEST_ASSERT(kTest, most_chunks == kMostOps / 1024 + 1);
    CRUCIBLE_TEST_ASSERT(kTest, search.buckets() > 1000);
}

void test_links_across_trims_and_rebuilds(Oracle& oracle) {
    for (uint64_t letters = 2; letters <= 16; letters += 7) {
        Search search{oracle};
        uint64_t state = letters;
        for (uint32_t round = 0; round < 60; ++round) {
            const uint64_t ops = next_random(state) % 3000;
            for (uint64_t n = 0; n < ops; ++n)
                search.add(next_random(state) % letters);
            const uint64_t held = search.pos() - search.base();
            if (held < 2 * K) continue;
            for (uint32_t pair = 0; pair < 8; ++pair) {
                const uint64_t length = pair < 4 ? K : 1 + next_random(state) % (held / 2);
                const uint64_t left = search.base() + next_random(state) % (held - 2 * length + 1);
                search.expect_reads(left, left + length, length);
                search.expect_reads(left, left, length);
            }
            if (next_random(state) % 3 == 0) {
                if (next_random(state) % 2 == 0) search.clear_table();
                search.rebuild();
            }
            if (next_random(state) % 2 == 0) search.forget_before(search.base() + next_random(state) % (held + 1));
            if (next_random(state) % 9 == 0) search.forget_before(search.pos());
        }
    }
}

// A stream repeats a body, and then other ops come.  So the rebuild meets copies of a
// window one body apart, nearer copies inside the body, copies over the edge of two
// bodies, and windows that only the ops behind the last body hold.
void test_links_after_a_period_breaks(Oracle& oracle) {
    for (uint64_t seed = 1; seed <= 400; ++seed) {
        uint64_t state = seed;
        const uint64_t length = 5 + next_random(state) % 200;
        const uint64_t letters = 2 + next_random(state) % 15;
        ::fixy::HeapArray<uint8_t> body = ::fixy::mint_heap_array_with<uint8_t>(
            kAlloc, ::fixy::HeapCount<uint8_t>::constant<205>(), [&state, letters](size_t) noexcept {
                return ::fixy::narrow<uint8_t>(next_random(state) % letters).expect("a letter is below 16");
            });
        Search search{oracle};
        for (uint32_t part = 0; part < 3; ++part) {
            for (uint64_t n = next_random(state) % 40; n > 0; --n)
                search.add(next_random(state) % 16);
            const uint64_t ops = length * (2 + next_random(state) % 3) + next_random(state) % length;
            for (uint64_t n = 0; n < ops; ++n)
                search.add(read(body, n % length));
            if (part == 1) search.forget_before(search.base() + next_random(state) % (2 * length));
            for (uint64_t n = next_random(state) % (2 * length); n > 0; --n)
                search.add(next_random(state) % 16);
            search.clear_table();
            search.rebuild();
        }
    }
}

// A rebuild of each small count of windows, across the edges of its groups.
void test_a_rebuild_of_each_small_history(Oracle& oracle) {
    Search search{oracle};
    for (uint64_t ops = 0; ops <= 140; ++ops) {
        search.rebuild();
        search.add(ops % 7);
    }
}

void test_a_long_square_with_one_different_key(Oracle& oracle) {
    // Two copies of 2,500 letters, and one letter that differs or none.
    constexpr uint64_t kLength = 2500;
    for (const uint64_t different : ::fixy::FixedArray<uint64_t, 6>{0, 1023, 1024, 1700, kLength - 1, kLength}) {
        Search search{oracle};
        for (uint64_t n = 0; n < 700; ++n)
            search.add(n % 3);
        for (uint64_t n = 0; n < 2 * kLength; ++n) {
            uint64_t state = n % kLength;
            search.add((next_random(state) + (n == kLength + different ? 1 : 0)) % 16);
        }
        search.expect_reads(700, 700 + kLength, kLength);
    }
}

void test_two_windows_with_one_fingerprint_are_not_equal() {
    // POLY_BASE - 1 is a multiple of 4.  So two keys that differ by 2^62 can change
    // places with no change of the polynomial, and the order changes no sum.  Only
    // the compare of the keys tells the two windows apart.
    constexpr uint64_t kFar = 7 + (uint64_t{1} << 62);
    IterationHistory history{};
    for (const uint64_t key : ::fixy::FixedArray<uint64_t, 6>{7, kFar, 5, kFar, 7, 5})
        CRUCIBLE_TEST_ASSERT(kTest, history.try_append(kAlloc, key).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, history.fingerprint_of(0, 3) == history.fingerprint_of(3, 3));
    CRUCIBLE_TEST_ASSERT(kTest, history.window_sum(0, 3) == history.window_sum(3, 6));
    CRUCIBLE_TEST_ASSERT(kTest, !history.windows_equal(0, 3, 3) && !history.is_square(6, 3));
    CRUCIBLE_TEST_ASSERT(kTest, history.windows_equal(2, 5, 1));
}

void test_a_slot_gives_its_start_from_each_base() {
    // A slot holds the start modulo MAX_OPS, and the base of the time gives the rest.
    for (const uint64_t base : ::fixy::FixedArray<uint64_t, 4>{0, 1, kMostOps - 1, 5 * kMostOps + 77}) {
        for (const uint64_t distance : ::fixy::FixedArray<uint64_t, 4>{0, 1, 4096, kMostOps - 1}) {
            const uint64_t hash = ::foundation::reflect::fmix64(base + distance);
            const auto slot = IterationWindowSlot::of(hash, base + distance);
            CRUCIBLE_TEST_ASSERT(kTest, !slot.is_empty() && slot.start_from(base) == base + distance);
            CRUCIBLE_TEST_ASSERT(kTest, slot.has_tag_of(hash) && !slot.has_tag_of(~hash));
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, IterationWindowSlot{}.is_empty() && sizeof(IterationWindowSlot) == 4);
}

}  // namespace

int main() {
    Oracle oracle{};
    test_links_across_the_eviction(oracle);
    ::fixy::check::pass(kTest, "  links_across_the_eviction: PASSED\n");
    test_links_across_trims_and_rebuilds(oracle);
    ::fixy::check::pass(kTest, "  links_across_trims_and_rebuilds: PASSED\n");
    test_links_after_a_period_breaks(oracle);
    ::fixy::check::pass(kTest, "  links_after_a_period_breaks: PASSED\n");
    test_a_rebuild_of_each_small_history(oracle);
    test_a_long_square_with_one_different_key(oracle);
    test_two_windows_with_one_fingerprint_are_not_equal();
    test_a_slot_gives_its_start_from_each_base();
    ::fixy::check::pass(kTest, "test_iteration_history: passed\n");
    return 0;
}
