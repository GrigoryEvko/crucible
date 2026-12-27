#pragma once

#include <cstdint>
#include <utility>

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <foundation/Platform.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

namespace crucible {

// Finds iteration boundaries in a continuous stream of operations.
//
// Each operation is one key, a mix of its schema hash and its shape hash.
// That is the pair the replay guard compares, so a period of keys is a
// period the guard accepts.
//
// The window of an op is the K keys that end at it.  A table maps the
// fingerprint of each window to the newest op where an equal window starts.
// Each window also keeps a link to the window before it with the same
// fingerprint.  A period can thus start at any op of the stream, and a
// prefix of ops that never occur again does not stop the search.
//
// An earlier equal window only proposes a period.  It does not prove one.
// An iteration can contain a window more than once.  An inference forward
// records the same ten ops for each Linear layer, so a window of one layer
// occurs at every layer.
//
// A period P is accepted only when the P ops before a window equal the P ops
// before those (a square).  The search tests the earlier equal windows of the
// newest window, the nearest first.  A square can also come from repeated
// layers inside one iteration.  Such a period breaks when the stream stops
// repeating at it, and a period that is refuted is kept, with its body, so
// the search skips it.  Otherwise the same layer square is found again after
// each restart.
//
// A run of equal groups inside one iteration, such as one group of ops for
// each tensor of an optimizer step, gives a square of each multiple of the
// group.  The body of such a square is a power of a shorter root.  The search
// accepts the smallest multiple of a root that is K or more, and the next
// multiple as one fallback, so a run gives at most two periods.
//
// One break does not refute a period.  The recorded stream has gaps: the
// foreground records nothing while it aligns or replays, and a gap breaks
// the true period once, after which it holds again.  A period is refuted on
// its second break, or on a break followed by a divergence of the region
// that replayed it.
//
// A divergence of the region of a period with a unique phase refutes the
// period at once, and the refutation keeps the key of the op at which the
// foreground left the region.  A one-time event, such as a checkpoint save,
// thus refutes the true period, and the stream gets the fallback of two
// iterations.  A later divergence of a period of the same root at another op
// lifts the refutation, because two divergences at two ops come from two
// events.  The end of a run of equal groups, and an event that repeats,
// diverge at the same op each time, so they lift nothing.  Each refutation is
// lifted at most LIFTS_PER_REFUTATION times.
//
// A boundary is reported only at an accepted period, and each report proves
// that the iteration just completed equals the iteration before it.
//
// Sources of a boundary
//   The front end can mark the first op of an iteration (an iteration mark,
//   after the step of an optimizer) and the first op of a forward (a forward
//   mark).  The detector takes the boundaries of the strongest live source:
//   the iteration marks, then the forward marks, then the periodicity of the
//   stream above.  A kind of mark is live while its newest mark is at most
//   twice the widest gap between its held marks old, or MAX_PERIOD old while
//   no gap is known, and the detector keeps the widest gap of each kind over
//   a restart.  A source that stops gives the boundaries back to the next
//   one, and the periodicity search builds its table again.
//
//   At a mark m of the source, the detector tests each earlier held mark e of
//   the kind, the nearest first, and takes the first period P = m - e whose
//   square ends at m.  So a mark reports a boundary with the same proof as a
//   period: the iteration just completed equals the one before it.  Two
//   marks in each iteration, such as the steps of two optimizers, give a
//   period of the mark two back.  After a boundary, a mark before the next
//   predicted boundary starts no boundary, so two boundaries of one period
//   never overlap.  The window at the mark must occur once in the body, as
//   the front end makes it by the bit of the mark in the guard word.  A kind
//   whose window repeats names no boundary until reset(), so the foreground
//   never aligns a region of it at the wrong copy.  A marked period is a fact
//   of the program, so no divergence refutes it.
//
// The exit of a forward
//   The front end can also mark the exit of a forward (end_forward).  Then an
//   iteration is one forward, from its entry to its exit, and the ops that
//   the program runs between two forwards, such as a loss, are part of no
//   iteration.  The caller gives them to no check() (is_between_forwards), so
//   the history holds the forwards alone.  At an exit the detector compares
//   the forward with the newest FORWARDS_HELD forwards, and with the
//   fingerprint of the newest forward of its model.  An equal one of the same
//   model proves the iteration.  So two sizes that take turns get an iteration
//   each, and so does each model, however many models take turns.  A forward of
//   fewer than K ops is one too, because its entry and its exit name its place.
//
//   A forward with no exit, such as one whose iteration goes on through a
//   backward, ends that mode: the detector then takes the forward marks as
//   the text above says.  An iteration mark ends it too, and while the
//   iteration marks are live no exit cuts.  An exit names a forward only when
//   the detector holds its entry and each of its ops, so a mark that the
//   queue of the marks lost never joins two forwards.
//
// A body of opaque ops alone (kOpaqueOpSchema of crucible/Types.h) is no
// period.  Each refused op of one depth gives one key, so a run of refused
// ops, such as a warm-up, is a run of one key, and its squares would report a
// boundary at each K ops and publish a region that Crucible computes no op
// of.  The detector keeps the end of the newest op that is not opaque, and a
// square is a candidate only when its body holds such an op.
//
// Assumptions:
//   - The detector runs on the background thread, never on the foreground
//     dispatch path.  It keeps a history of keys in a ring that grows from
//     HISTORY_MIN_CAPACITY to HISTORY_MAX_CAPACITY slots, and a window table
//     of two slots for each slot of the ring.  At the largest capacity the
//     two take 32 MiB.
//   - A period is at least K ops.  A stream with a shorter true period gets
//     the smallest multiple of it that is K or more.
//   - A period is at most MAX_PERIOD ops, because a square of P ops needs
//     2P + K + 1 slots of history.  When the history fills the largest ring,
//     the detector forgets its oldest op for each new op.  A stream whose
//     true period is longer than MAX_PERIOD then gets no boundary, and the
//     memory of the detector stays at the bound.
//   - The search tests at most MAX_CANDIDATES earlier windows for each op.
//     A stream from a small set of keys can repeat a window many times, and
//     the bound keeps the cost of one op constant.
// One slot of the window table of IterationDetector: the start of the newest
// window of a fingerprint plus one, or zero for an empty slot, and the
// fingerprint.  The two words of a slot share one cache line, so a probe
// costs one miss.  The class stands outside the detector, so its default
// member initializers are complete when the Option of the table of the
// detector reads the class.
struct IterationWindowSlot {
    uint64_t start_plus_one = 0;
    uint64_t fingerprint = 0;
};

struct IterationDetector {
    static constexpr uint32_t K = 5;

    // Each period that breaks costs one entry.  A body of N identical layers
    // can produce N/2 layer squares, and each one breaks.
    static constexpr uint32_t REFUTED_CAPACITY = 32;

    // The ring of the history grows by doubling between these capacities.
    // A small model keeps a small ring, because a confirmed period trims
    // the history to two iterations.
    static constexpr uint32_t HISTORY_MIN_CAPACITY = uint32_t{1} << 12;
    static constexpr uint32_t HISTORY_MAX_CAPACITY = uint32_t{1} << 19;

    // A square of P ops ending at window start s needs the keys of
    // [s - 2P, s + K) and the prefix before s - 2P.
    static constexpr uint32_t MAX_PERIOD = (HISTORY_MAX_CAPACITY - K - 1) / 2;

    // The most ops that a caller holds for the next report of an iteration
    // (oldest_claimable): the longest iteration and the window after it.
    static constexpr uint32_t MAX_HELD_OPS = MAX_PERIOD + K;

    static constexpr uint32_t MAX_CANDIDATES = 256;

    // The one door into Period is ::fixy::mint_refined<kPeriodBound>(length).
    static constexpr auto kPeriodBound = ::fixy::in_range<K, MAX_PERIOD>;
    using Period = ::fixy::Refined<kPeriodBound, uint32_t>;

    // The number of keys in the window of the newest op.  It rises to K
    // after a restart and stops there.  Only reset() and
    // restart_after_divergence() rewind it.
    using SignatureLen = ::fixy::BoundedMonotonic<uint32_t, K>;

    // Monotonic within one iteration and rewound at each boundary.  The
    // rewind sites call reset_under_quiescence, because an assignment
    // backwards is what the type forbids.
    using OpsSinceBoundary = ::fixy::Monotonic<uint32_t>;

    // A period is refuted after this many breaks.
    static constexpr uint32_t BREAKS_TO_REFUTE = 2;

    // The newest marks of each kind that the detector holds.  A boundary at a
    // mark tests the others as the start of its iteration.
    static constexpr uint32_t MARKS_HELD = 8;

    // The kind of a mark of the front end: the first op after the entry of a
    // forward, or the first op of an iteration.
    enum class MarkKind : uint8_t {
        forward_entry = 0,
        iteration_entry = 1,
    };

    // The newest forwards with an exit that the detector compares with the
    // next one.
    static constexpr uint32_t FORWARDS_HELD = 8;

    // The number of a wrapped model of the front end.  Two forwards of two
    // models are never one iteration.
    enum class ModelNumber : uint8_t {
    };

