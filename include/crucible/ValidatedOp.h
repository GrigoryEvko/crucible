#pragma once

// The op that a recording entry point takes: a trace entry that passed the
// trust ladder, and a View of its tensor metadata records.
//
// The entry gives the input count and the output count of the op.  The
// metadata log takes one record for each tensor, the inputs first, and the
// build reads that many records for the op.  A count of records that
// disagrees with the entry makes the build read the records of a different
// op.  Two doors give a ValidatedOp.  mint_validated_op gives no op when the
// two counts disagree.  The source of a recorded op (with_recorded_source and
// with_recorded_op, the doors of a recording kernel) writes the counts of the
// entry and cuts the run of the records from the same counts.  Vigil::record_op, Vigil::dispatch_op and the record door of
// the ring (try_record) take only a ValidatedOp, so no caller gives them a
// count that no door made agree.
//
// No code writes the entry or the records of an op after its mint.  The op
// holds a Ref of a sealed entry, which no code changes.  The records come
// from a source that has no writer for the life of the op: the one writer of
// the run of a frame, which the mint takes by move, or a Sealed list.

#include <crucible/OpRecords.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Sealed.h>
#include <foundation/core/WindowStack.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

// The slots of the record stack of a Vigil (OpRecordStack).  A frame for more records
// does not open, and a sealed list holds no more (OpRecordExtent).  An op with more
// tensors than its frame takes a run of crucible/OpRecords.h.
inline constexpr uint32_t kStackRecords = 128;

// The one validator of an entry from outside the process.  Each door that
// makes an entry from outside values calls it: the C entries and the boxed
// fallback of the vessel (validate_ffi_op), and the trace loader.  So an entry
// that one door admits, each other door admits too.  Each bound names a
// downstream array that the recording pipeline indexes with the field:
//
//   - schema_hash != 0, because 0 is the invalid sentinel and the
//     content hash and the region cache both key on this field
//   - num_inputs at most kMaxOpInputs and num_outputs at most
//     kMaxOpOutputs, so the position of each record fits the port of a
//     StorageSource and of an Edge
//   - num_scalar_args at most 5, the width of Entry::scalar_values.  The
//     trace build refuses a raw entry with a larger count
//     (RunCountMismatch), and the validator refuses the entry first.
//   - each data slot below num_scalar_args, and no bit of the word past the
//     inline slots, because the replay binds the value of each data slot
//     from Entry::scalar_values.
[[nodiscard]] CRUCIBLE_HOT constexpr bool entry_is_well_formed(const TraceRing::Entry& entry) noexcept {
    if (entry.schema_hash.raw() == 0) return false;
    if (entry.num_inputs > kMaxOpInputs) return false;
    if (entry.num_outputs > kMaxOpOutputs) return false;
    for (const ScalarCount stored : ScalarCount::check(entry.num_scalar_args)) {
        for (const DataSlots data : entry.data_slots())
            return data.first(stored) == data;
    }
    return false;
}

// The largest entry of a recording kernel whose records fit capacity slots
// of each kind: capacity inputs, capacity outputs, each inline scalar slot,
// and a schema hash other than zero.  The ceiling door below proves at
// compile time that the ladder admits it.
[[nodiscard]] consteval TraceRing::Entry entry_at_ceiling(uint32_t capacity) {
    TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{1};
    entry.num_inputs = ::fixy::narrow<uint16_t>(capacity).expect("a ceiling of records fits the count of an entry");
    entry.num_outputs = entry.num_inputs;
    entry.num_scalar_args = ::fixy::narrow<uint8_t>(kScalarSlots).expect("the inline slots fit the count of scalars");
    return entry;
}

// A capacity of records whose largest entry the trust ladder admits.
template <uint32_t Capacity>
concept LadderCeiling = entry_is_well_formed(entry_at_ceiling(Capacity));

// The two doors of the trust ladder, the one code that gives an entry the
// tag Validated.
//
//   validate_entry(raw)
//                       the run-time door for an entry from outside the
//                       process: it gives the tag when entry_is_well_formed
//                       admits the entry, and no value otherwise
//   validate_entry_within_ceiling<Capacity>(raw)
//                       the door of a recording kernel, which builds each
//                       field of its entry itself: each count of records is
//                       at most Capacity, and at most the inline scalar
//                       slots hold scalars.  The constraint proves at
//                       compile time that the ladder admits each such entry.
//                       The schema hash is the one field of the entry with no
//                       bound in a type, so the door ends the process when it
//                       is zero
//
// Each door takes the tag of the FFI by value and gives a Ref of the same
// sealed entry.  O(1).
[[nodiscard]] constexpr ::fixy::Option<TraceRing::ValidatedEntry>
validate_entry(TraceRing::FromPytorchEntry raw) noexcept;
template <uint32_t Capacity>
    requires LadderCeiling<Capacity>
[[nodiscard]] constexpr TraceRing::ValidatedEntry
validate_entry_within_ceiling(TraceRing::FromPytorchEntry raw) noexcept;

namespace detail {

// The door of the trust ladder: the one class that writes the key of the
// tag Validated (EntryLadderKey of crucible/TraceRing.h).  Its one member is
// private, and the two doors above are its friends.
class EntryLadderDoor {
    [[nodiscard]] static constexpr TraceRing::ValidatedEntry retag_(TraceRing::FromPytorchEntry raw) noexcept {
        return ::fixy::retag<vessel_trust::Validated>(std::move(raw), EntryLadderKey{});
    }

    friend constexpr ::fixy::Option<TraceRing::ValidatedEntry>
    crucible::validate_entry(TraceRing::FromPytorchEntry raw) noexcept;
    template <uint32_t Capacity>
        requires LadderCeiling<Capacity>
    friend constexpr TraceRing::ValidatedEntry
    crucible::validate_entry_within_ceiling(TraceRing::FromPytorchEntry raw) noexcept;
};

}  // namespace detail

