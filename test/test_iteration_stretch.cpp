// The search of the detector accepts the same periods at the same ops as an oracle
// that knows no stretch, and it compares a bounded count of keys for each op.
//
// The oracle holds the letter of each op.  For each period it counts how many of the
// newest ops have the letter of the op one period earlier.  This count alone tells
// whether two windows are equal, whether a square ends at an op, and which root a
// body has.  So the oracle has no fingerprint, no link and no memory of a root.

#include <crucible/IterationDetector.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::IterationDetector;
using crucible::IterationHistory;
using crucible::SchemaHash;
using crucible::ShapeHash;
using BoundarySource = IterationDetector::BoundarySource;
using MarkKind = IterationDetector::MarkKind;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

constexpr uint64_t K = IterationDetector::K;
constexpr ShapeHash kShape{7};

// The most ops of one stream beside the oracle, and its longest period.
constexpr std::size_t kMostOps = 4096;
constexpr std::size_t kMostPeriod = kMostOps / 2;

// The event that comes between two ops of a stream.
enum class Door : uint8_t {
    none,
    gap,
    divergence,
    reset,
    marks,
};

[[nodiscard]] SchemaHash schema_of(uint64_t letter) { return SchemaHash{letter + 1}; }

// The term of one op in the sum of a body (IterationHistory::window_sum).
[[nodiscard]] uint64_t sum_term_of(uint64_t letter) {
    const uint64_t shape = ::foundation::reflect::fmix64(kShape.raw() + IterationHistory::POLY_BASE);
    const uint64_t key = ::foundation::reflect::fmix64(schema_of(letter).raw() ^ shape);
    return ::foundation::reflect::fmix64(key ^ IterationHistory::SUM_SALT);
}

class Random {
public:
    explicit Random(uint64_t seed) : state_{seed} {}

    // A number from zero up to bound, without bound.
    [[nodiscard]] uint64_t below(uint64_t bound) {
        return ::foundation::reflect::fmix64(state_ += 0x9E3779B97F4A7C15ULL) % bound;
    }

private:
    uint64_t state_ = 0;
};

// One detector beside the oracle.
class Stream {
public:
    // Gives the next op to both.  When the op runs the search, the detector must
    // accept the period of the oracle, or none when the oracle has none.
    void add(uint64_t letter) {
        note_letter(letter);
        const bool runs_search = detector_.period_ == 0 && detector_.source_ == BoundarySource::periodicity
                              && detector_.signature_len.get() + 1 >= K;
        const uint32_t expected = runs_search ? expected_period() : 0;
        const uint64_t keys_before = detector_.compared_keys();
        static_cast<void>(detector_.check(kAlloc, schema_of(letter), kShape));
        is_in_stretch_ = false;
        if (!runs_search || detector_.source_ != BoundarySource::periodicity) return;
        CRUCIBLE_TEST_ASSERT(kTest, detector_.period_ == expected && "the search accepts the period of the oracle");
        // A period names itself with the sum of its body, so the terms of the oracle
        // are the terms of the detector.
        if (expected != 0) CRUCIBLE_TEST_ASSERT(kTest, detector_.period_body_sum_ == body_sum(expected));
        accepted_ += expected != 0 ? 1 : 0;
        // An op that only extends its stretches compares one key for each of them.  Any
        // other compare of the search has 2 * K keys or more.
        const uint64_t keys = detector_.compared_keys() - keys_before;
        is_in_stretch_ = expected == 0 && keys != 0 && keys <= IterationDetector::MAX_STRETCHES;
        stretch_ops_ += is_in_stretch_ ? 1 : 0;
    }

    // Opens the door before the next op.
    void open(Door door) {
        switch (door) {
            case Door::none:
                return;
            case Door::gap:
                detector_.note_gap();
                break;
            case Door::divergence:
                detector_.restart_after_divergence(IterationDetector::OpKey::of(schema_of(0), kShape));
                break;
            case Door::reset:
                detector_.reset();
                break;
            case Door::marks:
                detector_.note_mark(MarkKind::forward_entry, detector_.pos_, detector_.pos_);
                break;
            default:
                ::fixy::unreachable();
        }
        stretches_left_ += is_in_stretch_ ? 1 : 0;
        is_in_stretch_ = false;
    }