    // Which use of a ModelNumber a forward belongs to.  The number of a model
    // that ended goes to another model, and the next use begins then
    // (Vigil::forget_model).  The use goes with a forward through the pipeline,
    // so a region of the model before never becomes one of the model after it.
    enum class ModelUse : uint16_t {
    };

    // Which model an iteration belongs to.  An iteration that no exit of a
    // forward ended, such as one of a training loop, is no forward of a model.
    // It is no Option, because the pipeline uses the storage of a work again.
    struct ForwardOwner {
        ModelNumber model{};
        bool is_forward = false;
        ModelUse use{};
    };

    // The exit of a forward.  The length is the count of the ops of the
    // forward in the recorded stream.  is_whole is false for a forward that
    // ended with an error, and for one with an op that the stream does not
    // hold, such as an op of a replayed region.
    struct ForwardEnd {
        uint32_t length = 0;
        ModelNumber model{};
        bool is_whole = false;
        ModelUse use{};
    };

    // The source of a boundary, from the weakest to the strongest.
    enum class BoundarySource : uint8_t {
        periodicity = 0,
        forward_mark = 1,
        iteration_mark = 2,
    };

    // A divergence at another op lifts a refutation by a divergence at most
    // this many times.  Two events that repeat at two ops, such as a log
    // every 10 iterations and a save every 7, refute and lift the two periods
    // of one root in turn.  Each turn costs a divergence and a region.  Two
    // lifts for each of the two periods stop that after six divergences of
    // the root, and the root then has no period until reset().
    static constexpr uint32_t LIFTS_PER_REFUTATION = 2;

    // The key of one op, the mix of its schema hash and its shape hash that
    // check() reads.  A restart after a divergence takes the key of the op at
    // which the foreground left the region.
    class OpKey {
    public:
        constexpr OpKey() noexcept = default;

        [[nodiscard]] static constexpr OpKey of(SchemaHash schema_hash, ShapeHash shape_hash) noexcept {
            return OpKey{key_of_(schema_hash, shape_hash)};
        }

        constexpr bool operator==(const OpKey&) const noexcept = default;

    private:
        explicit constexpr OpKey(uint64_t word) noexcept : word_{word} {}

        uint64_t word_ = 0;
    };

    // One period that the stream failed to hold. The body fingerprint is a
    // sum over the body's keys, so it is the same for every rotation of the
    // body. A restart can land at any offset of the iteration.  A lift keeps
    // the period in the ring with no break, so the ring keeps its count of
    // lifts.
    struct RefutedPeriod {
        uint64_t body_sum = 0;
        // The sum of one copy of the root of the body, as body_sum sums the
        // body.  The periods of one root have the same root and root sum.
        uint64_t root_sum = 0;
        // The op at which the region of the period diverged, when a
        // divergence refuted the period.
        OpKey divergent_op{};
        uint32_t period = 0;
        uint32_t root = 0;
        uint32_t breaks = 0;
        // How many times a divergence at another op lifted the refutation.
        uint32_t lifts = 0;
        // Broke in the history the detector holds, since the last restart.
        bool broke_since_restart = false;
        // A divergence refuted the period, and divergent_op holds its op.
        bool is_refuted_by_divergence = false;
        ::fixy::FixedArray<uint8_t, 6> pad{};
    };

    // The marks of one kind: the newest MARKS_HELD absolute indices of
    // check(), in the order of their arrival, which is increasing.  The
    // positions go at each restart.  The widest gap, whether a mark came, and
    // whether a window of a mark repeated in its body stay until reset().
    class MarkTrack {
    public:
        // Adds a mark after the newest one.  The widest gap is the widest
        // distance between two held marks that follow each other.  O(MARKS_HELD).
        void add(uint64_t mark) noexcept {
            marks_.set(Slot::check(next_).expect("the next slot of the marks is below MARKS_HELD"), mark);
            next_ = (next_ + 1) % MARKS_HELD;
            if (count_ < MARKS_HELD) ++count_;
            is_seen_ = true;
            for (uint32_t age = 1; age < count_; ++age)
                widest_gap_ = ::fixy::max(widest_gap_, at_age(age - 1) - at_age(age));
        }

        // The held mark that is age marks older than the newest one.
        [[nodiscard]] uint64_t at_age(uint32_t age) const noexcept {
            CRUCIBLE_PRE(age < count_);
            return marks_.at(Slot::check((next_ + MARKS_HELD - 1 - age) % MARKS_HELD)
                                 .expect("a slot modulo MARKS_HELD is below MARKS_HELD"));
        }

        [[nodiscard]] uint32_t count() const noexcept { return count_; }
        [[nodiscard]] bool holds(uint64_t mark) const noexcept {
            for (uint32_t age = 0; age < count_; ++age) {
                if (at_age(age) == mark) return true;
            }
            return false;
        }
        [[nodiscard]] uint64_t widest_gap() const noexcept { return widest_gap_; }
        [[nodiscard]] bool is_seen() const noexcept { return is_seen_; }
        [[nodiscard]] bool names_no_phase() const noexcept { return names_no_phase_; }

        // A window of a mark of the kind repeated in its body.
        void refuse_phase() noexcept { names_no_phase_ = true; }

        // Forgets the positions, which a restart makes stale.
        void forget_positions() noexcept {
            marks_ = decltype(marks_){};
            count_ = 0;
            next_ = 0;
        }

    private:
        using Slot = ::fixy::Index<MARKS_HELD>;
        ::fixy::FixedArray<uint64_t, MARKS_HELD> marks_{};
        uint64_t widest_gap_ = 0;
        uint32_t count_ = 0;
        uint32_t next_ = 0;
        bool is_seen_ = false;
        bool names_no_phase_ = false;
        ::fixy::FixedArray<uint8_t, 6> pad_{};
    };

    // The newest whole forwards with an exit: the place of each one in the
    // history, in the order of their exits.
    class ForwardTrack {
    public:
        struct Forward {
            uint64_t begin = 0;
            uint32_t length = 0;
            ModelNumber model{};
            ::fixy::FixedArray<uint8_t, 3> pad{};
        };

        // The fingerprint of the keys of a forward, and their count.
        struct Print {
            uint64_t fingerprint = 0;
            uint32_t length = 0;
            uint32_t pad = 0;
        };

        // Adds a forward after the newest one, in the place of the oldest one
        // when the track is full.  O(1).
        void add(Forward const& forward) noexcept {
            forwards_.set(Slot::check(next_).expect("the next slot of the forwards is below FORWARDS_HELD"), forward);
            next_ = (next_ + 1) % FORWARDS_HELD;
            if (count_ < FORWARDS_HELD) ++count_;
        }

        // The held forward that is age forwards older than the newest one.
        [[nodiscard]] Forward at_age(uint32_t age) const noexcept {
            CRUCIBLE_PRE(age < count_);
            return forwards_.at(Slot::check((next_ + FORWARDS_HELD - 1 - age) % FORWARDS_HELD)
                                    .expect("a slot modulo FORWARDS_HELD is below FORWARDS_HELD"));
        }

        [[nodiscard]] uint32_t count() const noexcept { return count_; }

        // Keeps the print of the newest forward of a model, and tells whether
        // the forward of the model before it had the same one.  O(1).
        [[nodiscard]] bool exchange_print(ModelNumber model, Print const& newest) noexcept {
            const Print before = newest_prints_.exchange(place_of_(model), newest);
            return before.length == newest.length && before.fingerprint == newest.fingerprint;
        }

        void clear() noexcept { *this = ForwardTrack{}; }

    private:
        using Slot = ::fixy::Index<FORWARDS_HELD>;

        [[nodiscard]] static ::fixy::Index<256> place_of_(ModelNumber model) noexcept {
            return ::fixy::Index<256>::check(::fixy::bit_cast<uint8_t>(model)).expect("a byte is below 256");
        }

        // The print of the newest forward of each model, with the length 0 for
        // a model with no forward.  It has no limit of the ops between two
        // forwards of a model, and it holds no key of the history.
        ::fixy::FixedArray<Print, 256> newest_prints_{};
        ::fixy::FixedArray<Forward, FORWARDS_HELD> forwards_{};
        uint32_t count_ = 0;
        uint32_t next_ = 0;
    };

    // True while a period is accepted.
    bool confirmed = false;

    // The phase window of the accepted period occurs once in each copy of
    // the root of the body. Only then does a divergence refute the period:
    // with a phase window that repeats at other places of the body, the
    // foreground can align at the wrong copy, and the divergence says nothing
    // about the period. Each copy of the root is the same ops, so the
    // foreground follows the same ops from each copy of its window.
    bool phase_is_unique = false;

    SignatureLen signature_len = ::fixy::mint_bounded_monotonic<uint32_t, K>(0u);
    OpsSinceBoundary ops_since_boundary = ::fixy::mint_monotonic<uint32_t>(0u);
    ::fixy::Monotonic<uint32_t> boundaries_detected = ::fixy::mint_monotonic<uint32_t>(0u);
    uint32_t last_completed_len = 0;

    // Zero while no period is accepted.
    uint32_t period_ = 0;

    // The body fingerprint of the accepted period.
    uint64_t period_body_sum_ = 0;

    // The root of the body of the accepted period, and the sum of one copy
    // of it (RefutedPeriod).
    uint32_t period_root_ = 0;
    uint64_t period_root_sum_ = 0;