[[nodiscard]] constexpr ::fixy::Option<TraceRing::ValidatedEntry>
validate_entry(TraceRing::FromPytorchEntry raw) noexcept {
    if (!entry_is_well_formed(**raw.value())) return ::fixy::none;
    return ::fixy::Option<TraceRing::ValidatedEntry>::some(detail::EntryLadderDoor::retag_(std::move(raw)));
}

template <uint32_t Capacity>
    requires LadderCeiling<Capacity>
[[nodiscard]] constexpr TraceRing::ValidatedEntry
validate_entry_within_ceiling(TraceRing::FromPytorchEntry raw) noexcept {
    CRUCIBLE_FATAL_INVARIANT((**raw.value()).schema_hash.raw() != 0);
    return detail::EntryLadderDoor::retag_(std::move(raw));
}

// The slots of an OpRecordStack.
using OpRecordSlots = ::foundation::core::WindowStack<TensorMeta, kStackRecords>;

// The slots into which an adapter writes the records of the ops that run on
// the producer thread.  An op can run other ops before its records are
// complete: the boxed fallback of the vessel reads the inputs of an op, runs
// the op, and then reads its outputs, and the op can dispatch other ops.  So
// the slots are a stack.  An adapter opens one frame for each op through a
// frame door of the stack, and the frame holds its slots at the top of the
// stack until the arm of the door returns.  A frame that opens while another
// frame is open starts past the slots of that frame.  So an op never writes a
// record of an op that it runs inside.
//
// Each slot holds a TensorMeta from the construction of the stack on.  The
// thread that holds the producer claim of the Vigil is the one thread that
// reads or writes the stack.
//
// The stack also counts the ops whose record is open (OpNest).  An adapter
// opens one nest for each op that it records, through the nest door of the
// stack or of the Vigil, also for an op that keeps its records on its own
// stack.  The count is the depth of the next op that opens.
class OpRecordStack {
public:
    constexpr OpRecordStack() noexcept = default;

    OpRecordStack(const OpRecordStack&) = delete("each open frame holds a reference to its stack");
    OpRecordStack& operator=(const OpRecordStack&) = delete("each open frame holds a reference to its stack");
    OpRecordStack(OpRecordStack&&) = delete("each open frame holds a reference to its stack");
    OpRecordStack& operator=(OpRecordStack&&) = delete("each open frame holds a reference to its stack");

    // The count of the slots that the open frames hold.
    [[nodiscard]] constexpr uint32_t held() const noexcept { return static_cast<uint32_t>(slots_.held()); }

    // The depth of an op that starts now: the count of the open nests.
    [[nodiscard]] constexpr OpDepth depth() const noexcept { return depth_; }

    // An adapter calls it each time it gives an op of the depth to the Vigil,
    // on each path: a recorded op, a replayed op and an opaque op.  A nest
    // reads the two values to tell if its own op reached the Vigil
    // (OpNest::is_unrecorded).  O(1).
    constexpr void note_given(OpDepth depth) noexcept {
        ++given_;
        last_given_depth_ = depth;
    }

    // The count of the ops that note_given saw, and the depth of the last.
    [[nodiscard]] constexpr uint64_t given() const noexcept { return given_; }
    [[nodiscard]] constexpr OpDepth last_given_depth() const noexcept { return last_given_depth_; }

    // The live tail: the data scalars past the inline slots of the op that
    // the adapter gives to the Vigil next (crucible/ScalarTail.h).  The
    // adapter puts the tail of an op whose entry overflows just before the
    // dispatch of the op, after each op of its nest reached the Vigil, so the
    // tail belongs to that op.  A tail that finds the slot full ends the
    // process in each build: the op before it left its tail, and the pairing
    // of each later tail with its op would slip.  O(1).
    // A tail holds at least one scalar, so the Vigil reads an empty tail as
    // no tail.
    void give_live_tail(ScalarTail const& tail) noexcept {
        CRUCIBLE_PRE(!tail.empty());
        CRUCIBLE_FATAL_INVARIANT(!has_live_tail());
        live_tail_ = tail;
        dispatch_marks_ |= kTailLive;
    }
    // The same with a body that writes the tail into the slot, which holds an earlier tail
    // before.  A body that writes an empty tail gives none.
    template <class Build>
        requires ::foundation::linear::LentNothrowCall<Build&, ScalarTail&>
    void build_live_tail(Build&& build) noexcept {
        CRUCIBLE_FATAL_INVARIANT(!has_live_tail());
        build(live_tail_);
        if (!live_tail_.empty()) dispatch_marks_ |= kTailLive;
    }
    [[nodiscard]] constexpr bool has_live_tail() const noexcept { return (dispatch_marks_ & kTailLive) != 0; }

    // The mark of the watch of the outputs of an iteration
    // (Vigil::start_output_watch).  While it is set, each dispatch keeps the
    // storage of each output.
    constexpr void mark_watched_outputs(bool is_watched) noexcept {
        // The byte holds two marks, so a mask of one of them clears the other.
        if (is_watched)
            dispatch_marks_ |= kOutputsWatched;
        else
            dispatch_marks_ &= kTailLive;
    }
    [[nodiscard]] constexpr bool has_watched_outputs() const noexcept {
        return (dispatch_marks_ & kOutputsWatched) != 0;
    }

    // True when the next dispatch leaves the path of the usual op: a tail is live, or
    // the Vigil watches the outputs.  The two marks share one byte, so the usual op
    // makes one test for both.
    [[nodiscard]] constexpr bool has_dispatch_marks() const noexcept { return dispatch_marks_ != 0; }