    [[nodiscard]] IterationDetector const& detector() const { return detector_; }
    [[nodiscard]] bool is_in_stretch() const { return is_in_stretch_; }
    // The ops that only extended a stretch, the doors that opened after such an op, and
    // the accepted periods.
    [[nodiscard]] uint64_t stretch_ops() const { return stretch_ops_; }
    [[nodiscard]] uint64_t stretches_left() const { return stretches_left_; }
    [[nodiscard]] uint64_t accepted() const { return accepted_; }

private:
    using RunSlot = ::fixy::Index<kMostPeriod>;

    // The newest ops of the history of the detector, one after the other, that have the
    // letter of the op one period earlier.  The history holds both ops of each pair.
    [[nodiscard]] uint64_t run_of(uint64_t period) const {
        return runs_.at(RunSlot::check(period - 1).expect("the oracle holds each period of a stream"));
    }

    void note_letter(uint64_t letter) {
        const auto written = ::fixy::narrow<uint8_t>(letter).expect("a letter is below 256");
        letters_.set(::fixy::Index<kMostOps>::check(ops_).expect("a stream has at most kMostOps ops"), written);
        // The op with the longest period of the history has the oldest op as its pair, so
        // its count starts again.
        const uint64_t held = detector_.pos_ - detector_.base_;
        for (const RunSlot slot : runs_.indices()) {
            const uint64_t period = slot.raw() + 1;
            if (period > held) break;
            const uint8_t earlier = *letters_.get(ops_ - period).expect("the op is in the stream");
            const uint32_t before = period == held ? 0 : runs_.at(slot);
            runs_.set(slot, earlier == written ? before + 1 : 0);
        }
        ++ops_;
        sums_.set(::fixy::Index<kMostOps + 1>::check(ops_).expect("a stream has at most kMostOps ops"),
                  sum_before(ops_ - 1) + sum_term_of(letter));
    }

    [[nodiscard]] uint64_t sum_before(uint64_t op) const { return *sums_.get(op).expect("the op is in the stream"); }

    // The sum of the period ops before the newest window.
    [[nodiscard]] uint64_t body_sum(uint64_t period) const {
        return sum_before(ops_ - K) - sum_before(ops_ - K - period);
    }

    // The shortest length that divides the period and with which its body repeats.
    [[nodiscard]] uint64_t root_of(uint64_t period) const {
        for (uint64_t root = 1; root < period; ++root) {
            if (period % root == 0 && run_of(root) >= period - root + K) return root;
        }
        return period;
    }

    // The period that the search must accept at the newest op, or zero.  The base of
    // the detector tells which ops the search can read.  O(kMostPeriod).
    [[nodiscard]] uint32_t expected_period() const {
        const uint64_t room = detector_.pos_ + 1 - K - detector_.base_;
        uint32_t tested = 0;
        for (uint64_t period = 1; 2 * period <= room; ++period) {
            if (run_of(period) < K) continue;
            if (++tested > IterationDetector::MAX_CANDIDATES) return 0;
            if (period < K || run_of(period) < period + K) continue;
            const auto length = ::fixy::narrow<uint32_t>(period).expect("a period fits the stream");
            if (detector_.is_refuted(length, body_sum(period)) || period >= 2 * root_of(period) + K) continue;
            return length;
        }
        return 0;
    }

    IterationDetector detector_{};
    ::fixy::FixedArray<uint8_t, kMostOps> letters_{};
    ::fixy::FixedArray<uint64_t, kMostOps + 1> sums_{};
    ::fixy::FixedArray<uint32_t, kMostPeriod> runs_{};
    uint64_t ops_ = 0;
    uint64_t stretch_ops_ = 0;
    uint64_t stretches_left_ = 0;
    uint64_t accepted_ = 0;
    bool is_in_stretch_ = false;
};

using Body = ::fixy::FixedList<uint8_t, 512>;

void append_letter(Body& body, uint64_t letter) {
    static_cast<void>(body.append(::fixy::narrow<uint8_t>(letter).expect("a letter is below 256"))
                          .expect("a body has at most 512 ops"));
}