    // How many accepted periods have reported a boundary since the last
    // restart, and whether the current one has.
    uint32_t periods_reported_ = 0;
    bool current_period_reported_ = false;

    // Absolute index of the next op that check() receives.
    uint64_t pos_ = 0;

    // The marks of each kind (note_mark).  A mark can be ahead of pos_,
    // because the producer runs ahead of the detector.
    MarkTrack forward_marks_{};
    MarkTrack iteration_marks_{};

    // The forwards that their exits ended (end_forward), whether an exit cuts
    // the iterations now, and whether the program is between two forwards.
    ForwardTrack forwards_{};
    bool cuts_forwards_ = false;
    bool is_between_forwards_ = false;
    // The owner of the last forward that was an iteration (last_forward).  It is
    // no read of forwards_, which the mark of a step clears.
    ForwardOwner last_forward_{};

    // The source whose boundaries the detector takes, and the source of the
    // newest boundary that it reported.
    BoundarySource source_ = BoundarySource::periodicity;
    BoundarySource boundary_source_ = BoundarySource::periodicity;

    // The absolute index past the newest op that is not an opaque op, or
    // zero when no such op arrived since the last restart.
    uint64_t last_real_op_end_ = 0;

    // Absolute index where the next iteration starts, while a period is
    // accepted.
    uint64_t next_boundary_ = 0;

    // Absolute index of the oldest op of the history.  The ring also holds
    // the op before it, whose prefix fingerprints start the history.
    uint64_t base_ = 0;

    // Absolute index of the first op after the newest gap (note_gap), or zero with no
    // gap since the last restart.
    uint64_t newest_gap_ = 0;

    // A ring of periods that broke at least once, a lifted one included. It
    // survives restart_after_divergence(), and only reset() clears it.
    ::fixy::FixedArray<RefutedPeriod, REFUTED_CAPACITY> refuted_{};
    uint32_t refuted_count_ = 0;
    uint32_t refuted_next_ = 0;

    // Reports whether the op just received completes an iteration. When it
    // does, last_completed_len holds the iteration length, and the K ops just
    // received are the first K ops of the next iteration.
    //
    // Complexity: amortized O(1) per op.  While the detector searches, each
    // op inserts its window into the table and tests at most MAX_CANDIDATES
    // earlier windows, and each test costs O(1) unless the fingerprints of a
    // square agree.  While a period holds, the detector does not update the
    // table, and a break builds it again in O(history).  An accepted period
    // costs O(P) one time.  The ring and the table grow through the
    // allocation capability.
    //
    // The door is in line in its caller, and it holds the path of each op
    // while a period holds and the ring has room: no call, so no register of
    // the search costs the path a save.  A period is accepted only after the
    // window holds K keys, and each rewind of the window drops the period,
    // so the path reads no length of the window.  Each other op goes to
    // check_searching_, out of line.
    [[nodiscard]] CRUCIBLE_INLINE bool check(::foundation::effects::Alloc alloc, SchemaHash schema_hash,
                                             ShapeHash shape_hash = ShapeHash{}) {
        ops_since_boundary.bump();
        const uint64_t key = key_of_(schema_hash, shape_hash);
        if (schema_hash != kOpaqueOpSchema) last_real_op_end_ = pos_ + 1;
        if (period_ != 0 && has_room_()) [[likely]] {
            write_key_(key);
            const uint64_t op_index = pos_;
            ++pos_;
            if (op_index + 1 == next_boundary_ + K) return verify_boundary_(alloc);
            return false;
        }
        return check_searching_(alloc, key);
    }

    // Notes the newest mark of a kind.  Both counts are counts of the
    // recorded stream: next_op is the stream index of the op that check()
    // receives next, and entry is the stream index of the marked op.  A mark
    // before the last restart names no op of the history, and a mark at or
    // before the newest mark of its kind is no new mark.  So the caller can
    // give the newest mark before each op.  O(MARKS_HELD).
    //
    // The front end marks the first op that it gives after the entry of the
    // forward, or after the step of an optimizer.  The ops of a nest come in
    // post-order (OpDepth), so that op is the first op of the span of the
    // first op of depth zero after the mark, also when the op itself is
    // nested.  The span of an op of depth zero is the op and each op that it
    // runs, and a boundary at the start of a span cuts no nest.  So a
    // boundary at a mark starts the iteration there, and the first op of the
    // region is the first op of a span.
    //
    // A mark of a stronger source than the source of the detector takes over
    // at once.  A mark of the source is the next test of a boundary when no
    // test waits.  A test waits for an earlier mark whose window is not
    // complete, or for the predicted boundary of an accepted period, and each
    // test that ends names the next one (try_marked_boundary_).
    void note_mark(MarkKind kind, uint64_t next_op, uint64_t entry) noexcept {
        if (kind == MarkKind::iteration_entry || (cuts_forwards_ && !is_between_forwards_)) stop_cutting_forwards_();
        is_between_forwards_ = false;
        const uint64_t behind = next_op > entry ? next_op - entry : 0;
        if (behind > pos_) return;
        const uint64_t mark = entry >= next_op ? pos_ + (entry - next_op) : pos_ - behind;
        MarkTrack& track = track_of_(kind);
        if (track.count() != 0 && mark <= track.at_age(0)) return;
        track.add(mark);
        const BoundarySource source = source_of_(kind);
        if (source > source_ && is_live_(track)) {
            source_ = source;
            drop_period_();
            next_boundary_ = kNoBoundary;
        }
        if (source != source_ || mark + K <= pos_ || cuts_forwards_) return;
        if (next_boundary_ == kNoBoundary) next_boundary_ = mark;
    }

    // Notes a gap before the next op: the recording refused an op there, and the
    // stream does not hold it.  No iteration can reach over the gap, because two
    // iterations that miss the same ops are equal, and a region of one of them would
    // miss those ops too.  So the history starts again at the next op.
    //
    // The refused op can also be the first one after a mark at the next op.  A boundary
    // needs two equal iterations in the history, and it reports the second one, so the
    // iteration at the start of the history is never the reported one.  The exit of a
    // forward tells whether that forward is whole.
    //
    // A gap is no fact of the program.  It breaks no period, and the marks and the
    // refuted periods stay.  The caller gives the exits at the point of the gap first,
    // because a forward that ended there holds its ops in the history.
    //
    // Complexity: O(1) for each op of the history that goes.  A gap in an accepted
    // period of the search also makes a new window table, in O(the slots of the
    // history), because the history can have grown while the period held.
    CRUCIBLE_COLD void note_gap(::foundation::effects::Alloc alloc) {
        const bool needs_table = period_ != 0 && source_ == BoundarySource::periodicity;
        trim_(pos_);
        drop_period_();
        if (needs_table) rebuild_table_(alloc, history_.capacity() * 2, pos_);
        next_boundary_ = kNoBoundary;
        signature_len.reset_under_quiescence(0u);
        ops_since_boundary.reset_under_quiescence(0u);
        newest_gap_ = pos_;
    }

    // The exit of a forward, after the last op of it and before the next op of
    // the stream.  Reports whether the forward is an iteration: the ops from
    // its entry to the newest op.  Then last_completed_len holds its length,
    // and no op after it belongs to it.
    //
    // The front end marks the entry of the forward first.  The forward is an
    // iteration when it is whole, when the history holds each of its ops, when
    // it has at most MAX_PERIOD ops, and when it equals one of the held forwards
    // of its model.  The stages after the detector size their scratch for an
    // iteration of at most MAX_PERIOD ops.  A longer forward gives no iteration,
    // and no later forward compares with it.  After the exit the program is
    // between two forwards until the next entry.
    //
    // When more than FORWARDS_HELD models take turns, the history no longer
    // holds the last forward of the model, and its fingerprint alone answers.
    // Two different forwards with one fingerprint are almost surely never seen,
    // and they cause no wrong region: the region gets the ops of this forward.
    //
    // Complexity: O(FORWARDS_HELD) fingerprint compares, and a compare of the
    // keys only for a forward whose fingerprint is equal, which is almost
    // surely the equal forward.  So forwards that differ in the last op alone
    // cost FORWARDS_HELD fingerprints, whatever their length is.
    [[nodiscard]] bool end_forward(ForwardEnd end) noexcept {
        if (is_live_(iteration_marks_)) return false;
        const bool has_entry = !is_between_forwards_ && forward_marks_.count() != 0;
        const uint64_t begin = has_entry ? forward_marks_.at_age(0) : pos_;
        if (!cuts_forwards_) {
            cuts_forwards_ = true;
            source_ = BoundarySource::forward_mark;
            next_boundary_ = kNoBoundary;
            drop_period_();
        }
        is_between_forwards_ = true;
        if (!has_entry || !end.is_whole || end.length == 0 || begin + end.length != pos_ || begin < base_
            || end.length > MAX_PERIOD)
            return false;
        const ForwardTrack::Forward ended{.begin = begin, .length = end.length, .model = end.model, .pad = {}};
        const bool is_newest_again = forwards_.exchange_print(
            end.model, ForwardTrack::Print{
                           .fingerprint = history_.fingerprint_of(begin, end.length), .length = end.length, .pad = 0});
        const bool is_repeated = has_real_op_since_(begin) && (is_newest_again || equals_held_forward_(ended));
        forwards_.add(ended);
        trim_(forwards_.at_age(forwards_.count() - 1).begin);
        if (!is_repeated) return false;
        confirmed = true;
        phase_is_unique = true;
        period_ = end.length;
        period_body_sum_ = history_.window_sum(begin, pos_);
        period_root_ = period_;
        period_root_sum_ = period_body_sum_;
        current_period_reported_ = true;
        ++periods_reported_;
        boundary_source_ = BoundarySource::forward_mark;
        last_forward_ = ForwardOwner{.model = end.model, .is_forward = true, .use = end.use};
        last_completed_len = end.length;
        ops_since_boundary.reset_under_quiescence(0u);
        boundaries_detected.bump();
        return true;
    }