    // The live tail in its slot, or an empty tail for an op with none.  A later give writes
    // the slot, so a caller that reaches a give before its last read takes a copy
    // (take_live_tail).  O(1).
    [[nodiscard]] constexpr ScalarTail const& live_tail() const& noexcept {
        return has_live_tail() ? live_tail_ : kNoScalarTail;
    }
    void live_tail() const&& = delete("the tail stands in the stack, and a temporary stack ends before a read");

    // Ends the live tail of an op whose dispatch read it in its slot.  O(1).
    void drop_live_tail() noexcept { dispatch_marks_ &= kOutputsWatched; }

    // Takes the live tail: one copy out of the slot, and the slot is empty
    // after the take, so a second take ends the process in each build.  A divergence and a
    // switch of the mode keep a copy of their own, because their paths reach
    // this stack, and a reference into the slot could see a later give.
    // O(1).
    [[nodiscard]] ScalarTail take_live_tail() noexcept {
        CRUCIBLE_FATAL_INVARIANT(has_live_tail());
        drop_live_tail();
        return live_tail_;
    }
    // The same for an op that can have no tail, which gives an empty tail then.
    [[nodiscard]] ScalarTail take_tail_if_live() noexcept { return has_live_tail() ? take_live_tail() : ScalarTail{}; }

    // Counts the data scalars past the tail of an op, whose values fold into
    // the digest of the op (ScalarArgs<true> of vessel/torch/entry_slots.h).
    // A changed value of such a scalar diverges the replay.  The count
    // saturates.
    void note_folded_data_scalars(uint32_t count) noexcept {
        folded_data_scalars_ = ::fixy::saturating_add(folded_data_scalars_, uint64_t{count});
    }
    [[nodiscard]] constexpr uint64_t folded_data_scalars() const noexcept { return folded_data_scalars_; }

    // The frame doors of the records of one op: the window doors of
    // foundation/core/WindowStack.h over the slots of the stack.
    // with_frame(count, on_open, on_closed) lends on_open the ViewMut of count
    // slots at the top, and the slots go back when on_open returns or raises.
    // When the slots do not fit, on_closed runs.  A frame that opens while
    // on_open runs, also the frame of an op that on_open runs, starts past
    // these slots.  with_frame<Count> lends a ViewMut of the fixed extent
    // Count.  O(1), and the cost of the arm.
    template <class OnOpen, class OnClosed>
    constexpr decltype(auto)
    with_frame(::foundation::core::WindowCount count, OnOpen&& on_open,
               OnClosed&& on_closed) & noexcept(noexcept(slots_.with_window(count, static_cast<OnOpen&&>(on_open),
                                                                            static_cast<OnClosed&&>(on_closed)))) {
        return slots_.with_window(count, static_cast<OnOpen&&>(on_open), static_cast<OnClosed&&>(on_closed));
    }
    template <uint32_t Count, class OnOpen, class OnClosed>
    constexpr decltype(auto) with_frame(OnOpen&& on_open, OnClosed&& on_closed) & noexcept(noexcept(
        slots_.template with_window<Count>(static_cast<OnOpen&&>(on_open), static_cast<OnClosed&&>(on_closed)))) {
        return slots_.template with_window<Count>(static_cast<OnOpen&&>(on_open), static_cast<OnClosed&&>(on_closed));
    }

    // The foreign frame doors: the frame doors above with no check of the
    // result and of the captures of the arms, for an arm that runs PyTorch
    // and gives its result (the foreign doors of WindowStack.h).  Each call
    // stands in an opt-out region of the class ABI, and so do these doors: they
    // give the result of an operator of PyTorch, such as a std::vector of
    // tensors.  O(1), and the cost of the arm.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[foreign-frame-result]: a foreign frame gives the result of an operator of PyTorch")
    template <class OnOpen, class OnClosed>
    constexpr decltype(auto) with_foreign_frame(
        ::foundation::core::WindowCount count, OnOpen&& on_open,
        OnClosed&& on_closed) & noexcept(noexcept(slots_.with_foreign_window(count, static_cast<OnOpen&&>(on_open),
                                                                             static_cast<OnClosed&&>(on_closed)))) {
        return slots_.with_foreign_window(count, static_cast<OnOpen&&>(on_open), static_cast<OnClosed&&>(on_closed));
    }
    template <uint32_t Count, class OnOpen, class OnClosed>
    constexpr decltype(auto) with_foreign_frame(OnOpen&& on_open, OnClosed&& on_closed) & noexcept(
        noexcept(slots_.template with_foreign_window<Count>(static_cast<OnOpen&&>(on_open),
                                                            static_cast<OnClosed&&>(on_closed)))) {
        return slots_.template with_foreign_window<Count>(static_cast<OnOpen&&>(on_open),
                                                          static_cast<OnClosed&&>(on_closed));
    }
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

    // The nest door of the record of one op: body gets the depth of the op,
    // and each op that opens a nest while body runs gets a depth one more.
    // The door closes the nest when body returns or raises, and gives the
    // result of body.  Only a nest door opens a nest (OpNest), and the nest
    // is a local of the door, so the nests of one stack close in the reverse
    // order of their opens.  body gets the depth as a value, so it holds no
    // borrow of the nest.  O(1), and the cost of body.
    template <class Body>
        requires std::is_invocable_v<Body&&, OpDepth>
    decltype(auto) with_nest(Body&& body) &;

    // The runs of the open ops that have more tensors than a frame holds
    // (crucible/OpRecords.h).  Only cold code and the code of a wide op reach them.
    [[nodiscard]] WideRecords& wide_records() & noexcept { return wide_records_; }
    [[nodiscard]] WideRecords const& wide_records() const& noexcept { return wide_records_; }
    void wide_records() && = delete("the runs are a part of the stack, and a temporary stack ends first");

private:
    friend class OpNest;