// A head, many copies of one group and a tail, or some copies of such a run.  The
// letters come from a small set, so many windows are equal by chance.
[[nodiscard]] Body random_body(Random& random) {
    const uint64_t letters = 2 + random.below(5);
    const uint64_t root = 1 + random.below(9);
    const uint64_t outer = random.below(3) == 0 ? 2 + random.below(4) : 1;
    const uint64_t copies = outer == 1 ? 8 + random.below(14) : 5 + random.below(4);
    Body group{};
    for (uint64_t n = 0; n < root; ++n)
        append_letter(group, random.below(letters));
    Body body{};
    for (uint64_t n = random.below(12); n > 0; --n)
        append_letter(body, random.below(letters));
    for (uint64_t run = 0; run < outer; ++run) {
        for (uint64_t copy = 0; copy < copies; ++copy) {
            for (const uint8_t letter : group)
                append_letter(body, letter);
        }
        for (uint64_t n = 1 + random.below(10); n > 0; --n)
            append_letter(body, random.below(letters));
    }
    return body;
}

struct Counts {
    uint64_t stretch_ops = 0;
    uint64_t stretches_left = 0;
    uint64_t accepted = 0;
};

// Gives eight turns of one random body to a detector and the oracle.  One turn can
// have another letter at one op.  The door opens at some ops of a stretch and at some
// other ops.
[[nodiscard]] Counts run_random_stream(uint64_t seed, Door door) {
    constexpr uint64_t kTurns = 8;
    Random random{seed};
    const Body body = random_body(random);
    const uint64_t changed_op = random.below(2) == 0 ? random.below(kTurns * body.size()) : ~uint64_t{0};
    Stream stream{};
    uint64_t op = 0;
    uint64_t second_mark = 0;
    for (uint64_t turn = 0; turn < kTurns; ++turn) {
        for (const uint8_t letter : body) {
            // A stream has two marks at a short distance, so the marks end soon after the
            // second one.  The first one comes inside a stretch.
            const bool can_open = door == Door::marks ? second_mark == 0 && stream.is_in_stretch() : door != Door::none;
            const bool opens = can_open && random.below(stream.is_in_stretch() ? 29 : 311) == 0;
            if (opens || (second_mark != 0 && op == second_mark)) stream.open(door);
            if (opens && door == Door::marks) second_mark = op + 1 + random.below(9);
            stream.add(op == changed_op ? letter + uint64_t{1} : letter);
            ++op;
        }
    }
    return Counts{
        .stretch_ops = stream.stretch_ops(), .stretches_left = stream.stretches_left(), .accepted = stream.accepted()};
}

// Many random streams with one door.  Each count must be large, or the streams show
// nothing about a stretch.
void expect_answers_of_the_oracle(Door door, uint64_t streams) {
    Counts total{};
    for (uint64_t seed = 1; seed <= streams; ++seed) {
        const Counts counts = run_random_stream(seed * 1000 + static_cast<uint64_t>(door), door);
        total.stretch_ops += counts.stretch_ops;
        total.stretches_left += counts.stretches_left;
        total.accepted += counts.accepted;
    }
    CRUCIBLE_TEST_ASSERT(kTest, total.stretch_ops >= 10 * streams && total.accepted >= 2 * streams);
    CRUCIBLE_TEST_ASSERT(kTest, door == Door::none || total.stretches_left >= streams / 4);
}

constexpr uint64_t kGroup = 17;
constexpr uint64_t kTrap = 3 * kGroup;

void add_groups(Stream& stream, uint64_t copies) {
    for (uint64_t n = 0; n < copies * kGroup; ++n)
        stream.add(n % kGroup);
}

// Ops that repeat no letter among them, so they hold no square.
void add_different_ops(Stream& stream, uint64_t count) {
    for (uint64_t n = 0; n < count; ++n)
        stream.add(20 + n);
}

// The periods kGroup and 2 * kGroup are refuted.  The restart makes the positions of
// the next ops small.
void refute_the_group(Stream& stream) {
    for (uint32_t turn = 0; turn < 5; ++turn) {
        add_groups(stream, 9);
        add_different_ops(stream, 40);
    }
    stream.open(Door::divergence);
}

// The search is inside a stretch of the root kGroup.
void open_a_stretch(Stream& stream) {
    refute_the_group(stream);
    add_groups(stream, 9);
    CRUCIBLE_TEST_ASSERT(kTest, stream.is_in_stretch());
}