    // True from the exit of a forward to the next entry, while the exits cut
    // the iterations.  The ops of that time are part of no iteration, so the
    // caller gives none of them to check().
    [[nodiscard]] bool is_between_forwards() const noexcept { return is_between_forwards_; }

    // The owner of the last forward that end_forward reported as an iteration.
    // The answer stays after later marks, because the caller can give the marks
    // at one point of the stream in one walk, and ask after them.
    [[nodiscard]] ForwardOwner last_forward() const noexcept {
        CRUCIBLE_PRE(last_forward_.is_forward);
        return last_forward_;
    }

    // The source of the newest boundary that check() reported.
    [[nodiscard]] BoundarySource boundary_source() const noexcept { return boundary_source_; }

    // The source whose boundaries the detector takes now.
    [[nodiscard]] BoundarySource source() const noexcept { return source_; }

    // The oldest op that a future report of a boundary can put in its
    // iteration, as an absolute index of check().
    //
    // While the detector searches, a square of P ops that a later op
    // completes ends at a window start s after the newest window start, and
    // its history starts at s - 2P, at or after base_.  Its iteration then
    // starts at s - P, at or after (s + base_) / 2.  While a period holds,
    // the next iteration starts at next_boundary_ - period_.  The period can
    // still break and give the search back the same history, so the result
    // is the smaller of the two.  A boundary at a later mark claims the
    // iteration from an earlier held mark of its kind, so each held mark of
    // the history bounds the result too.  A change to the rule that accepts a
    // period must change this function too.  O(MARKS_HELD).
    //
    // While the exits cut the iterations, only the forward that runs now can
    // become an iteration, so its entry is the oldest op.  A forward with a gap
    // after its entry (note_gap) can become none.
    //
    // An iteration has at most MAX_PERIOD ops, and its report comes at most K
    // ops after it.  So in each mode the result is at most MAX_HELD_OPS behind
    // the next op, also for a mark that the history still holds.  The history
    // gives no such bound: it holds HISTORY_MAX_CAPACITY ops before it forgets
    // the first one.
    [[nodiscard]] uint64_t oldest_claimable() const noexcept {
        const uint64_t oldest_in_reach = pos_ > MAX_HELD_OPS ? pos_ - MAX_HELD_OPS : 0;
        if (cuts_forwards_) {
            if (is_between_forwards_ || forward_marks_.count() == 0 || forward_marks_.at_age(0) < newest_gap_)
                return pos_;
            return ::fixy::max(forward_marks_.at_age(0), oldest_in_reach);
        }
        const uint64_t newest_start = pos_ > K ? pos_ - K : 0;
        uint64_t oldest = newest_start > base_ ? base_ + (newest_start - base_) / 2 : base_;
        if (period_ != 0 && next_boundary_ != kNoBoundary) oldest = ::fixy::min(oldest, next_boundary_ - period_);
        const auto bound_by = [this, &oldest](MarkTrack const& track) noexcept {
            for (uint32_t age = 0; age < track.count(); ++age) {
                const uint64_t mark = track.at_age(age);
                if (mark >= base_) oldest = ::fixy::min(oldest, mark);
            }
        };
        bound_by(forward_marks_);
        bound_by(iteration_marks_);
        return ::fixy::max(oldest, oldest_in_reach);
    }

    // Clears everything, the refuted periods and the facts of the marks
    // included.
    void reset() {
        restart_();
        forward_marks_ = MarkTrack{};
        iteration_marks_ = MarkTrack{};
        cuts_forwards_ = false;
        is_between_forwards_ = false;
        last_forward_ = ForwardOwner{};
        source_ = BoundarySource::periodicity;
        boundary_source_ = BoundarySource::periodicity;
        refuted_count_ = 0;
        refuted_next_ = 0;
        refuted_ = decltype(refuted_){};
        // The writes above state it, so the check is an oracle of the test
        // builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, refuted_count_ == 0u);
    }

    // Starts again from an empty history after the foreground diverged from
    // a published region at the op of divergent_op.
    //
    // The accepted period is refuted first when the region that diverged can
    // only have been cut at that period. The foreground never says which
    // region it replayed, so that holds only when this period is the one
    // period that reported a boundary since the last restart. A period
    // accepted but not yet reported published no region. A period accepted
    // after an earlier one was reported cannot be told apart from it, and the
    // earlier one is usually the region that diverged: the foreground aligns
    // to the first region published. Refuting the wrong one would force a
    // period of two iterations onto a stream that has one.
    //
    // Before it refutes the accepted period, the divergence lifts each
    // refutation of a period of the same root by a divergence at another op,
    // while the lifts of that period are below LIFTS_PER_REFUTATION.  A lift
    // clears each break of the period, the break of a gap too, so the search
    // can accept the period again.
    //
    // A period that broke since the last restart and reported a boundary
    // before it broke published a region, and the divergence is its second
    // strike. That is the layer square a replay diverged from.  Its
    // refutation also keeps divergent_op.
    //
    // A period of a mark is no candidate of a refutation: the mark is a fact
    // of the program, and the square of the next boundary proves the period
    // again.
    void restart_after_divergence(OpKey divergent_op) {
        const bool diverged_at_this_period = source_ == BoundarySource::periodicity && period_ != 0
                                          && current_period_reported_ && periods_reported_ == 1;
        if (diverged_at_this_period && phase_is_unique) {
            lift_refutations_of_root_(divergent_op);
            refute_accepted_by_divergence_(divergent_op);
        }
        for (const RefutedSlot slot : refuted_.indices()) {
            if (slot.raw() >= refuted_count_) break;
            RefutedPeriod refuted = refuted_.at(slot);
            if (refuted.broke_since_restart && refuted.breaks < BREAKS_TO_REFUTE) {
                refuted.breaks = BREAKS_TO_REFUTE;
                refuted.divergent_op = divergent_op;
                refuted.is_refuted_by_divergence = true;
            }
            refuted.broke_since_restart = false;
            refuted_.set(slot, refuted);
        }
        restart_();
    }

    [[nodiscard]] bool is_refuted(uint32_t period, uint64_t body_sum) const noexcept {
        for (const RefutedPeriod& refuted : view_refuted_()) {
            if (refuted.period == period && refuted.body_sum == body_sum) return refuted.breaks >= BREAKS_TO_REFUTE;
        }
        return false;
    }

    // The slots of the ring of the history, zero before the first check().
    [[nodiscard]] uint64_t history_capacity() const noexcept { return history_.capacity(); }

    // True when each ring of the history holds the capacity of the history
    // (HistoryRing).  The tests read it after each growth.
    [[nodiscard]] bool has_one_history_capacity() const noexcept { return history_.has_one_capacity(); }

private:
    // The ring of the history: the key of the op at index p, the prefix
    // fingerprints that end with it, and the link of the window that starts
    // at it, each in the slot of p modulo the capacity.  Each ring is a holder
    // Keyed of foundation/core/Keyed.h, which is empty until its first
    // replace.  The four rings share one state through grow, the one door
    // that gives them storage: it mints the four at one capacity, moves the
    // held ops, and sets the capacity last.  No other door replaces a ring.
    // Before the first growth a read of a ring reads the null page and
    // faults.  The value doors of a holder are at_masked and set_masked of
    // the array, so a read tests nothing.
    class HistoryRing {
    public:
        // The slots of each ring, zero before the first growth.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t capacity() const noexcept {
            return capacity_.match([](::fixy::MaskedCount slots) noexcept -> uint64_t { return slots.raw(); },
                                   [] noexcept -> uint64_t { return 0; });
        }

        // True when each ring holds the capacity of the history.  The tests
        // read it after each growth.
        [[nodiscard]] bool has_one_capacity() const noexcept {
            const uint64_t slots = capacity();
            return keys_.size() == slots && prefix_polys_.size() == slots && prefix_sums_.size() == slots
                && earlier_links_.size() == slots;
        }