    // The slots and their top.  A frame door takes its slots through a window
    // door of the window stack, which opens only when its slots fit.
    OpRecordSlots slots_{};
    // The bits of dispatch_marks_: a tail is live (give_live_tail), and the Vigil
    // watches the outputs (mark_watched_outputs).
    static constexpr uint8_t kTailLive = 1;
    static constexpr uint8_t kOutputsWatched = 2;
    // The tail of an op with none (live_tail).
    static constexpr ScalarTail kNoScalarTail{};

    // The live tail and the marks of the dispatch.  The marks follow the
    // tail, so the test of each dispatch (has_dispatch_marks) reads the line
    // of the fields that follow, which note_given writes.
    ScalarTail live_tail_{};
    uint8_t dispatch_marks_ = 0;
    OpDepth depth_{};
    // The depth of the last op that note_given saw.
    OpDepth last_given_depth_{};
    // The count of the ops that note_given saw.  It wraps after 2^64 ops,
    // which a stream of one op in each nanosecond reaches after 584 years.
    uint64_t given_ = 0;
    // The count of note_folded_data_scalars.
    uint64_t folded_data_scalars_ = 0;
    // The last member, so each field that a usual op reads keeps its place.
    WideRecords wide_records_{};
};

// The nest of the record of one op on an OpRecordStack.  The constructor
// takes the depth of the op from the stack, and each op that opens a nest
// before the destructor runs gets a depth one more.  The constructor is
// private: only the nest door of the stack (OpRecordStack::with_nest) and the
// nest of the Vigil (VigilOpNest of crucible/Vigil.h, which the nest door of
// the Vigil opens) make a nest, each as a local of a door.  A nest cannot
// copy or move.  So the nests of one stack close in the reverse order of
// their opens, and the close needs no check of the order.  An unwind of the
// call of a door closes its nest too.  O(1) for each open and each close.
class [[nodiscard]] OpNest {
public:
    ~OpNest() { stack_->depth_ = depth_; }

    OpNest(const OpNest&) = delete("a nest closes at the end of the scope of its op");
    OpNest& operator=(const OpNest&) = delete("a nest closes at the end of the scope of its op");
    OpNest(OpNest&&) = delete("a nest closes at the end of the scope of its op");
    OpNest& operator=(OpNest&&) = delete("a nest closes at the end of the scope of its op");

    // The depth of the op of this nest.
    [[nodiscard]] constexpr OpDepth depth() const noexcept { return depth_; }

    // True when the op of this nest did not reach the Vigil: the op raised, or
    // the adapter refused its record.  The Vigil takes the ops in post-order,
    // so the last op given since the open is the op of this nest when it
    // reached the Vigil.  It is an op of a larger depth when only ops inside
    // the nest reached it, and no op was given when none did.  The adapter
    // then gives the opaque op (kOpaqueOpSchema of TraceRing.h) at the depth of
    // this nest, so the ops inside it do not pass to the next op.  An op given
    // before the open does not count, also when it is deeper.  O(1).
    [[nodiscard]] bool is_unrecorded() const noexcept {
        return stack_->given_ == given_at_open_ || depth_.raw() < stack_->last_given_depth_.raw();
    }

private:
    friend class OpRecordStack;
    friend class VigilOpNest;

    explicit OpNest(OpRecordStack& stack) noexcept
        : stack_{::fixy::erase_brand(::fixy::to(stack))}, depth_{stack.depth_}, given_at_open_{stack.given_} {
        stack.depth_ = depth_.nested();
    }

    ::fixy::Ref<OpRecordStack> stack_;
    OpDepth depth_{};
    uint64_t given_at_open_ = 0;
};

template <class Body>
    requires std::is_invocable_v<Body&&, OpDepth>
decltype(auto) OpRecordStack::with_nest(Body&& body) & {
    const OpNest nest{*this};
    return static_cast<Body&&>(body)(nest.depth());
}

namespace detail {
class ValidatedOpDoor;
}  // namespace detail

// An entry that passed the trust ladder, with a View of its metadata
// records.  The count of the records is the size of the View, and it is the
// input count plus the output count of the entry, two counts of 16 bits.  So
// the op holds at most 131070 records, and it holds them as the run that an
// append of the log takes (MetaRun of crucible/MetaLog.h).  The entry and
// the records live in the caller, each in a source that no code writes while
// the op lives: a sealed entry (TraceRing::SealedEntry), and the sources of
// the doors below.  So an op lives no longer than its sealed entry and the
// frame or the sealed list of its records.  A sealed entry in a slot of a
// holder of laps (foundation/core/LapSealed.h) lives for one lap, and the op
// of such an entry lives only in the body of the lap, where no code ends it.  The op holds a Ref and a View, 24
// bytes, and copies no byte of the entry or of a record.
class ValidatedOp {
public:
    [[nodiscard]] constexpr const TraceRing::Entry& entry() const noexcept { return **entry_; }

    // The records of the op: the inputs, then the outputs.
    [[nodiscard]] constexpr ::fixy::View<const TensorMeta> metas() const noexcept { return metas_.view(); }

    // The records of the inputs of the op: the first num_inputs records.  The
    // door of the op checked that the count of the records is the input count
    // plus the output count of the entry, so the inputs fit the records, and
    // the prefix has no test.  A read of one input through a window of this
    // View is the one compare of the position against the input count.
    [[nodiscard]] constexpr ::fixy::View<const TensorMeta> input_records() const noexcept {
        const std::size_t inputs = entry().num_inputs;
        [[assume(inputs <= metas_.view().size())]];
        return metas_.view().prefix_up_to(inputs);
    }

    // The same records as the run that an append of the log takes.
    [[nodiscard]] constexpr MetaRun records() const noexcept { return metas_; }

private:
    constexpr ValidatedOp(::fixy::Ref<TraceRing::SealedEntry const> entry, MetaRun metas) noexcept
        : entry_{entry}, metas_{metas} {}