// A square of kTrap ops, whose last op has the letter of the op kGroup before it.  So
// a stretch of the root kGroup that did not end could take this one op, and then refuse
// the period of the square as a multiple of the root.
//
// A search that extends no stretch drops it.  So a stretch can outlive only a time with
// no search, and only the first search after that time can take it up.  The square starts
// at each distance from the door, and one distance puts its last op at that search.
// The second mark comes before the op of its number, counted from the door.
void add_the_trap(Stream& stream, uint64_t distance, uint64_t second_mark = ~uint64_t{0}) {
    const uint64_t accepted = stream.accepted();
    for (uint64_t n = 0; n < distance + 5 * kTrap; ++n) {
        if (n == second_mark) stream.open(Door::marks);
        const uint64_t position = (n - distance) % kTrap;
        if (n < distance)
            stream.add(20 + n);
        else
            stream.add(150 + (position == kTrap - 1 ? position - kGroup : position));
    }
    CRUCIBLE_TEST_ASSERT(kTest, stream.accepted() > accepted && stream.detector().period_ == kTrap);
}

void test_a_restart_ends_a_stretch() {
    // The first search after a restart starts at the first op.  Marks after the restart
    // hold it back.  With one op more in the stretch, the search then starts at the
    // position after the end of the stretch, which is a position of the old stream.
    for (const Door door : ::fixy::FixedArray<Door, 2>{Door::divergence, Door::reset}) {
        for (uint64_t distance = 0; distance < kTrap; ++distance) {
            Stream stream{};
            open_a_stretch(stream);
            stream.add(0);
            CRUCIBLE_TEST_ASSERT(kTest, stream.is_in_stretch());
            const uint64_t next_start = stream.detector().pos_ + 1 - K;
            stream.open(door);
            stream.open(Door::marks);
            add_the_trap(stream, distance, kTrap);
            // The marks end when the newest one is more than two distances old, and the
            // switch to the search takes that op.
            CRUCIBLE_TEST_ASSERT(kTest, kTrap + 2 * kTrap + 2 - K == next_start);
        }
    }
}

void test_a_refused_op_ends_a_stretch() {
    for (uint64_t distance = 0; distance < kTrap; ++distance) {
        Stream stream{};
        open_a_stretch(stream);
        stream.open(Door::gap);
        add_the_trap(stream, distance);
    }
}

void test_marks_end_a_stretch() {
    // Two marks of a distance of 2 * kTrap ops give the boundaries for three times that
    // distance.  The trap passes in this time, and the search starts again behind it.
    for (uint64_t distance = 0; distance < kTrap; ++distance) {
        Stream stream{};
        open_a_stretch(stream);
        stream.open(Door::marks);
        add_different_ops(stream, 2 * kTrap);
        stream.open(Door::marks);
        CRUCIBLE_TEST_ASSERT(kTest, stream.detector().source_ == BoundarySource::forward_mark);
        add_the_trap(stream, distance);
        CRUCIBLE_TEST_ASSERT(kTest, stream.detector().source_ == BoundarySource::periodicity);
    }
}

void test_a_period_that_breaks_ends_a_stretch() {
    // The body has nine groups and 47 other ops.  The stream starts inside the groups, so
    // the first square of the body ends inside a stretch of the root kGroup.  The trap
    // passes while the period of the body holds.  The period breaks at its next boundary,
    // and the search starts again behind the trap.
    constexpr uint64_t kBody = 9 * kGroup + 47;
    for (uint64_t distance = 0; distance < kTrap; ++distance) {
        Stream stream{};
        refute_the_group(stream);
        const uint32_t boundaries = stream.detector().boundaries_detected.get();
        bool accepts_in_a_stretch = false;
        for (uint64_t op = 130; stream.detector().boundaries_detected.get() == boundaries; ++op) {
            CRUCIBLE_TEST_ASSERT(kTest, op < 4 * kBody);
            const uint64_t position = op % kBody;
            const bool was_in_stretch = stream.is_in_stretch();
            const bool had_period = stream.detector().period_ != 0;
            stream.add(position < 9 * kGroup ? position % kGroup : 20 + position - 9 * kGroup);
            if (!had_period && stream.detector().period_ == kBody) accepts_in_a_stretch = was_in_stretch;
        }
        CRUCIBLE_TEST_ASSERT(kTest, accepts_in_a_stretch && stream.detector().period_ == kBody);
        add_the_trap(stream, distance);
    }
}