        // Moves the ops [from, held_end) into four rings of the capacity
        // slots, and then sets the capacity.  The first growth moves no op.
        // Complexity: O(slots).  The body is out of line, so the path of each
        // op holds no array of this growth.
        CRUCIBLE_COLD void grow(::foundation::effects::Alloc alloc, ::fixy::MaskedCount slots, uint64_t from,
                                uint64_t held_end) {
            ::fixy::MaskedArray<uint64_t> keys = ::fixy::mint_masked_array<uint64_t>(alloc, slots);
            ::fixy::MaskedArray<uint64_t> prefix_polys = ::fixy::mint_masked_array<uint64_t>(alloc, slots);
            ::fixy::MaskedArray<uint64_t> prefix_sums = ::fixy::mint_masked_array<uint64_t>(alloc, slots);
            ::fixy::MaskedArray<uint64_t> earlier_links = ::fixy::mint_masked_array<uint64_t>(alloc, slots);
            for (uint64_t position = from; position < held_end; ++position) {
                keys.set_masked(position, keys_.read_masked(position));
                prefix_polys.set_masked(position, prefix_polys_.read_masked(position));
                prefix_sums.set_masked(position, prefix_sums_.read_masked(position));
                earlier_links.set_masked(position, earlier_links_.read_masked(position));
            }
            keys_.replace(std::move(keys));
            prefix_polys_.replace(std::move(prefix_polys));
            prefix_sums_.replace(std::move(prefix_sums));
            earlier_links_.replace(std::move(earlier_links));
            capacity_ = ::fixy::some(slots);
        }

        // The link of the window that starts at position: the start of the
        // newest earlier window of its fingerprint plus one, or zero.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t earlier_link(uint64_t position) const noexcept {
            return earlier_links_.read_masked(position);
        }

        // The link of the window that starts at position becomes link.
        CRUCIBLE_INLINE void set_earlier_link(uint64_t position, uint64_t link) noexcept {
            earlier_links_.write_masked(position, link);
        }