    friend class detail::ValidatedOpDoor;

    ::fixy::Ref<TraceRing::SealedEntry const> entry_;
    MetaRun metas_;
};

// The sealed records of an op: a list that no code changes from its
// construction to its end (foundation/core/Sealed.h).  A Sealed does not
// copy, move or take an assignment, so a View of its list names the same
// records until the list ends.
template <std::size_t N>
using SealedRecords = ::fixy::Sealed<::fixy::FixedList<TensorMeta, N>>;

// The extent of a sealed list that the mint takes: at least one slot, and no
// more slots than the record stack.
template <std::size_t N>
concept OpRecordExtent = N > 0 && N <= kStackRecords;

// The four doors to a ValidatedOp.  Each one gives no op when the count of
// the records is not the input count plus the output count of the entry.
// Each one puts the Ref of the sealed entry of the tag into the op.
//
//   mint_validated_op(entry, std::move(records))
//                       the records of the run of a frame.  The mint takes
//                       the ViewMut, the one writer of the run, by move.  So
//                       the name of the caller gives up its run, and no code
//                       writes the records while the frame lends them.  The
//                       op holds a View, so a checked frame refuses an op as
//                       its result (FrameResult of foundation/core/Choice.h)
//   mint_validated_op(entry, sealed)
//                       the records of a sealed list.  The op keeps a View of
//                       the list, so the op must not outlive the list.  The
//                       twin below refuses a temporary list.  The rule
//                       view-escape refuses an op that leaves a function past
//                       a local list or a local entry, as a result or in an
//                       object of the caller
//   mint_validated_op(entry, block)
//                       the records of a wide op, in an OpRecordBlock of
//                       crucible/OpRecords.h.  The op keeps a View of the block,
//                       as of a sealed list
//   mint_validated_op(entry)
//                       an op with no records
//
// A View of records gives no op: other code can hold a writer of the same
// records.  O(1), and no copy of the entry or of a record.
template <::foundation::brand::IsBrand Brand, std::size_t Extent>
[[nodiscard]] constexpr ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, ::fixy::ViewMut<TensorMeta, Brand, Extent>&& records) noexcept;
template <std::size_t N>
    requires OpRecordExtent<N>
[[nodiscard]] constexpr ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, SealedRecords<N> const& records CRUCIBLE_LIFETIMEBOUND) noexcept;
[[nodiscard]] inline ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, OpRecordBlock const& records CRUCIBLE_LIFETIMEBOUND) noexcept;
[[nodiscard]] constexpr ::fixy::Option<ValidatedOp> mint_validated_op(TraceRing::ValidatedEntry entry) noexcept;

// The build of the other fields of the entry of a recorded op: it takes the
// entry, with its two counts already written, and the records of its inputs.
template <class Build>
concept RecordedEntryBuild =
    std::is_nothrow_invocable_v<Build&, TraceRing::Entry&, ::fixy::View<const TensorMeta>>
    && std::is_void_v<std::invoke_result_t<Build&, TraceRing::Entry&, ::fixy::View<const TensorMeta>>>;

// The body of a recorded op: it takes the op for the life of its frame.
template <class Body>
concept RecordedOpBody = std::is_nothrow_invocable_v<Body&&, ValidatedOp const&>;

// The door of the record of one op of a recording kernel.  It takes the
// slots of the records, the one writer of the slots, by move, and the counts
// of the records in them.  It seals the entry in its frame: the counts first,
// then the other fields from build, then the counts again, so the entry
// holds the counts that cut the run of the records.  The ceiling door of the
// trust ladder gives the entry its tag, and the door gives body the op of the
// entry and of its records, with no check of a count.  The op lives in the
// frame of the door, and the door gives the result of body.
//
// The records of a kernel fit Capacity slots: the counts hold at most
// Capacity records in total, which the precondition states and the adds of a
// recording keep.  So the constraint of the ceiling door proves that the
// ladder admits each count of the entry.  O(1), and the cost of build and of
// body.
template <uint32_t Capacity, ::foundation::brand::IsBrand Brand, std::size_t Extent, class Build, class Body>
    requires LadderCeiling<Capacity> && (Extent != ::foundation::core::dynamic_extent) && (Capacity <= Extent)
          && RecordedEntryBuild<std::remove_reference_t<Build> const> && RecordedOpBody<Body>
CRUCIBLE_INLINE decltype(auto) with_recorded_op(::fixy::ViewMut<TensorMeta, Brand, Extent>&& slots,
                                                OpRecordCounts counts, Build&& build, Body&& body) noexcept;

// The records of one recorded op and the build of its entry, which
// with_recorded_source lends to a body (the definition below).
template <uint32_t Capacity, class Build>
class RecordedOpSource;

// The records of one recorded op, which its source gives (the definition
// below).
template <uint32_t Capacity>
class RecordedOpRecords;

// The body of with_recorded_source: it takes the source of the op for the
// life of its frame, and its result borrows only from calls, so no View of the
// records leaves the frame.
template <class Body, uint32_t Capacity, class Build>
concept RecordedSourceBody = std::is_nothrow_invocable_v<Body&&, RecordedOpSource<Capacity, Build> const&>
                          && (std::is_void_v<std::invoke_result_t<Body&&, RecordedOpSource<Capacity, Build> const&>>
                              || ::foundation::core::BorrowsOnlyFromCalls<
                                  std::invoke_result_t<Body&&, RecordedOpSource<Capacity, Build> const&>>);