void test_a_period_longer_than_half_of_a_stretch() {
    // The body is nine groups and the first ops of one more, so it is one stretch, and
    // the next body ends that stretch.  Its period is no multiple of the root, and it is
    // as long as the stretch.  The first square of the body ends with the stretch.
    for (uint64_t part = 1; part < kGroup; ++part) {
        const uint64_t body = 9 * kGroup + part;
        Stream stream{};
        refute_the_group(stream);
        for (uint64_t op = 0; op < 2 * body + K; ++op) {
            CRUCIBLE_TEST_ASSERT(kTest, stream.detector().period_ == 0);
            stream.add(op % body % kGroup);
        }
        CRUCIBLE_TEST_ASSERT(kTest, stream.detector().period_ == body);
    }
}

void test_a_square_shorter_than_the_root() {
    // The group ends with two copies of a word of six ops.  Inside a run the start of
    // the next group follows them, so the word is no candidate.  After the last group the
    // word goes on.  Then the square of the word ends with the stretch, and the search
    // accepts its period.
    constexpr uint64_t kWord = 6;
    const auto add_run = [](Stream& stream) {
        for (uint64_t op = 0; op < 9 * kGroup; ++op) {
            const uint64_t position = op % kGroup;
            stream.add(position < kGroup - kWord ? position : position - kWord);
        }
    };
    Stream stream{};
    for (uint32_t turn = 0; turn < 5; ++turn) {
        add_run(stream);
        add_different_ops(stream, 40);
    }
    stream.open(Door::divergence);
    add_run(stream);
    CRUCIBLE_TEST_ASSERT(kTest, stream.is_in_stretch());
    for (uint64_t n = 0; n < K; ++n)
        stream.add(kGroup - 2 * kWord + n);
    CRUCIBLE_TEST_ASSERT(kTest, stream.detector().period_ == kWord);
}

// The letter at a position of a body that is a count of copies of one window, each with
// one separator behind it.  The last eight separators are two orders of the same four, so
// the last four copies and the four before them have one sum and other ops.
[[nodiscard]] uint64_t letter_of_copies(uint64_t count, uint64_t position) {
    constexpr ::fixy::FixedArray<uint64_t, 8> kLastSeparators{1, 2, 3, 4, 2, 4, 1, 3};
    const uint64_t copy = position / (K + 1);
    if (position % (K + 1) != K) return 100 + position % (K + 1);
    if (copy + kLastSeparators.size() < count) return 1000 + copy;
    return *kLastSeparators.get(copy + kLastSeparators.size() - count).expect("the copy is one of the last eight");
}

void test_an_op_tests_a_fixed_count_of_candidates() {
    // The first square of the body ends at the start of a window.  The count of copies
    // is the number of the candidate that is the period of the body.  So the search
    // accepts the period there only when the count is at most MAX_CANDIDATES.  Else it
    // accepts it one op later, because the window of that op has a separator that occurs
    // once.  Before the period, the fourth candidate has two bodies with one sum.
    constexpr uint64_t kMost = IterationDetector::MAX_CANDIDATES;
    for (uint64_t count = kMost; count <= kMost + 1; ++count) {
        const uint64_t body = count * (K + 1);
        const uint64_t accept = 2 * body + K - 1 + (count > kMost ? 1 : 0);
        IterationDetector detector{};
        for (uint64_t op = 0; op <= accept; ++op) {
            CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == 0);
            static_cast<void>(detector.check(kAlloc, schema_of(letter_of_copies(count, op % body)), kShape));
        }
        CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == body);
    }
}

// The ops of a body: copies of a group and some other ops, all of it some times, and
// then 40 ops that occur once.
struct Shape {
    uint64_t group = 0;
    uint64_t copies = 0;
    uint64_t others = 0;
    uint64_t outer_copies = 0;

    [[nodiscard]] uint64_t outer_length() const { return group * copies + others; }
    [[nodiscard]] uint64_t length() const { return outer_length() * outer_copies + 40; }
    [[nodiscard]] uint64_t letter_at(uint64_t op) const {
        if (op >= outer_length() * outer_copies) return 1000000 + op;
        const uint64_t position = op % outer_length();
        return position < group * copies ? position % group : 1000 + position;
    }
};