        // The fingerprint of the keys before index, for an index from base_
        // up to pos_.  The search reads four of them for each candidate, so
        // each read is in line in each unit.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t prefix_poly_before(uint64_t index) const noexcept {
            return index == 0 ? 0 : prefix_polys_.read_masked(index - 1);
        }

        [[nodiscard]] CRUCIBLE_INLINE uint64_t prefix_sum_before(uint64_t index) const noexcept {
            return index == 0 ? 0 : prefix_sums_.read_masked(index - 1);
        }

        // The search reads the fingerprint of the window of each new op, so
        // the read is in line in each unit, as the exchange of the table is.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t window_fingerprint(uint64_t start) const noexcept {
            return prefix_poly_before(start + K) - prefix_poly_before(start) * power_of_base_(K);
        }

        // The fingerprint of the keys [begin, begin+length), which does not
        // depend on their place in the history.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t fingerprint_of(uint64_t begin, uint64_t length) const noexcept {
            return prefix_poly_before(begin + length) - prefix_poly_before(begin) * power_of_base_(length);
        }

        [[nodiscard]] uint64_t window_sum(uint64_t begin, uint64_t end) const noexcept {
            return prefix_sum_before(end) - prefix_sum_before(begin);
        }

        // True when keys [left, left+length) equal keys [right,
        // right+length).  The fingerprints reject almost every unequal pair
        // in O(1).  The key compare makes the answer exact, and it runs
        // O(length) only on a pair that is almost surely equal.
        [[nodiscard]] CRUCIBLE_INLINE bool windows_equal(uint64_t left, uint64_t right,
                                                         uint64_t length) const noexcept {
            const uint64_t power = power_of_base_(length);
            const uint64_t left_poly = prefix_poly_before(left + length) - prefix_poly_before(left) * power;
            const uint64_t right_poly = prefix_poly_before(right + length) - prefix_poly_before(right) * power;
            if (left_poly != right_poly) return false;
            for (uint64_t offset = 0; offset < length; ++offset) {
                if (keys_.read_masked(left + offset) != keys_.read_masked(right + offset)) return false;
            }
            return true;
        }

        // Is [start - 2P, start) two copies of one body of length P?
        [[nodiscard]] CRUCIBLE_INLINE bool is_square(uint64_t start, uint64_t period) const noexcept {
            return windows_equal(start - 2 * period, start - period, period);
        }

        // The length of the shortest word whose power is the body of the
        // square of period that ends at start: the smallest divisor d of the
        // period at which the body repeats with period d.  A primitive body
        // gives the period.
        //
        // Complexity: O(sqrt(P)) for the scan of the divisors of P, one
        // fingerprint compare for each divisor, and a key compare of O(P)
        // only on a match.  The search runs it only for a found square that
        // is not refuted, and accept_ runs it once.  The body is out of line,
        // so the path of each op holds no scan.
        [[nodiscard]] CRUCIBLE_COLD uint32_t root_length(uint64_t start, Period period) const noexcept {
            const uint32_t length = period.value();
            const uint64_t body_begin = start - length;
            // The divisors up to the square root of the length, then the
            // larger divisor of each of them, each scan in increasing order.
            uint32_t divisor = 1;
            for (; divisor * divisor <= length; ++divisor) {
                if (length % divisor == 0 && windows_equal(body_begin, body_begin + divisor, length - divisor))
                    return divisor;
            }
            for (uint32_t cofactor = divisor - 1; cofactor > 1; --cofactor) {
                const uint32_t larger = length / cofactor;
                if (length % cofactor == 0 && larger != cofactor
                    && windows_equal(body_begin, body_begin + larger, length - larger))
                    return larger;
            }
            return length;
        }

        // True when the window at mark occurs in the body [mark - period,
        // mark) only at its start, the copy of the period before it.
        // O(period).
        [[nodiscard]] bool is_window_unique_in_body(uint64_t mark, uint64_t period) const noexcept {
            for (uint64_t start = mark - period + 1; start < mark; ++start) {
                if (windows_equal(start, mark, K)) return false;
            }
            return true;
        }

        // Writes the key of the op at position and its prefix fingerprints,
        // and clears the link of its window.  The ring has room for it.
        CRUCIBLE_INLINE void write_key(uint64_t position, uint64_t key) noexcept {
            const uint64_t poly_before = prefix_poly_before(position);
            const uint64_t sum_before = prefix_sum_before(position);
            keys_.write_masked(position, key);
            prefix_polys_.write_masked(position, poly_before * POLY_BASE + key);
            prefix_sums_.write_masked(position, sum_before + ::foundation::reflect::fmix64(key ^ SUM_SALT));
            earlier_links_.write_masked(position, uint64_t{0});
        }

    private:
        // The brand of the four holders.  The holders take value doors only,
        // so no body of a door reaches a second holder.
        struct RingBrand final {};
        using Ring = ::fixy::Keyed<::fixy::MaskedArray<uint64_t>, RingBrand>;

        Ring keys_{};
        Ring prefix_polys_{};
        Ring prefix_sums_{};
        Ring earlier_links_{};
        // The capacity of each ring, absent before the first growth.
        ::fixy::Option<::fixy::MaskedCount> capacity_{::fixy::none};
    };

    // The window table: open addressing over window fingerprints, at a load
    // of at most one half.  The table holds one slot for each fingerprint of
    // a window of the history.  The windows of the history are at most the
    // slots of the ring, and the table has two slots for each slot of the
    // ring, so its load stays at most one half.  Linear probing.  The slots
    // are a holder Keyed, which is empty until the first search of periods
    // builds the table, and rebuild is the one door that gives it storage.
    // A read of the empty table reads the null page and faults.
    class WindowTable {
    public:
        // The count of the full slots.
        [[nodiscard]] uint64_t used() const noexcept { return used_; }

        // Empty slots of the count slots, in place of the slots of the table.
        // Complexity: one allocation and O(slots).
        void rebuild(::foundation::effects::Alloc alloc, ::fixy::MaskedCount slots) {
            slots_.replace(::fixy::mint_masked_array<IterationWindowSlot, sizeof(IterationWindowSlot)>(alloc, slots));
            used_ = 0;
        }

        // Records start as the newest window of its fingerprint, and returns
        // the slot value that it replaces: the earlier start plus one, or
        // zero.
        [[nodiscard]] CRUCIBLE_INLINE uint64_t exchange(uint64_t fingerprint, uint64_t start) noexcept {
            // The load stays at most one half, so the probe meets an empty
            // slot.  Each probe reads its slot, and the walk stops at an
            // empty slot, which it claims, or at the slot of the fingerprint,
            // which it takes.
            for (uint64_t index = home_slot_(fingerprint);; ++index) {
                const IterationWindowSlot slot = slots_.read_masked(index);
                if (slot.start_plus_one == 0) {
                    slots_.write_masked(index,
                                        IterationWindowSlot{.start_plus_one = start + 1, .fingerprint = fingerprint});
                    ++used_;
                    return 0;
                }
                if (slot.fingerprint == fingerprint) {
                    slots_.write_masked(index,
                                        IterationWindowSlot{.start_plus_one = start + 1, .fingerprint = fingerprint});
                    return slot.start_plus_one;
                }
            }
        }

        // Removes the slot of the fingerprint when start is its newest
        // window.  The slots after it in the probe run move back, so each
        // probe run stays unbroken (Knuth, The Art of Computer Programming,
        // volume 3, 6.4, Algorithm R).
        void remove_newest(uint64_t fingerprint, uint64_t start) noexcept {
            const uint64_t slot_mask = mask_();
            uint64_t hole = home_slot_(fingerprint);
            while (slots_.read_masked(hole).start_plus_one != 0 && slots_.read_masked(hole).fingerprint != fingerprint)
                hole = (hole + 1) & slot_mask;
            if (slots_.read_masked(hole).start_plus_one != start + 1) return;
            uint64_t next = hole;
            while (true) {
                next = (next + 1) & slot_mask;
                if (slots_.read_masked(next).start_plus_one == 0) break;
                // The slot at next can move to the hole when its home is not
                // in the cyclic range (hole, next].
                const uint64_t home = home_slot_(slots_.read_masked(next).fingerprint);
                const bool home_after_hole = ((home - hole - 1) & slot_mask) < ((next - hole) & slot_mask);
                if (home_after_hole) continue;
                const IterationWindowSlot moved = slots_.read_masked(next);
                slots_.write_masked(hole, moved);
                hole = next;
            }
            slots_.write_masked(hole, IterationWindowSlot{});
            --used_;
        }

        // Empties each slot.  A table that the search never built has no
        // slot.  Complexity: O(slots).
        void clear() noexcept {
            slots_.fill(IterationWindowSlot{});
            used_ = 0;
        }

    private:
        [[nodiscard]] uint64_t mask_() const noexcept { return slots_.size() - 1; }

        [[nodiscard]] uint64_t home_slot_(uint64_t fingerprint) const noexcept {
            return ::foundation::reflect::fmix64(fingerprint) & mask_();
        }

        // The brand of the holder of the slots.
        struct SlotBrand final {};

        ::fixy::Keyed<::fixy::MaskedArray<IterationWindowSlot, sizeof(IterationWindowSlot)>, SlotBrand> slots_{};
        uint64_t used_ = 0;
    };

    // The refuted periods are the first refuted_count_ slots of the ring.
    using RefutedSlot = ::fixy::Index<REFUTED_CAPACITY>;
    [[nodiscard]] ::fixy::View<const RefutedPeriod> view_refuted_() const noexcept {
        return refuted_.view().window(0, refuted_count_).expect("at most REFUTED_CAPACITY periods are refuted");
    }

    static constexpr uint64_t POLY_BASE = 0x9E3779B97F4A7C15ULL;
    static constexpr uint64_t SUM_SALT = 0xD6E8FEB86659FD93ULL;

    // POLY_BASE to the power exponent, modulo 2^64.  Complexity: O(log
    // exponent).
    [[nodiscard]] static constexpr uint64_t power_of_base_(uint64_t exponent) noexcept {
        uint64_t result = 1;
        uint64_t factor = POLY_BASE;
        while (exponent != 0) {
            if ((exponent & 1) != 0) result *= factor;
            factor *= factor;
            exponent >>= 1;
        }
        return result;
    }

    [[nodiscard]] static constexpr uint64_t key_of_(SchemaHash schema_hash, ShapeHash shape_hash) noexcept {
        return ::foundation::reflect::fmix64(schema_hash.raw()
                                             ^ ::foundation::reflect::fmix64(shape_hash.raw() + POLY_BASE));
    }

    // True when an op that is not opaque arrived at body_begin or after it.
    // For the body of a square that starts there, that op is in the body or
    // in the window after it, which repeats the start of the body with the
    // same keys, so the body holds an op that is not opaque.  O(1).
    [[nodiscard]] CRUCIBLE_INLINE bool has_real_op_since_(uint64_t body_begin) const noexcept {
        return last_real_op_end_ > body_begin;
    }

    // The ring holds the ops from held_from_() up to pos_.
    [[nodiscard]] CRUCIBLE_INLINE uint64_t held_from_() const noexcept { return base_ == 0 ? 0 : base_ - 1; }

    // True when the ring has a slot for the op at pos_ with no growth and no
    // eviction.  An empty ring has no slot.
    [[nodiscard]] CRUCIBLE_INLINE bool has_room_() const noexcept {
        return pos_ + 1 - held_from_() <= history_.capacity();
    }

    // The path of each op that check() does not take: a growth or an eviction
    // of the ring, a window that is not full yet, and the search.  Out of
    // line, so its registers stay out of the path of check().
    [[nodiscard]] CRUCIBLE_NOINLINE bool check_searching_(::foundation::effects::Alloc alloc, uint64_t key) {
        append_(alloc, key);
        const uint64_t op_index = pos_;
        ++pos_;

        // The bump is in bounds, because the guard admits it only while the
        // length is below K.
        if (signature_len.get() < K) signature_len.bump();
        if (signature_len.get() < K) return false;

        // A source of marks that stopped gives the boundaries to the next
        // live source.  The table of the periodicity search holds no window
        // of the time of the marks, so a switch to that search builds it.
        // The build takes the window of this op, so the op tests nothing more.
        const BoundarySource source = strongest_live_source_();
        if (source != source_) {
            switch_source_(alloc, source);
            if (source_ == BoundarySource::periodicity) return false;
        }
        if (source_ != BoundarySource::periodicity) {
            if (op_index + 1 == next_boundary_ + K) return try_marked_boundary_(alloc);
            return false;
        }

        if (period_ != 0) {
            if (op_index + 1 == next_boundary_ + K) return verify_boundary_(alloc);
            return false;
        }
        const uint64_t start = op_index + 1 - K;
        return search_(start, link_window_(start));
    }

    // Makes room in the ring for the op at pos_.  The ring grows while it is
    // below its largest capacity.  At the largest capacity, the oldest ops
    // leave the history.
    void make_room_(::foundation::effects::Alloc alloc) {
        const uint64_t capacity = history_.capacity();
        if (capacity == 0) {
            grow_history_(alloc, HISTORY_MIN_CAPACITY);
            return;
        }
        if (pos_ + 1 - held_from_() <= capacity) return;
        if (capacity < HISTORY_MAX_CAPACITY) {
            grow_history_(alloc, capacity * 2);
            return;
        }
        // The ring also holds the op before base_, so the first eviction
        // moves base_ from zero to two.
        forget_before_(pos_ + 2 - capacity);
    }

    // Drops the history before new_base.  While the detector searches, it
    // also removes from the table each window that starts there and is the
    // newest of its fingerprint, so the table holds only windows of the
    // history.  Complexity: O(1) for each dropped op.
    void forget_before_(uint64_t new_base) {
        if (is_searching_periods_()) {
            for (uint64_t start = base_; start < new_base; ++start) {
                if (start + K <= pos_) table_.remove_newest(history_.window_fingerprint(start), start);
            }
        }
        base_ = new_base;
    }

    // Moves the held ops into a ring of new_capacity slots (HistoryRing::grow),
    // and builds the window table again for it.  Complexity: O(new_capacity).
    // The body is out of line, so the path of each op holds no array of this
    // growth.
    CRUCIBLE_COLD void grow_history_(::foundation::effects::Alloc alloc, uint64_t new_capacity) {
        history_.grow(alloc,
                      ::fixy::MaskedCount::check(new_capacity).expect("the capacity of the history is a power of two"),
                      held_from_(), pos_);
        // The windows that start before the window of the op at pos_ are
        // complete.  While a period holds, or a source of marks gives the
        // boundaries, the detector does not update the table, and the end of
        // either builds it for the ring of that time.
        if (is_searching_periods_()) rebuild_table_(alloc, new_capacity * 2, pos_ + 1 > K ? pos_ + 1 - K : 0);
    }

    void append_(::foundation::effects::Alloc alloc, uint64_t key) {
        make_room_(alloc);
        write_key_(key);
    }

    // Writes the key of the op at pos_ and its prefix fingerprints into the
    // ring, which has room for it.
    CRUCIBLE_INLINE void write_key_(uint64_t key) noexcept { history_.write_key(pos_, key); }

    // Records the window that starts at start as the newest window with its
    // fingerprint.  Returns the link to the newest earlier window with the
    // same fingerprint: its start plus one, or zero when the history holds
    // none.
    [[nodiscard]] uint64_t link_window_(uint64_t start) {
        const uint64_t earlier_link = table_.exchange(history_.window_fingerprint(start), start);
        history_.set_earlier_link(start, earlier_link);
        return earlier_link;
    }

    // Builds a table of size slots from the windows that start in
    // [base_, end_start), in order, and links each window to the newest
    // earlier window of its fingerprint.  Complexity: O(size).  The body is
    // out of line, so the path of each op holds no array of this rebuild.
    CRUCIBLE_COLD void rebuild_table_(::foundation::effects::Alloc alloc, uint64_t size, uint64_t end_start) {
        table_.rebuild(alloc,
                       ::fixy::MaskedCount::check(size).expect("the window table holds a power of two of slots"));
        for (uint64_t start = base_; start < end_start; ++start) {
            history_.set_earlier_link(start, table_.exchange(history_.window_fingerprint(start), start));
        }
    }

    void restart_() {
        confirmed = false;
        phase_is_unique = false;
        // Each counter runs backwards here, which is exactly what its type
        // refuses on assignment.  One thread owns the detector, so each
        // rewind is under quiescence.
        ops_since_boundary.reset_under_quiescence(0u);
        signature_len.reset_under_quiescence(0u);
        boundaries_detected.reset_under_quiescence(0u);
        last_completed_len = 0;
        period_ = 0;
        period_body_sum_ = 0;
        period_root_ = 0;
        period_root_sum_ = 0;
        periods_reported_ = 0;
        current_period_reported_ = false;
        pos_ = 0;
        // The positions of the marks name the old history.  The source stays:
        // while its marks keep their rate, the search of periods takes no
        // boundary from a stream that its marks cut (strongest_live_source_).
        // The program stays inside a forward or between two forwards, and a
        // forward whose entry is gone gives no iteration.
        forward_marks_.forget_positions();
        iteration_marks_.forget_positions();
        forwards_.clear();
        last_real_op_end_ = 0;
        next_boundary_ = kNoBoundary;
        base_ = 0;
        newest_gap_ = 0;
        // The ring keeps its slots, and the empty history makes each one
        // dead.  The table keeps its slots, and each slot becomes empty.
        table_.clear();
        // The writes above state each counter, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        signature_len.get() == 0u && ops_since_boundary.get() == 0u && boundaries_detected.get() == 0u
                            && !confirmed && last_completed_len == 0u && table_.used() == 0u);
    }

    // The slot of the accepted period in the ring of refuted periods.  A
    // period with no slot gets the next one, with no break, and the ring
    // evicts its oldest entry when it is full.
    [[nodiscard]] RefutedSlot slot_of_accepted_() {
        for (const RefutedSlot slot : refuted_.indices()) {
            if (slot.raw() >= refuted_count_) break;
            const RefutedPeriod refuted = refuted_.at(slot);
            if (refuted.period == period_ && refuted.body_sum == period_body_sum_) return slot;
        }
        const RefutedSlot slot =
            RefutedSlot::check(refuted_next_).expect("the next refuted slot is below REFUTED_CAPACITY");
        refuted_.set(slot, RefutedPeriod{.body_sum = period_body_sum_,
                                         .root_sum = period_root_sum_,
                                         .divergent_op = OpKey{},
                                         .period = period_,
                                         .root = period_root_,
                                         .breaks = 0,
                                         .lifts = 0,
                                         .broke_since_restart = false,
                                         .is_refuted_by_divergence = false,
                                         .pad = {}});
        refuted_next_ = (refuted_next_ + 1) % REFUTED_CAPACITY;
        if (refuted_count_ < REFUTED_CAPACITY) ++refuted_count_;
        return slot;
    }

    // Records one break against the accepted period.  A period that reported
    // a boundary before it broke is marked, so a divergence before the next
    // restart refutes it.
    void break_accepted_() {
        const RefutedSlot slot = slot_of_accepted_();
        RefutedPeriod refuted = refuted_.at(slot);
        refuted.breaks = ::fixy::min(BREAKS_TO_REFUTE, refuted.breaks + 1);
        if (current_period_reported_) refuted.broke_since_restart = true;
        refuted_.set(slot, refuted);
    }

    // Refutes the accepted period, whose region diverged at the op of
    // divergent_op.
    void refute_accepted_by_divergence_(OpKey divergent_op) {
        const RefutedSlot slot = slot_of_accepted_();
        RefutedPeriod refuted = refuted_.at(slot);
        refuted.breaks = BREAKS_TO_REFUTE;
        refuted.divergent_op = divergent_op;
        refuted.is_refuted_by_divergence = true;
        refuted_.set(slot, refuted);
    }

    // Lifts each refutation by a divergence at an op other than divergent_op
    // of a period of the root of the accepted period, while its lifts are
    // below the bound.  The accepted period is not refuted, so its own slot
    // stays as it is.  A slot keeps its count of lifts, and only reset() or
    // the eviction of the slot clears it.
    void lift_refutations_of_root_(OpKey divergent_op) {
        for (const RefutedSlot slot : refuted_.indices()) {
            if (slot.raw() >= refuted_count_) break;
            RefutedPeriod refuted = refuted_.at(slot);
            const bool is_of_this_root = refuted.root == period_root_ && refuted.root_sum == period_root_sum_;
            const bool is_liftable = refuted.is_refuted_by_divergence && refuted.divergent_op != divergent_op
                                  && refuted.lifts < LIFTS_PER_REFUTATION;
            if (!is_of_this_root || !is_liftable) continue;
            refuted.breaks = 0;
            refuted.divergent_op = OpKey{};
            refuted.is_refuted_by_divergence = false;
            ++refuted.lifts;
            refuted_.set(slot, refuted);
        }
    }

    // Tests the earlier windows equal to the window at start, the nearest
    // first, so the candidate periods come in increasing order.
    //
    // The search accepts two multiples of the root of r keys of a body: the
    // smallest one that is K or more, and the next one.  It skips a square
    // of P keys when P - 2r is K or more.  Then the windows at start - (P - r)
    // and start - (P - 2r) equal the window at start, and squares of P - r
    // and P - 2r end at start, so the search tested them first.  It reached P
    // only because they were refuted, or skipped by this rule.
    //
    // A run of equal groups inside one iteration thus gives at most two
    // periods, and the stream then gets its true period.  The next multiple
    // is the fallback for a true period that one divergence refuted: the
    // stream then gets a period of two iterations.  A divergence of the
    // fallback at another op lifts the refutation of the true period
    // (restart_after_divergence), and the stream gets it back.
    [[nodiscard]] CRUCIBLE_INLINE bool search_(uint64_t start, uint64_t earlier_link) {
        uint64_t link = earlier_link;
        for (uint32_t tested = 0; link != 0 && tested < MAX_CANDIDATES; ++tested) {
            const uint64_t earlier = link - 1;
            if (earlier < base_) break;
            const uint64_t period = start - earlier;
            if (start - base_ < 2 * period) break;
            if (period >= K && has_real_op_since_(start - period) && history_.is_square(start, period)) {
                const uint64_t body_sum = history_.window_sum(start - period, start);
                const auto length = static_cast<uint32_t>(period);
                if (!is_refuted(length, body_sum)) {
                    const Period candidate = ::fixy::mint_refined<kPeriodBound>(length);
                    if (period < 2 * history_.root_length(start, candidate) + K) {
                        return accept_(start, candidate, body_sum);
                    }
                }
            }
            link = history_.earlier_link(earlier);
        }
        return false;
    }

    // Accepts a period whose square ends at start, and picks the phase at
    // which iterations begin.
    //
    // The foreground aligns a published region by its first K ops. A phase
    // whose K-op window occurs once per period aligns at one place only. A
    // window that repeats inside the period can align at the wrong copy, so
    // the phase is the window that occurs the fewest times, and the earliest
    // such window on a tie.
    //
    // The windows of the body start in [start - P, start), and the newest op
    // is start + K - 1, so each one is complete.  The stream repeats with
    // period P over the history of the square, so each run of P window starts
    // holds the same windows.  A window whose link stays in the body is a
    // later copy of a window at an earlier phase.  For the first copy, the
    // links back over P window starts count its copies.
    //
    // A body that is a power of a root of r keys holds each window once in
    // each copy of the root, P / r times.  Each copy is the same ops, so the
    // phase is unique when its window occurs once in each copy of the root.
    //
    // The newest forward mark (note_mark) names the phase when its window
    // occurs no more often than the rarest window.  The search runs with a
    // forward mark only when its kind names no phase or stopped.  The
    // stream repeats with period P, so the phase of the mark is its distance
    // from the body modulo P, also for a mark before or after the body.  The
    // front end folds the mark into the key of the op (the guard word of the
    // vessel), so the window of the mark occurs once in each body, and the
    // foreground aligns at one place.  A mark whose window repeats names no
    // phase, and the rule of the rarest window holds.  A mark before the newest
    // gap names none either, because the refused ops are no part of its distance.
    //
    // Complexity: O(P), once per accepted period.  The body is out of line,
    // so the loop of the search holds no loop of the phase.
    [[nodiscard]] CRUCIBLE_COLD bool accept_(uint64_t start, Period period, uint64_t body_sum) {
        const uint64_t length = period.value();
        const uint64_t body_begin = start - length;
        const uint32_t root = history_.root_length(start, period);
        const uint64_t no_phase = length;
        uint64_t marked_phase = no_phase;
        if (forward_marks_.count() != 0 && forward_marks_.at_age(0) >= newest_gap_) {
            const uint64_t entry = forward_marks_.at_age(0);
            marked_phase = entry >= body_begin ? (entry - body_begin) % length
                                               : (length - 1) - ((body_begin - entry - 1) % length);
        }
        uint64_t best_phase = 0;
        uint64_t best_count = ~uint64_t{0};
        uint64_t marked_count = ~uint64_t{0};
        for (uint32_t phase = 0; phase < length; ++phase) {
            const uint64_t window_start = body_begin + phase;
            uint64_t link = history_.earlier_link(window_start);
            if (link != 0 && link - 1 >= body_begin) continue;
            uint64_t copies = 1;
            while (link != 0 && link - 1 + length > window_start) {
                ++copies;
                link = history_.earlier_link(link - 1);
            }
            if (phase == marked_phase) marked_count = copies;
            if (copies < best_count) {
                best_count = copies;
                best_phase = phase;
            }
        }
        if (marked_phase != no_phase && marked_count <= best_count) {
            best_count = marked_count;
            best_phase = marked_phase;
        }

        period_ = period.value();
        period_body_sum_ = body_sum;
        period_root_ = root;
        // Each run of root keys of the body is one copy of a rotation of the
        // root, so each one has the same sum.
        period_root_sum_ = history_.window_sum(start - root, start);
        current_period_reported_ = false;
        phase_is_unique = best_count * root == length;
        confirmed = true;
        next_boundary_ = start + best_phase;
        if (best_phase == 0) return fire_();
        return false;
    }

    // Runs when the op at next_boundary_ + K - 1 arrives.  A boundary of a
    // source of marks is a test at the mark there (try_marked_boundary_).
    [[nodiscard]] bool verify_boundary_(::foundation::effects::Alloc alloc) {
        if (source_ != BoundarySource::periodicity) return try_marked_boundary_(alloc);
        const uint64_t boundary = next_boundary_;
        const bool holds =
            history_.is_square(boundary, period_) && history_.windows_equal(boundary - period_, boundary, K);
        if (holds) return fire_();
        break_accepted_();
        period_ = 0;
        confirmed = false;
        phase_is_unique = false;
        // The search starts again, and the detector did not update the table
        // while the period held.  Each complete window of the history goes
        // into it again.
        rebuild_table_(alloc, history_.capacity() * 2, pos_ + 1 - K);
        return false;
    }

    [[nodiscard]] bool fire_() {
        if (!current_period_reported_) {
            current_period_reported_ = true;
            ++periods_reported_;
        }
        boundary_source_ = source_;
        last_completed_len = period_;
        // The K ops just received belong to the next iteration, so the
        // counter restarts at K.  This is a rewind from an arbitrary larger
        // value, under the quiescence of the one thread that owns the
        // detector.
        ops_since_boundary.reset_under_quiescence(K);
        boundaries_detected.bump();
        const uint64_t boundary = next_boundary_;
        next_boundary_ = boundary + period_;
        trim_(boundary - period_);
        return true;
    }

    // Drops the history before new_base.  The ring keeps the slots, and the
    // fingerprints of the kept ops stay valid, because a window fingerprint
    // only differences two prefixes.  Amortized O(1) per op: a period of P
    // ops drops P ops at each boundary.
    void trim_(uint64_t new_base) {
        if (new_base <= base_) return;
        forget_before_(new_base);
    }

    // The value of next_boundary_ with no boundary ahead: no op index reaches
    // it plus K - 1.
    static constexpr uint64_t kNoBoundary = ~uint64_t{0} - K;

    [[nodiscard]] MarkTrack& track_of_(MarkKind kind) noexcept {
        return kind == MarkKind::iteration_entry ? iteration_marks_ : forward_marks_;
    }
    [[nodiscard]] MarkTrack& track_of_(BoundarySource source) noexcept {
        return source == BoundarySource::iteration_mark ? iteration_marks_ : forward_marks_;
    }

    [[nodiscard]] static constexpr BoundarySource source_of_(MarkKind kind) noexcept {
        return kind == MarkKind::iteration_entry ? BoundarySource::iteration_mark : BoundarySource::forward_mark;
    }

    // True while the periodicity search keeps the window table: no period
    // holds, and no source of marks gives the boundaries.
    [[nodiscard]] bool is_searching_periods_() const noexcept {
        return period_ == 0 && source_ == BoundarySource::periodicity;
    }

    // True while a kind of mark can give boundaries: a mark of it came, no
    // window of its marks repeated in its body, and its newest mark, or the
    // last restart when it has no mark since, is at most twice its widest gap
    // old.  With no gap known the bound is MAX_PERIOD.
    [[nodiscard]] bool is_live_(MarkTrack const& track) const noexcept {
        if (!track.is_seen() || track.names_no_phase()) return false;
        uint64_t since = pos_;
        if (track.count() != 0) since = track.at_age(0) >= pos_ ? 0 : pos_ - track.at_age(0);
        const uint64_t bound = track.widest_gap() == 0 ? uint64_t{MAX_PERIOD} : 2 * track.widest_gap();
        return since <= bound;
    }

    // The exits of the forwards have no gap that ends them: the ops between two
    // forwards are no part of the history, so its length tells nothing.
    [[nodiscard]] BoundarySource strongest_live_source_() const noexcept {
        if (is_live_(iteration_marks_)) return BoundarySource::iteration_mark;
        if (cuts_forwards_ || is_live_(forward_marks_)) return BoundarySource::forward_mark;
        return BoundarySource::periodicity;
    }

    // True when one of the held forwards of the model of ended has the same
    // keys, the newest one first.  O(FORWARDS_HELD) fingerprint compares, and
    // O(length) for the equal one.
    [[nodiscard]] bool equals_held_forward_(ForwardTrack::Forward const& ended) const noexcept {
        for (uint32_t age = 0; age < forwards_.count(); ++age) {
            const ForwardTrack::Forward held = forwards_.at_age(age);
            if (held.begin < base_) return false;
            if (held.model == ended.model && held.length == ended.length
                && history_.windows_equal(held.begin, ended.begin, ended.length))
                return true;
        }
        return false;
    }

    // The exits cut no iteration from here on: a forward had no exit, or an
    // iteration mark came.  The caller held no op between two forwards, so of
    // the marks only the entry of a forward that still runs stays, whose ops
    // the caller holds.
    void stop_cutting_forwards_() noexcept {
        if (!cuts_forwards_) return;
        const bool has_open_forward = !is_between_forwards_ && forward_marks_.count() != 0;
        const uint64_t entry = has_open_forward ? forward_marks_.at_age(0) : 0;
        cuts_forwards_ = false;
        is_between_forwards_ = false;
        forwards_.clear();
        forward_marks_.forget_positions();
        if (has_open_forward) forward_marks_.add(entry);
        drop_period_();
        next_boundary_ = kNoBoundary;
    }

    void drop_period_() noexcept {
        period_ = 0;
        confirmed = false;
        phase_is_unique = false;
    }

    // Gives the boundaries to the source to.  No period of the old source
    // carries over.  The periodicity search builds its table from the
    // history, the window of the newest op included.  A source of marks
    // tests its oldest held mark whose window is not complete next.
    // O(history) for a switch to the search, O(MARKS_HELD) else.
    CRUCIBLE_COLD void switch_source_(::foundation::effects::Alloc alloc, BoundarySource to) {
        source_ = to;
        drop_period_();
        next_boundary_ = kNoBoundary;
        if (to == BoundarySource::periodicity) {
            rebuild_table_(alloc, history_.capacity() * 2, pos_ + 1 > K ? pos_ + 1 - K : 0);
            return;
        }
        next_boundary_ = next_mark_from_(track_of_(to), 0);
    }

    // The oldest held mark of the track at or after the index from, whose
    // window is not complete, or kNoBoundary.  The walk goes from the newest
    // mark to the oldest one.  O(MARKS_HELD).
    [[nodiscard]] uint64_t next_mark_from_(MarkTrack const& track, uint64_t from) const noexcept {
        uint64_t next = kNoBoundary;
        for (uint32_t age = 0; age < track.count(); ++age) {
            const uint64_t mark = track.at_age(age);
            if (mark >= from && mark + K > pos_) next = mark;
        }
        return next;
    }

    // Tests a boundary at the mark of next_boundary_, at the op that ends its
    // window.  Each earlier held mark of the kind, the nearest first, names a
    // period, and the first one whose square ends at the mark and whose body
    // holds an op that is not opaque fires.  A new period needs a window at
    // the mark that occurs once in its body, or the kind names no phase until
    // reset(), and the next source takes the boundaries.  A predicted
    // boundary with no mark there, and a mark with no square, drop the
    // period, and the oldest later mark of the kind whose window is not
    // complete is the next test.  O(MARKS_HELD) fingerprint compares, and
    // O(P) for a new period.
    [[nodiscard]] CRUCIBLE_COLD bool try_marked_boundary_(::foundation::effects::Alloc alloc) {
        MarkTrack& track = track_of_(source_);
        const uint64_t mark = next_boundary_;
        if (track.holds(mark)) {
            for (uint32_t age = 0; age < track.count(); ++age) {
                const uint64_t earlier = track.at_age(age);
                if (earlier >= mark) continue;
                const uint64_t period = mark - earlier;
                if (period > MAX_PERIOD || mark < base_ + 2 * period) break;
                if (period < K || !has_real_op_since_(mark - period) || !history_.is_square(mark, period)) continue;
                if (period != period_ && !history_.is_window_unique_in_body(mark, period)) {
                    track.refuse_phase();
                    switch_source_(alloc, strongest_live_source_());
                    return false;
                }
                if (period != period_) {
                    period_ = ::fixy::narrow<uint32_t>(period).expect("a period is at most MAX_PERIOD");
                    period_body_sum_ = history_.window_sum(mark - period, mark);
                    period_root_ = period_;
                    period_root_sum_ = period_body_sum_;
                    current_period_reported_ = false;
                }
                confirmed = true;
                phase_is_unique = true;
                return fire_();
            }
        }
        drop_period_();
        next_boundary_ = next_mark_from_(track, mark + 1);
        return false;
    }

    // The ring of the history, whose holders are empty before the first
    // check(), and the window table, whose holder is empty until the first
    // search of periods builds it (rebuild_table_).
    HistoryRing history_{};
    WindowTable table_{};
};

}  // namespace crucible