// The door of the source of one op of a recording kernel.  It takes the slots
// of the records, the one writer of the slots, by move, and the counts of the
// records in them, as with_recorded_op does.  It gives body the source of the
// op: the records, and the build of the entry with the two counts.  The body
// builds the entry where it wants it, such as in a slot of the trace ring,
// and gets the op of that entry from the source.  The source lives in the
// frame of the door, and the door gives the result of body.  O(1), and the
// cost of body.
template <uint32_t Capacity, ::foundation::brand::IsBrand Brand, std::size_t Extent, class Build, class Body>
    requires LadderCeiling<Capacity> && (Extent != ::foundation::core::dynamic_extent) && (Capacity <= Extent)
          && RecordedEntryBuild<Build const> && RecordedSourceBody<Body, Capacity, std::remove_cvref_t<Build>>
CRUCIBLE_INLINE decltype(auto) with_recorded_source(::fixy::ViewMut<TensorMeta, Brand, Extent>&& slots,
                                                    OpRecordCounts counts, Build const& build, Body&& body) noexcept;

namespace detail {

// The key of the private constructor of ValidatedOp.  Its two members are
// private.  The four doors of mint_validated_op are the friends of mint_.
// The return type of a mint names an Option of a ValidatedOp, and that Option
// needs a complete class.  So the class itself cannot name a mint as its
// friend.
class ValidatedOpDoor {
    [[nodiscard]] static constexpr ::fixy::Option<ValidatedOp> mint_(::fixy::Ref<TraceRing::SealedEntry const> entry,
                                                                     ::fixy::View<const TensorMeta> records) noexcept {
        const TraceRing::Entry& fields = **entry;
        const uint64_t expected = uint64_t{fields.num_inputs} + uint64_t{fields.num_outputs};
        if (records.size() != expected) return ::fixy::none;
        // The test above bounds the count by two counts of 16 bits, 131070
        // records, so the compiler folds the check of the run.
        return ::fixy::Option<ValidatedOp>::some(ValidatedOp{
            entry, MetaRun::check(records).expect("two counts of 16 bits hold at most kMostMetaRunRecords records")});
    }

    // The op of an entry whose counts cut the records, for the source of a
    // recorded op, whose build wrote the counts and whose door cut the run
    // from the same counts.
    [[nodiscard]] static constexpr ValidatedOp counted_(::fixy::Ref<TraceRing::SealedEntry const> entry,
                                                        MetaRun records) noexcept {
        return ValidatedOp{entry, records};
    }

    template <uint32_t Capacity, class Build>
    friend class crucible::RecordedOpSource;
    template <uint32_t Capacity>
    friend class crucible::RecordedOpRecords;

    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    friend constexpr ::fixy::Option<ValidatedOp>
    crucible::mint_validated_op(TraceRing::ValidatedEntry entry,
                                ::fixy::ViewMut<TensorMeta, Brand, Extent>&& records) noexcept;
    template <std::size_t N>
        requires OpRecordExtent<N>
    friend constexpr ::fixy::Option<ValidatedOp> crucible::mint_validated_op(TraceRing::ValidatedEntry entry,
                                                                             SealedRecords<N> const& records) noexcept;
    friend ::fixy::Option<ValidatedOp> crucible::mint_validated_op(TraceRing::ValidatedEntry entry,
                                                                   OpRecordBlock const& records) noexcept;
    friend constexpr ::fixy::Option<ValidatedOp> crucible::mint_validated_op(TraceRing::ValidatedEntry entry) noexcept;
};

}  // namespace detail

template <::foundation::brand::IsBrand Brand, std::size_t Extent>
[[nodiscard]] constexpr ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, ::fixy::ViewMut<TensorMeta, Brand, Extent>&& records) noexcept {
    ::fixy::ViewMut<TensorMeta, Brand, Extent> const held{std::move(records)};
    return detail::ValidatedOpDoor::mint_(entry.value(), ::fixy::View<const TensorMeta>{held.view()});
}

template <std::size_t N>
    requires OpRecordExtent<N>
[[nodiscard]] constexpr ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, SealedRecords<N> const& records CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::ValidatedOpDoor::mint_(entry.value(), records->view());
}

[[nodiscard]] inline ::fixy::Option<ValidatedOp>
mint_validated_op(TraceRing::ValidatedEntry entry, OpRecordBlock const& records CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::ValidatedOpDoor::mint_(entry.value(), records.view());
}

[[nodiscard]] constexpr ::fixy::Option<ValidatedOp> mint_validated_op(TraceRing::ValidatedEntry entry) noexcept {
    return detail::ValidatedOpDoor::mint_(entry.value(), ::fixy::View<const TensorMeta>{});
}

template <uint32_t Capacity, ::foundation::brand::IsBrand Brand, std::size_t Extent, class Build, class Body>
    requires LadderCeiling<Capacity> && (Extent != ::foundation::core::dynamic_extent) && (Capacity <= Extent)
          && RecordedEntryBuild<std::remove_reference_t<Build> const> && RecordedOpBody<Body>
CRUCIBLE_INLINE decltype(auto) with_recorded_op(::fixy::ViewMut<TensorMeta, Brand, Extent>&& slots,
                                                OpRecordCounts counts, Build&& build, Body&& body) noexcept {
    return with_recorded_source<Capacity>(std::move(slots), counts, build,
                                          [&body]<class Source>(Source const& source) noexcept -> decltype(auto) {
                                              return source.with_local_op(static_cast<Body&&>(body));
                                          });
}

// The records of one recorded op, which its source gives (op_records).  A
// body of a lap captures them by value, and op_of gives the op of the entry
// of that lap.  The value holds a View of the records of the frame of the
// source, so a body of the source gives none as its result
// (RecordedSourceBody).
template <uint32_t Capacity>
class RecordedOpRecords {
public:
    // The op of an entry in a lap, which the build of the source gave.  The
    // ceiling door of the trust ladder gives the entry its tag, and the mint
    // compares the counts of the entry with the records.  The build wrote
    // those counts just before, so the compare folds.  An entry of another
    // build with other counts ends the process.  The op lives no longer than
    // the body of the lap.
    [[nodiscard]] CRUCIBLE_INLINE ValidatedOp op_of(::foundation::core::LapRef<TraceRing::Entry> entry) const noexcept {
        TraceRing::ValidatedEntry const validated = validate_entry_within_ceiling<Capacity>(mint_ffi_entry(*entry));
        return detail::ValidatedOpDoor::mint_(validated.value(), records_.view())
            .expect("the entry of a source holds the counts that cut its records");
    }

private:
    template <uint32_t C, class Build>
    friend class RecordedOpSource;