// The keys that the search compares are at most four for each op, in each turn of the
// body, also when the body holds thousands of equal groups.  The detector refutes the
// two periods of each group, and in the sixth turn it accepts the period of the body.
void test_equal_groups_cost_few_keys() {
    const ::fixy::FixedArray<Shape, 4> shapes{
        Shape{.group = 17, .copies = 400, .others = 0, .outer_copies = 1},
        Shape{.group = 17, .copies = 1000, .others = 0, .outer_copies = 1},
        Shape{.group = 17, .copies = 10, .others = 30, .outer_copies = 40},
        Shape{.group = 7, .copies = 8, .others = 9, .outer_copies = 200},
    };
    for (Shape const& shape : shapes) {
        IterationDetector detector{};
        for (uint32_t turn = 0; turn < 6; ++turn) {
            const uint64_t before = detector.compared_keys();
            for (uint64_t op = 0; op < shape.length(); ++op)
                static_cast<void>(detector.check(kAlloc, schema_of(shape.letter_at(op)), kShape));
            CRUCIBLE_TEST_ASSERT(kTest, detector.compared_keys() - before <= 4 * shape.length());
        }
        CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == shape.length());
    }
}

// A search that starts inside a long run of one group finds the begin of the run at its
// first square.  So it compares one time the run, and then one key for each op.
void test_a_search_that_starts_inside_a_run_costs_few_keys() {
    constexpr Shape kShort{.group = 17, .copies = 100, .others = 0, .outer_copies = 1};
    constexpr uint64_t kRun = 600 * 17;
    IterationDetector detector{};
    for (uint64_t op = 0; op < 6 * kShort.length(); ++op)
        static_cast<void>(detector.check(kAlloc, schema_of(kShort.letter_at(op % kShort.length())), kShape));
    CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == kShort.length());
    const uint64_t before = detector.compared_keys();
    for (uint64_t op = 0; op < kRun; ++op)
        static_cast<void>(detector.check(kAlloc, schema_of(op % 17), kShape));
    CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == 0);
    CRUCIBLE_TEST_ASSERT(kTest, detector.compared_keys() - before <= 2 * kRun);
}

// A stretch can be longer than the history.  Then each op evicts one op of it, and the
// search accepts no period, compares one key for each op, and finds the next period at
// its first square.  The root is long, so an op has at most 32 candidates.
void test_a_stretch_longer_than_the_history() {
    constexpr uint64_t kRoot = 8000;
    constexpr uint64_t kNextBody = 140;
    constexpr Shape kFiveRoots{.group = kRoot, .copies = 5, .others = 0, .outer_copies = 1};
    IterationDetector detector{};
    const auto add = [&detector](uint64_t letter) {
        static_cast<void>(detector.check(kAlloc, schema_of(letter), kShape));
    };
    for (uint64_t op = 0; op < 4 * kFiveRoots.length(); ++op)
        add(kFiveRoots.letter_at(op % kFiveRoots.length()));
    detector.restart_after_divergence(IterationDetector::OpKey::of(schema_of(0), kShape));
    const uint64_t before = detector.compared_keys();
    const uint64_t ops = IterationDetector::HISTORY_MAX_CAPACITY + 5000;
    for (uint64_t op = 0; op < ops; ++op) {
        add(op % kRoot);
        CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == 0);
    }
    // The square that names the stretch costs a compare of its body and of the root.
    CRUCIBLE_TEST_ASSERT(kTest, detector.base_ > 4000 && detector.compared_keys() - before <= ops + 2 * 3 * kRoot);
    for (uint64_t op = 0; op < 2 * kNextBody + K; ++op) {
        CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == 0);
        add(10000 + op % kNextBody);
    }
    CRUCIBLE_TEST_ASSERT(kTest, detector.period_ == kNextBody);
}

}  // namespace

int main() {
    for (const Door door :
         ::fixy::FixedArray<Door, 5>{Door::none, Door::gap, Door::divergence, Door::reset, Door::marks})
        expect_answers_of_the_oracle(door, 30);
    test_a_restart_ends_a_stretch();
    test_a_refused_op_ends_a_stretch();
    test_marks_end_a_stretch();
    test_a_period_that_breaks_ends_a_stretch();
    test_a_period_longer_than_half_of_a_stretch();
    test_a_square_shorter_than_the_root();
    test_an_op_tests_a_fixed_count_of_candidates();
    test_equal_groups_cost_few_keys();
    test_a_search_that_starts_inside_a_run_costs_few_keys();
    test_a_stretch_longer_than_the_history();
    ::fixy::check::pass(kTest, "test_iteration_stretch: passed\n");
    return 0;
}