    constexpr explicit RecordedOpRecords(MetaRun records) noexcept : records_{records} {}

    MetaRun records_;
};

// The source of one recorded op: the records of its inputs, all its records,
// their two counts, and the build of the other fields of its entry.  Only
// with_recorded_source makes a source, in its frame, and lends it to a body
// by const reference.  A source does not copy and does not move, so no body
// keeps one past the frame.
//
// The entry of a source comes from entry_build, a build of a lap
// (foundation/core/LapSealed.h): it writes the two counts, then the fields of
// build, then the two counts again, so the entry holds the counts that cut the
// run of the records.  op_of gives the op of such an entry in a lap, and
// with_local_op builds the entry in a seal on the stack.
template <uint32_t Capacity, class Build>
class RecordedOpSource {
public:
    RecordedOpSource(RecordedOpSource const&) =
        delete("a source names the records of the frame of its door, so it stays in that frame");
    RecordedOpSource& operator=(RecordedOpSource const&) =
        delete("a source names the records of the frame of its door, so it stays in that frame");

    // The build of the entry of the op, which gives the entry as a prvalue.
    // A door of a lap calls it, so the entry starts in the storage of its
    // slot.  O(1), and the cost of the build of the caller.
    [[nodiscard]] CRUCIBLE_INLINE auto entry_build() const noexcept {
        return [this]() noexcept {
            TraceRing::Entry built{};
            built.num_inputs = counts_.inputs;
            built.num_outputs = counts_.outputs;
            build_(built, inputs_);
            built.num_inputs = counts_.inputs;
            built.num_outputs = counts_.outputs;
            return built;
        };
    }

    // The records of the op, with the door of the op of an entry in a lap.  A
    // body of a lap captures them by value, and not the source, so the body
    // reaches no capture of the build.
    [[nodiscard]] CRUCIBLE_INLINE RecordedOpRecords<Capacity> op_records() const noexcept {
        return RecordedOpRecords<Capacity>{records_};
    }

    // The run of the records of the op, for the reservation of its places in the log.
    [[nodiscard]] CRUCIBLE_INLINE MetaRun record_run() const noexcept { return records_; }

    // Builds the entry in a seal on the stack, and gives body the op of the
    // entry and of the records.  The entry is built in the storage of its
    // seal, so the seal copies no byte.  The door gives the result of body.
    // O(1), and the cost of the build and of body.
    template <class Body>
        requires RecordedOpBody<Body>
    CRUCIBLE_INLINE decltype(auto) with_local_op(Body&& body) const noexcept {
        TraceRing::SealedEntry const entry{::fixy::build_sealed, entry_build()};
        TraceRing::ValidatedEntry const validated = validate_entry_within_ceiling<Capacity>(mint_ffi_entry(entry));
        return static_cast<Body&&>(body)(detail::ValidatedOpDoor::counted_(validated.value(), records_));
    }

private:
    template <uint32_t C, ::foundation::brand::IsBrand Brand, std::size_t Extent, class B, class Body>
        requires LadderCeiling<C> && (Extent != ::foundation::core::dynamic_extent) && (C <= Extent)
              && RecordedEntryBuild<B const> && RecordedSourceBody<Body, C, std::remove_cvref_t<B>>
    friend decltype(auto) crucible::with_recorded_source(::fixy::ViewMut<TensorMeta, Brand, Extent>&& slots,
                                                         OpRecordCounts counts, B const& build, Body&& body) noexcept;

    constexpr RecordedOpSource(::fixy::View<const TensorMeta> inputs, MetaRun records, OpRecordCounts counts,
                               Build const& build) noexcept
        : inputs_{inputs}, records_{records}, counts_{counts}, build_{build} {}

    ::fixy::View<const TensorMeta> inputs_{};
    MetaRun records_;
    OpRecordCounts counts_{};
    uint32_t pad_word_ = 0;
    Build const& build_;
};

template <uint32_t Capacity, ::foundation::brand::IsBrand Brand, std::size_t Extent, class Build, class Body>
    requires LadderCeiling<Capacity> && (Extent != ::foundation::core::dynamic_extent) && (Capacity <= Extent)
          && RecordedEntryBuild<Build const> && RecordedSourceBody<Body, Capacity, std::remove_cvref_t<Build>>
CRUCIBLE_INLINE decltype(auto) with_recorded_source(::fixy::ViewMut<TensorMeta, Brand, Extent>&& slots,
                                                    OpRecordCounts counts, Build const& build, Body&& body) noexcept {
    CRUCIBLE_PRE(counts.total() <= Capacity);
    ::fixy::ViewMut<TensorMeta, Brand, Extent> const held{std::move(slots)};
    ::fixy::View<const TensorMeta, Extent> const all = held.view();
    RecordedOpSource<Capacity, std::remove_cvref_t<Build>> const source{
        all.prefix_up_to(counts.inputs), MetaRun::prefix_of(all, counts.total()), counts, build};
    return static_cast<Body&&>(body)(source);
}

// Records one op through the producer ends of the ring and of its metadata
// log.  The op passed the trust ladder and its door, so the ring and the log
// take an entry and records whose counts agree.  The door flattens, so the
// match and its arms inline, and the record makes no call apart from the copy
// of the records.
//
// The op takes each place before its first write, so it stands in each buffer or
// in none.  A reservation writes nothing, and nothing refuses the op after its two
// reservations.  So the log holds no record of an op that the ring does not hold,
// and the ring holds no op whose records the log refused.  An op with no records
// takes no place of the log, and it gets the index none.
//
// A refusal counts nothing, and the caller can record the same op again when the
// buffer has room.  A caller that goes on without the op calls give_up_op.
[[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_INLINE RecordAnswer
try_record(TraceRing::Producer& ring, MetaLog::Producer& log, const ValidatedOp& op, ScopeHash scope_hash,
           CallsiteHash callsite_hash, OpDepth depth) noexcept CRUCIBLE_NO_THREAD_SAFETY {
    return TraceRing::try_reserve_(ring).match(
        [&](TraceRing::Reservation reserved) noexcept {
            CRUCIBLE_LET_ELSE(places, MetaLog::try_reserve_records(log, op.records()),
                              RecordAnswer{::fixy::err(FullBuffer::log_records)});
            const MetaIndex meta_start = MetaLog::put_records(log, std::move(places));
            TraceRing::commit_(ring, std::move(reserved), op.entry(), meta_start, scope_hash, callsite_hash, depth);
            return RecordAnswer{::fixy::Unit{}};
        },
        [] noexcept { return RecordAnswer{::fixy::err(FullBuffer::trace_ring)}; });
}

// Records one op with its tail (crucible/ScalarTail.h): the entry goes into
// the trace ring, the records into the metadata log, and the tail into the
// tail ring of the log, all three or none.  The background pairs each tail
// with the entry at the ring position that the tail holds, so a tail with no
// entry, or an entry of a tail with no tail, would slip each later pairing.
//
// The op takes its places as try_record does: the slot of the ring, the place of
// the tail, and the places of the records.  Only then comes the first write.  The tail is
// published before the entry, so a stage that sees the entry sees its tail.
// Cold: only an op whose entry overflows takes it.  The door flattens, as
// try_record does, so each arm of a match reads the arguments in registers and
// not through a closure in memory.
[[nodiscard, gnu::cold, gnu::flatten]] CRUCIBLE_NOINLINE inline RecordAnswer
try_record_tailed(TraceRing::Producer& ring, MetaLog::Producer& log, const ValidatedOp& op, ScopeHash scope_hash,
                  CallsiteHash callsite_hash, OpDepth depth, ScalarTail const& tail) noexcept
    CRUCIBLE_NO_THREAD_SAFETY {
    return TraceRing::try_reserve_(ring).match(
        [&](TraceRing::Reservation reserved) noexcept {
            CRUCIBLE_LET_ELSE(place, MetaLog::try_reserve_tail(log), RecordAnswer{::fixy::err(FullBuffer::log_tails)});
            CRUCIBLE_LET_ELSE(places, MetaLog::try_reserve_records(log, op.records()),
                              RecordAnswer{::fixy::err(FullBuffer::log_records)});
            MetaLog::put_tail(log, std::move(place), tail, TracePosition{TraceRing::reserved_position_(reserved)});
            const MetaIndex meta_start = MetaLog::put_records(log, std::move(places));
            TraceRing::commit_(ring, std::move(reserved), op.entry(), meta_start, scope_hash, callsite_hash, depth);
            return RecordAnswer{::fixy::Unit{}};
        },
        [] noexcept { return RecordAnswer{::fixy::err(FullBuffer::trace_ring)}; });
}

// The producer goes on without an op that a full buffer refused.  The buffer counts the
// op, and the ring notes the gap in the stream, so no iteration reaches over it
// (IterationDetector::note_gap).  Cold: only a full buffer reaches it.
CRUCIBLE_COLD inline void give_up_op(TraceRing::Producer& ring, MetaLog::Producer& log, const ValidatedOp& op,
                                     FullBuffer full) noexcept CRUCIBLE_NO_THREAD_SAFETY {
    switch (full) {
        case FullBuffer::trace_ring:
            TraceRing::give_up_op(ring);
            return;
        case FullBuffer::log_records:
            MetaLog::count_refused_op(log, op.records().view().size());
            TraceRing::note_gap(ring);
            return;
        case FullBuffer::log_tails:
            MetaLog::count_refused_tail(log);
            TraceRing::note_gap(ring);
            return;
        case FullBuffer::forward_marks:
        default:
            ::fixy::unreachable();
    }
}

// The refused forms.  A named ViewMut stays the writer of the records with
// its caller, so the caller could write them after the mint.  A temporary
// sealed list ends before the op.  A View has no proof that no code writes
// its records.
template <class Brand, std::size_t Extent>
void mint_validated_op(TraceRing::ValidatedEntry, ::fixy::ViewMut<TensorMeta, Brand, Extent>&) =
    delete("the mint takes the one writer of the records, so no name of the caller writes them after the mint: pass "
           "std::move(records)");
template <class Brand, std::size_t Extent>
void mint_validated_op(TraceRing::ValidatedEntry, ::fixy::ViewMut<TensorMeta, Brand, Extent> const&) =
    delete("a const ViewMut stays the writer of the records with its holder: pass the ViewMut by move");
template <std::size_t N>
void mint_validated_op(TraceRing::ValidatedEntry, SealedRecords<N> const&&) =
    delete("the op keeps a View of the sealed list, and a temporary list ends at the end of the full expression: "
           "seal the records under a name");
void mint_validated_op(TraceRing::ValidatedEntry, OpRecordBlock const&&) = delete(
    "the op keeps a View of the block, and a temporary block ends at the end of the full expression: "
    "give the block a name");
void mint_validated_op(TraceRing::ValidatedEntry, ::fixy::View<const TensorMeta>) = delete(
    "a View has no proof that no code writes its records after the mint: give the ViewMut of a frame by move, "
    "or a Sealed list (SealedRecords)");

}  // namespace crucible
