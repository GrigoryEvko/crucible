// The CPython module _crucible_replay: the hot entries of the replay of a
// region (replay_api.h), called from Python with no ctypes.
//
//   prepare(handle, pinned, bound, asked, args, returned, has_drawn)
//           -> (int, str | None, int, bool, Plan | None)
//       The plan of the replayed region of the Vigil of handle for the
//       parameters and the buffers bound, the tensor arguments args and the
//       tuple returned of the tensors that the last followed forward gave, each
//       one time.  asked holds the tensors that the program holds and that the
//       forward asked for a fact, such as its sizes, and each replay compares
//       these facts.  An object of returned that is no tensor of the class
//       torch.Tensor, or that no op of the armed forward gave, gives OUTPUT.  So
//       does a tensor that requires a gradient, a view of a tensor of bound or
//       of args, a tensor that the forward made under an inference mode of its
//       own, and two tensors that are one value of the region.  has_drawn tells
//       whether that forward changed the state of the default generator of the
//       CPU, and an op that can draw then gives RANDOM.
//       pinned is the pinned Python state of the bound module that a replay
//       skips, the tuple (dicts, globals, types, functions, references,
//       objects, probes, lists).
//       With the outcome DONE, the module watches each dict of the tuple
//       dicts, each dict of the pairs (dict, frozenset of names) of the tuple
//       globals for the names of its set, each type of the tuple types, and
//       each function of the tuple functions.  Each replay also compares the
//       parts references and objects, which no watcher of CPython sees.
//       references is a flat tuple of a name, a holder and an object for each
//       reference: 0, a closure cell and its content, or the number of a field
//       (_OWN_NAMES of replay_pins.py, and the __dict__ of a function after them), a class
//       or a function, and what the field holds, or the descriptor of a slot or of a field
//       of C, an object, and what it holds.  An empty slot has its descriptor there, and a
//       function that nobody asked for its annotations has the number of this field.
//       objects is a flat tuple of an object, its class and its __dict__, or None, for each
//       object.  The class stands in the place of a __dict__ that does not count, as the one
//       of a class, whose names give events.  A replay compares the value
//       of each probe too.  probes holds a pair of a builtin function of CPython and the
//       value of its call for each fact with no event.
//       lists holds pairs of a list or a set and a tuple of its items, and a replay
//       compares each item by identity.  It also holds pairs of an OrderedDict
//       and a tuple of its keys in their order, because move_to_end changes the
//       order with no event.
//       A prepare whose references do not hold any more gives STALE
//       and builds no plan.  The outcome SILENT_TYPE names a type whose changes
//       give no event, with its place in the tuple types as the third item.
//       The second item is the name of the refused op of the outcomes
//       ARGUMENT_KIND, HOST_READ, MUTATES_INPUT, RANDOM, DYNAMIC_SHAPE,
//       HIDDEN_TENSOR and MISSING_KERNEL, and the third one is the index of this op
//       in the region.
//       The fourth item tells whether an op of the plan can draw random numbers.
//       The last one is the plan, an object of the type Plan, or None for an
//       outcome other than DONE.  The plan and its watch end with the object.
//       When the process holds kPlanPlaces plans, the outcome is NO_PLACE.
//   replay(plan, *args) -> Tensor | tuple | int
//       One forward through the plan: the tensor of the value that the
//       followed forward returned, a tuple of the tensors for more than one, in
//       the order of the prepare, or the CRUCIBLE_REPLAY_* outcome that
//       refused the call.  An argument whose class is not torch.Tensor or
//       torch.nn.Parameter itself, that has another of the two classes than at
//       the prepare, that holds an attribute, or that is a pinned object
//       itself, such as a buffer of the module, gives BINDING.  An error of a
//       kernel gives KERNEL_ERROR and drops the plan.  While no follow proved
//       the plan, a call whose input bytes differ from those of the prepare
//       gives UNPROVEN and runs no op.
//   follow(plan, *args) -> Tensor | tuple | int
//       The same forward for a compare with the eager one.  It runs on each
//       input, and input bytes that differ from those of the prepare make the
//       plan a proven one.  The caller drops the plan when the compare fails.
//   input_of(*args) -> int
//       The input of a plain call: a word of the sizes and the element types of
//       the arguments, which is never 0 (fold_argument).  0 tells that no replay
//       can stand for a forward of these arguments on the calling thread.  In a
//       plain call, the class of each argument is torch.Tensor or
//       torch.nn.Parameter itself, no argument holds an attribute that Python
//       code gave it, and no mode, no autocast and no transform changes the
//       ops of the thread (has_plain_dispatch_state).  A verify of another
//       call would trace the Python code of the mode or of the subclass as
//       code of the forward.
//   has_plain_classes(*tensors) -> bool
//       Whether the class of each tensor is torch.Tensor or
//       torch.nn.Parameter itself.
//   same_bytes(left, right) -> bool | None
//       Whether two tensors have one element type, equal sizes and equal bytes.  None for a
//       pair that needs the ops of PyTorch: a subclass, a view with steps, a sparse or a
//       quantized tensor, or one with a negative or a conjugate bit (compare_bytes).
//   runs_unseen(thread) -> bool
//       Whether the calling thread has this number (threading.get_ident), its grad
//       mode is off, and none of its ops reaches the session.  An eager forward then
//       needs no mark.
//   mark_forward(handle, word) -> int
//       Marks the entry (0) of an eager forward of a wrapped module, or its
//       exit with a result (1) or with an error (2), or the end of the wrap of
//       the module (3) (ForwardMark).  The mark
//       stands in the low two bits of word.  The next bit of an entry starts the
//       watch of the forward (OutputWatch), and the next bit of an exit says that
//       nobody reads the ops after it (OpsAfterExit).  The number of the module
//       stands above it.  Gives the handle status: LIVE when the Vigil took the
//       mark, and WRONG_THREAD on another thread than the one of the Vigil.
//   region_of(handle, model) -> int
//       The content hash of the region that the next forward of the module with
//       the number model replays in the Vigil, or 0 when the Vigil records it.
//   scan(handle, model) -> (outcome, name, index, can_draw, None)
//       The first op of this region that a replay refuses, in the form of the result
//       of a prepare, with the outcome DONE when there is none.  It needs no trace of a
//       forward (scan_region_of_model of replay_api.h).
//   keep(handle, pinned) -> Plan | None, holds(plan) -> bool
//       A plan with a pinned state and no op.  It answers no call, and it watches what a
//       walk read, from a try of a plan up to the next one (KeptWalk of
//       crucible_native.py).  holds tells whether the state is still the one of the
//       start.  None stands for a state that changed before, for a type whose changes give
//       no event, and for a process whose places all have a plan.
//   drop(plan) -> None, drop(None) -> None
//       Ends the plan and its watch now.  A later replay of it gives STALE.  The
//       call also drops each plan that another thread ended, whose Vigil belongs
//       to the calling thread, and the bytes that the last armed forward left for
//       its prepare (drop_made_tensors of replay_api.h).  None does this alone.
//   give_back_tags(cls, count) -> None
//       Lowers the count of the version tags that CPython gave to a class.  A session
//       writes torch.Tensor, and it takes no tag of the program with that
//       (give_back_tensor_tags of crucible_native.py).
//   reads_names: bool
//       True when the reader of names works for this version of CPython.
//   read_names(key, known, on_name) -> bool
//       Starts a trace of the calling thread with an integer as its key:
//       on_name(tensor, name) runs for each name that code asks of a tensor and
//       that the frozenset known does not hold (name_reader.h).  False when
//       CPython gives no version tag, and no trace starts then.
//   see_classes() -> bool
//       True when each class of a tensor has the reader of names.  Else each
//       trace that runs missed a name.
//   end_names(key) -> bool
//       Ends the trace with a key.  True when it saw each name, and False for a
//       key with no trace too.
//   end_all_names() -> bool
//       Ends each trace, for the child of a fork.  True when a trace ran.
//   counts() -> dict
//       watched_writes, the events of the watched dicts, stale_calls, the
//       calls that a watched write or a changed reference sent to the eager
//       path, and plans, the places that a plan holds, also one of keep.
//   arm(handle) -> None, disarm(handle) -> None
//       Watch the outputs of the ops of the Vigil of handle across one eager
//       forward (Vigil::start_output_watch), so the prepare after it finds the
//       value that the forward returned.
//   begin_log(log) -> None, listen(object) -> None,
//   listen_to_modules(modules) -> None, end_log(log) -> None
//       A log is a list that gets each event of a watched dict, type or function
//       as a tuple: the object, the key or None for a change of the whole object,
//       the value of the name before the event or NotImplemented for none, the number
//       of the thread that wrote, and the code object that wrote or None.  Each object,
//       key, thread and code stands there one time, and a log holds at most MOST_EVENTS
//       of them.  A try of a plan opens a log and listens to each dict and each type
//       before it reads it, and to the names of each module.  Its log ends after the
//       plan itself watches them.  So a write of any code and of any thread between the
//       first read and the plan has an event, and then the try gives no plan (StateLog
//       of replay_pins.py).  A second log tells the writes of the forward itself: a
//       replay runs no Python of it, so the wrap refuses such an input.
//   MOST_EVENTS: int
//
// The watch: one dict watcher, one type watcher and one function watcher of
// the process, each with one callback.  Each event of a watched dict (a
// write, a delete, a clear, a clone, a free), each change of a watched type
// (the set of a class attribute, a change of the bases) and each change of
// the code, the defaults or the keyword defaults of a watched function makes
// each plan stale that watches the object (WatchRow).  An event of a globals
// dict does it only for a name that the plan reads.  A replay of a stale plan
// gives STALE, and the wrap runs the forward eagerly as the verify of the next
// plan.  The other plans go on, so a write to one model stops no replay of
// another one.  The module holds a strong reference of each watched dict and
// type, so none is freed while a plan holds it.  A submodule removed from
// _modules ends the plan through the write to that dict.
//
// The compare: CPython has no watcher for six changes: a new content of a closure
// cell, a new content of a slot of an object, a new __dict__ of an object or of a
// function, a new class of an object, a new field of an object of C, such as the function
// of a functools.partial, and a new name of a class or of a function.
// Each of them is one reference in the memory of the object, so a replay reads
// it and compares it by identity (holds_references).  The tuples hold a strong
// reference of each expected object, so no other object can take its address
// while the plan holds it.  A change that comes back to the first object
// leaves the plan live, because the forward then reads the first state again.
// One fact has neither an event nor a reference: the cache token of abc, which each
// register() of a class changes.  A plan whose forward reads it has a probe for it
// (gives_other_value).
//
// What a replay does not see: the prepare refuses a forward, or a call
// compares a state, for each fact that this build knows.  These facts have no
// check.  A forward that depends on one of them must not replay.
//
//   A sampled follow (ReplayFollow) finds a wrong result of these, on the
//   calls that it follows:
//   - A state inside an object of torch, of numpy or of the standard library that
//     code can call, apart from its attributes, and the tables of logging,
//     warnings, threading and importlib that only the code of these modules reads.
//   - Another function in the place of getattr or hasattr of the builtins.  The
//     recorder of the names puts its own ones there for a traced forward, so a
//     watch of the two would end the plans of the other models.
//   - A state that a function of C reads inside, beside the flags that the trace
//     and the pins know: the error state and the print options of numpy, the
//     locale of a format, the error handlers of the codecs, the filters of the
//     warnings, and the most digits of an int.
//   - The __array_interface__ of an object that is an operand of a number of
//     numpy.  An operator gives no event of a call.
//   - A kernel that a library of C++ registers for an op of the plan, when the
//     library of the kernel before it leaves the process between the same two calls
//     and the object of the new one gets its address.
//   - Another name of a class or of a function, when the forward takes the text of
//     it, or of an object with no __repr__ of its own.
//   - The __name__ of a property, of a function of torch and of a function of C, and
//     a change inside a name that is an object of a class of str.
//   - A list in a layer of torch that only code of torch reads, when it holds other
//     values than numbers and texts.
//   - The level and each other attribute of a logger, because a log changes no
//     result.
//   - A property after a second call of its __init__.  The interpreter keeps the former getter
//     in the code that asks for it, so such a program has no defined effect.
//   - The error that the caller of the model handles, which the __context__ of an
//     error of the forward gives.
//   - A module of the tree that code of a library copies as a whole, such as
//     copy.copy(self.layer).
//   - The order of the entries of a memo of functools.lru_cache.  A replay makes no
//     hit, so the entry of the forward gets old there.  A full memo gives no plan.
//     But a program that fills a memo and pushes an entry out between two calls can
//     push out another one than with an eager forward.
//
//   - Two writes while a session makes a plan, which a finalizer, a signal handler or
//     another thread can do.  A list, a set, a slot of an object or a closure cell has no
//     event.  When it gets another content before the forward of the prepare and its old
//     one after it, the plan has the numbers of the other content.  A class of a library
//     that the walk of the pins did not know has a watch only from the end of that forward
//     on.  One write inside of that forward is enough for a name of a class or of a function,
//     such as __qualname__, because the pins read it after the forward.  Each other write in
//     that time ends the try (begin_log), apart from one of a library that the library takes
//     back before the end of the forward (StateLog.writes of replay_pins.py).  A callback of C
//     on a weak reference, such as a functools.partial of setattr, has the code that it
//     interrupts.  Two of them inside of code of a library look like such a write.
//
//   No follow finds this, because the bits of the result are equal:
//   - A side effect of the forward, such as print.  Only an eager call has it.
//
//   No watch of CPython tells of this, and a follow finds it only when the result
//   differs:
//   - A write into the memory of an object by ctypes or by code of C, such as one
//     into the co_consts of a code object.
//
//   The prepare refuses a result that requires a gradient, a view of a
//   parameter, of a buffer or of an argument, and a tensor of an inference mode
//   that is not the one of the caller.  The session gives it None in the place of
//   a view that the forward made with grad mode on (is_view_of_other_mode of
//   crucible_native.py).  The follow compares whether the two results require a
//   gradient, whether they are tensors of an inference mode and whether they are
//   views (has_same_kind).
//
// The module assumes the GIL: the counts, the watches and the plans have no
// lock.  A free-threaded interpreter refuses the import.  A refused handle
// raises HandleStatusError with the CRUCIBLE_HANDLE_* status, and an error of
// PyTorch raises RuntimeError with its text.  The free of the module drops
// each plan and each watch, so no reference outlives the interpreter.

#include <Python.h>

#include "dispatch_api.h"
#include "gil_cell.h"
#include "name_reader.h"
#include "places.h"
#include "replay_api.h"
#include "tensor_kind.h"
#include "thp_variable.h"
#include "vessel_api.h"
#include "vigil_handles.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Immortal.h>
#include <foundation/reflect/Mix.h>
#include <fixy/Core.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace crucible::vessel::replay_module {

// Whether a plan can replay, by the events of its watch.
enum class PlanGate : uint8_t {
    // No event changed what the plan reads since its prepare.
    current,
    // The plan ended, or the garbage collector of Python cleared its watch.
    absent,
    // An event changed what the plan reads.
    stale,
};

// The name of a plan: its place, and a number that no other plan of the process
// has.  A place gets a new plan after the end of the old one, and then the name
// of the old one names nothing.
struct PlanName {
    replay::PlanPlace place = ::fixy::index<0>();
    uint64_t number = 0;
};

// A plan that ended and that the library still has, and the handle of its Vigil.
struct WaitingPlan {
    PlanName name{};
    CrucibleHandle handle = 0;
};

// The places of the plans.  Each one holds the number of its plan, the handle
// of the Vigil, and the gate of the plan.  The table also holds the counts of the
// module.  The GIL guards the table, so it holds no atomic.
//
// A plan can end while the library must not drop it: on another thread than the
// one of its Vigil, or while a replay runs on it.  Its place then waits, and it
// takes no other plan before free_waited.
class PlanTable {
public:
    // A free place for a plan of handle, with a name of its own, or none when
    // each place has a plan or waits.  The gate of the plan is open from the
    // start, because an event reaches a plan only through its watch rows.
    // Linear in the places.
    [[nodiscard]] ::fixy::Option<PlanName> open(CrucibleHandle handle) noexcept {
        for (const replay::PlanPlace place : ::fixy::IndexRange<replay::kPlanPlaces>{}) {
            if (places_.at(place).phase != Phase::free) continue;
            ++last_number_;
            places_.set(
                place, Kept{.handle = handle, .number = last_number_, .phase = Phase::open, .gate = PlanGate::current});
            return ::fixy::some(PlanName{.place = place, .number = last_number_});
        }
        return ::fixy::none;
    }

    // True while the plan with the name did not end.
    [[nodiscard]] bool holds(PlanName name) const noexcept {
        Kept const kept = places_.at(name.place);
        return kept.phase == Phase::open && kept.number == name.number;
    }

    // True when the plan with the name did not end and no event changed what it reads.
    [[nodiscard]] bool is_current(PlanName name) const noexcept {
        return holds(name) && places_.at(name.place).gate == PlanGate::current;
    }

    // The Vigil of the plan at a place.
    [[nodiscard]] CrucibleHandle handle_at(replay::PlanPlace place) const noexcept { return places_.at(place).handle; }

    // Ends the plan with the name, and gives true when it did not end yet.  The caller then
    // ends its watch (release_watch), and the place waits for free_waiting_places.
    [[nodiscard]] bool end(PlanName name) noexcept {
        if (!holds(name)) return false;
        set_phase_(name.place, Phase::waits);
        return true;
    }

    // Closes the gate of the plan with the name, and gives true when the plan did not end
    // yet.  The caller then ends its watch (release_watch).  The plan stays, and it can answer
    // no call.
    [[nodiscard]] bool end_watch(PlanName name) noexcept {
        if (!holds(name)) return false;
        set_gate_(name.place, PlanGate::absent);
        return true;
    }

    // Frees a place.
    void free_place(replay::PlanPlace place) noexcept { places_.set(place, Kept{}); }

    // A replay starts on the plan with the name.  A kernel that runs Python code
    // can call the model again, so one replay can stand inside another.
    void start_run(PlanName name) noexcept {
        Kept kept = places_.at(name.place);
        ++kept.runs;
        places_.set(name.place, kept);
    }

    // A replay ends on the plan with the name.  Gives true when the plan ended
    // during the replay.
    [[nodiscard]] bool end_run(PlanName name) noexcept {
        Kept kept = places_.at(name.place);
        --kept.runs;
        places_.set(name.place, kept);
        return !holds(name);
    }

    // The plan at a place that waits and has no running replay, or none.
    [[nodiscard]] ::fixy::Option<WaitingPlan> waiting_at(replay::PlanPlace place) const noexcept {
        Kept const kept = places_.at(place);
        if (kept.phase != Phase::waits || kept.runs != 0) return ::fixy::none;
        return ::fixy::some(
            WaitingPlan{.name = PlanName{.place = place, .number = kept.number}, .handle = kept.handle});
    }

    // Frees the place of a plan that waited, after the library dropped the plan.  The end of
    // that plan can run code of a program, which can free the place first and open a plan of
    // its own there.  That plan has another number, so it stays.
    void free_waited(PlanName name) noexcept {
        Kept const kept = places_.at(name.place);
        if (kept.phase == Phase::waits && kept.number == name.number) free_place(name.place);
    }

    // The count of the places that hold a plan or wait.  Linear in the places.
    [[nodiscard]] uint64_t used_places() const noexcept {
        uint64_t used = 0;
        for (Kept const& kept : places_)
            used += kept.phase == Phase::free ? 0U : 1U;
        return used;
    }

    // An event changed an object that the plan at a place watches.  The plan is
    // stale when the change is one of what it reads.  Gives is_read back.
    [[nodiscard]] bool note_change(replay::PlanPlace place, bool is_read) noexcept {
        if (is_read) set_gate_(place, PlanGate::stale);
        return is_read;
    }

    // Counts an event that made a count of plans stale, when there is one.
    void count_event(std::size_t stale_plans) noexcept { watched_writes_ += stale_plans == 0 ? 0U : 1U; }

    // Keeps the arguments of the class torch.nn.Parameter at the prepare of the plan with the
    // name (parameters_of).
    void keep_parameters(PlanName name, uint32_t parameter_arguments) noexcept {
        Kept kept = places_.at(name.place);
        kept.parameter_arguments = parameter_arguments;
        places_.set(name.place, kept);
    }

    // The arguments of keep_parameters, when the plan with the name can answer a call: it did
    // not end, no event changed what it reads, and holds_references() finds each reference
    // that no watcher sees.  Else none.  A plan that a change made useless counts one stale
    // call.
    template <class HoldsReferences>
    [[nodiscard]] ::fixy::Option<uint32_t> admit(PlanName name, HoldsReferences&& holds_references) {
        Kept const kept = places_.at(name.place);
        if (!holds(name) || kept.gate == PlanGate::absent) return ::fixy::none;
        if (kept.gate == PlanGate::current && holds_references()) return ::fixy::some(kept.parameter_arguments);
        ++stale_calls_;
        return ::fixy::none;
    }

    [[nodiscard]] uint64_t watched_writes() const noexcept { return watched_writes_; }
    [[nodiscard]] uint64_t stale_calls() const noexcept { return stale_calls_; }

private:
    // What a place holds: nothing, a plan, or a plan that ended and that the
    // library still has.
    enum class Phase : uint8_t {
        free,
        open,
        waits,
    };

    // One place.
    struct Kept {
        CrucibleHandle handle = 0;
        uint64_t number = 0;
        Phase phase = Phase::free;
        PlanGate gate = PlanGate::absent;
        ::fixy::FixedArray<uint8_t, 2> pad{};
        uint32_t runs = 0;
        uint32_t parameter_arguments = 0;
        uint32_t pad1 = 0;
    };

    void set_gate_(replay::PlanPlace place, PlanGate gate) noexcept {
        Kept kept = places_.at(place);
        kept.gate = gate;
        places_.set(place, kept);
    }
    void set_phase_(replay::PlanPlace place, Phase phase) noexcept {
        Kept kept = places_.at(place);
        kept.phase = phase;
        places_.set(place, kept);
    }

    uint64_t last_number_ = 0;
    uint64_t watched_writes_ = 0;
    uint64_t stale_calls_ = 0;
    ::fixy::FixedArray<Kept, replay::kPlanPlaces> places_{};
};

// The handle status of the mark of a word of Python: the mark in its low two
// bits (ForwardMark), an option of the mark in the next bit, and the number of
// the module above them.  The option of an entry is the watch of the forward
// (OutputWatch), and the option of an exit is the reader of the ops after it
// (OpsAfterExit).
[[nodiscard]] static uint32_t mark_by_word(GilHeld const& gil, CrucibleHandle handle, uint64_t word) noexcept {
    return ::fixy::enum_from<replay::ForwardMark>(static_cast<uint8_t>(word & 3))
        .match(
            [&gil, handle, word](replay::ForwardMark mark) noexcept {
                const bool has_option = (word & 4) != 0;
                return replay::mark_forward(gil, handle, mark, ::fixy::saturating_narrow<uint8_t>(word >> 3),
                                            has_option ? replay::OpsAfterExit::unread : replay::OpsAfterExit::read,
                                            has_option ? replay::OutputWatch::on : replay::OutputWatch::off);
            },
            [] noexcept { return uint32_t{CRUCIBLE_HANDLE_REFUSED}; });
}

// The watch of the outputs of one Vigil across an armed forward
// (set_output_watch of replay_api.h).
class OutputArm {
public:
    // Starts the watch of the Vigil of handle, and gives the status of the
    // handle.  A status other than LIVE starts no watch.
    //
    // One Vigil has a watch at one time, because the dispatch library keeps one set of the
    // tensors that a forward makes from data.  So a start inside of the forward of another
    // Vigil, on another thread, gives REFUSED.
    [[nodiscard]] uint32_t start(GilHeld const& gil, CrucibleHandle handle) noexcept {
        if (watched_.is_some() && !is_of(handle)) return CRUCIBLE_HANDLE_REFUSED;
        const uint32_t handle_status = replay::set_output_watch(gil, handle, replay::OutputWatch::on);
        if (handle_status == CRUCIBLE_HANDLE_LIVE) watched_ = ::fixy::Option<CrucibleHandle>::some(handle);
        return handle_status;
    }

    // Ends the watch of the Vigil of handle, and leaves the one of another Vigil.
    void end_of(GilHeld const& gil, CrucibleHandle handle) noexcept {
        if (is_of(handle)) end(gil);
    }

    // Ends the watch, when there is one.  A Vigil that ended inside the
    // forward has no watch to end, so the status of its handle says nothing.
    void end(GilHeld const& gil) noexcept {
        for (CrucibleHandle const handle : watched_)
            static_cast<void>(replay::set_output_watch(gil, handle, replay::OutputWatch::off));
        watched_ = ::fixy::none;
    }

private:
    [[nodiscard]] bool is_of(CrucibleHandle handle) const noexcept {
        return watched_.match([handle](CrucibleHandle watched) noexcept { return watched == handle; },
                              [] noexcept { return false; });
    }

    ::fixy::Option<CrucibleHandle> watched_{::fixy::none};
};

// The parts of the pinned state of a plan, in the order of the tuple that a
// prepare takes.
enum class PinnedPart : uint8_t {
    // The dicts that the module watches.
    dicts,
    // Each globals dict with the frozenset of the names that a forward reads.
    globals,
    // The watched types.
    types,
    // The watched functions.
    functions,
    // A flat tuple with three items for each content of a closure cell, for each field of
    // a class or of a function and for each slot or field of C of an object: the number of
    // the field or the descriptor, the holder, and the content or the value.
    references,
    // A flat tuple of an object, its class and its __dict__ for each object, with None for an
    // object that has none, and with the class again when it alone counts.
    objects,
    // Each fact that has no event and no reference to compare, as a pair of a builtin
    // function of CPython and the value of its call with no argument.
    probes,
    // Each list of plain values and each set that a forward can read, as a pair of it and a
    // tuple of its items, and each OrderedDict, as a pair of it and a tuple of its keys.
    lists,
};
inline constexpr std::ptrdiff_t kPinnedParts = 8;
inline constexpr std::ptrdiff_t kReferenceItems = 3;
inline constexpr std::ptrdiff_t kObjectItems = 3;

// The place of a part in the tuple of the pinned state.
[[nodiscard]] constexpr std::ptrdiff_t place_of(PinnedPart part) noexcept { return static_cast<std::ptrdiff_t>(part); }

// One bit for each of count positions, at most 32: holds gives true for the
// position.  Linear in count.
template <class Holds>
[[nodiscard]] constexpr uint32_t mask_of(std::size_t count, Holds&& holds) {
    CRUCIBLE_PRE(count <= 32);
    uint32_t mask = 0;
    for (std::size_t position = 0; position < count; ++position)
        mask |= holds(position) ? uint32_t{1} << position : uint32_t{0};
    return mask;
}

// The status of a run as the wrap reads it.  An error of a kernel is an
// outcome of the replay, and the handle stays live.
[[nodiscard]] constexpr replay::ReplayStatus status_of_run(replay::ReplayStatus status) noexcept {
    if (status.handle_status != CRUCIBLE_HANDLE_FOREIGN_ERROR) return status;
    return replay::ReplayStatus{
        .handle_status = CRUCIBLE_HANDLE_LIVE, .outcome = CRUCIBLE_REPLAY_KERNEL_ERROR, .refused_op = {}};
}

// The status of a prepare that finds a type whose changes give no event, at a
// place of the pinned types.  The caller found the type, so the place is there.
[[nodiscard]] constexpr crucible::vessel::replay::ReplayStatus
silent_type_status(::fixy::Option<std::ptrdiff_t> place) {
    const uint32_t index =
        ::fixy::narrow<uint32_t>(std::move(place).expect("a type with no event")).expect("a place of the pinned types");
    return crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_SILENT_TYPE,
                                                  .refused_op = {.index = index}};
}

// True when holds gives true for each entry of an array.  The walk stops at the
// first false.  Linear in the entries.
template <class Entries, class Holds>
[[nodiscard]] constexpr bool holds_every(Entries const& entries, Holds&& holds) {
    for (auto const& entry : entries) {
        if (!holds(entry)) return false;
    }
    return true;
}

// The entries between the ask for the memory of an entry and its turn (holds_every_ahead).
inline constexpr std::size_t kEntriesAhead = 16;

// True when holds gives true for each place below count.  The walk stops at the first false.
//
// The entries at the places name memory which the kernels of a large model leave in no cache.
// So ask(place) asks the cache for the memory of an entry, kEntriesAhead entries before its
// turn.  Linear in count.
template <class Ask, class Holds>
[[nodiscard]] constexpr bool holds_every_ahead(std::size_t count, Ask&& ask, Holds&& holds) {
    const std::size_t asked = count > kEntriesAhead ? count - kEntriesAhead : 0;
    for (std::size_t place = 0; place < ::fixy::min(asked, kEntriesAhead); ++place)
        ask(place);
    for (std::size_t place = 0; place < asked; ++place) {
        ask(place + kEntriesAhead);
        if (!holds(place)) return false;
    }
    for (std::size_t place = asked; place < count; ++place) {
        if (!holds(place)) return false;
    }
    return true;
}

// The first of count places in a sorted run whose entry is not before a key, or
// count for none.  is_before gives true for the place of an entry before the key.
// Logarithmic in count.
template <class IsBefore>
[[nodiscard]] constexpr std::size_t first_place(std::size_t count, IsBefore&& is_before) {
    std::size_t first = 0;
    while (count != 0) {
        const std::size_t half = count / 2;
        if (is_before(first + half)) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return first;
}

// The count of the places from first on for which counts gives true, up to the
// first place for which is_in_run gives false.  counts runs one time for each
// place of the run.
template <class IsInRun, class Counts>
[[nodiscard]] constexpr std::size_t count_run(std::size_t first, IsInRun&& is_in_run, Counts&& counts) {
    std::size_t count = 0;
    for (std::size_t place = first; is_in_run(place); ++place)
        count += counts(place) ? 1U : 0U;
    return count;
}

// The value at a place among some values, or other for a place outside of them.
// Linear in the values.
template <class Value, class... Values>
[[nodiscard]] constexpr Value value_at(std::ptrdiff_t place, Value other, Values... values) noexcept {
    std::ptrdiff_t next = 0;
    ((other = next++ == place ? values : other), ...);
    return other;
}

// The most events of a log (begin_log).  A log with so many can lack others, so its try gives
// no plan.
inline constexpr std::ptrdiff_t kMostEvents = 64;

// True when a log of count events takes one more: it has room, and is_other gives true for
// the place of each event that it holds.  Linear in the events.
template <class IsOther>
[[nodiscard]] constexpr bool takes_event(std::ptrdiff_t count, IsOther&& is_other) {
    bool is_new = count < kMostEvents;
    for (std::ptrdiff_t place = 0; is_new && place < count; ++place)
        is_new = is_other(place);
    return is_new;
}

// A count after it went down by some, to 0 at least.  A mark can stand in the place of the
// count, and it stays as it is.
[[nodiscard]] constexpr uint16_t lower_count(uint16_t count, uint16_t mark, uint64_t given) noexcept {
    const uint64_t taken = ::fixy::min(uint64_t{count}, given);
    return count == mark ? mark : ::fixy::narrow<uint16_t>(count - taken).expect("a count that goes down");
}

// Body on the place of the first item of each entry of a flat run of size items,
// with step items for each entry.  Linear in the entries.
template <class Body>
constexpr void for_each_entry(std::ptrdiff_t size, std::ptrdiff_t step, Body&& body) {
    for (std::ptrdiff_t place = 0; place < size; place += step)
        body(place);
}

// The word of the arguments of a call after one more tensor: word, folded with
// the sizes and the element type of the tensor.  So two calls with other sizes or
// other element types have two words, but for one chance in 2^63.  A tensor whose
// sizes no noexcept path can read, such as a nested one, folds its kind.  The kind
// stands above the rank and the element type of the others, so the two never give
// one step.  Linear in the rank.
[[nodiscard]] inline uint64_t fold_argument(uint64_t word,
                                            ::fixy::Result<SupportedTensor, TensorKind> const& argument) noexcept {
    const auto fold_kind = [word](TensorKind kind) noexcept {
        return ::foundation::reflect::combine_ids(word, (uint64_t{1} << 32) | ::fixy::bit_cast<uint64_t>(kind));
    };
    return argument.match(
        [word, &fold_kind](SupportedTensor const& tensor) noexcept {
            if (!tensor.is_defined()) return fold_kind(tensor.kind());
            const uint64_t header = (uint64_t{tensor.rank()} << 8) | ::fixy::bit_cast<uint8_t>(tensor.scalar_type());
            uint64_t folded = ::foundation::reflect::combine_ids(word, header);
            for (int64_t const size : tensor.sizes())
                folded = ::foundation::reflect::combine_ids(folded, ::fixy::bit_cast<uint64_t>(size));
            return folded;
        },
        fold_kind);
}

// What a compare of the bytes of two tensors tells (compare_bytes).
enum class SameBytes : uint8_t {
    no,
    yes,
    // The bytes of one of the two do not lie in one run, or they alone are not its values.
    unknown,
};

// True when the bytes of a tensor alone are its values: they lie in one run of memory of the
// host, and no negative and no conjugate bit changes them.
[[nodiscard]] inline bool is_plain_run(SupportedTensor const& tensor) noexcept {
    return tensor.is_defined() && tensor.is_on_host() && tensor.is_contiguous() && !tensor.is_neg()
        && !tensor.is_conj();
}

// True when the storage of a tensor of is_plain_run holds each of its bytes.  A program can
// make a storage shorter than its tensors (UntypedStorage.resize_).
[[nodiscard]] inline bool has_all_bytes(SupportedTensor const& tensor) noexcept {
    const std::size_t held = tensor.storage_nbytes();
    const std::size_t offset =
        tensor.item_bytes()
        * ::fixy::narrow<std::size_t>(tensor.storage_offset()).expect("a storage offset is not negative");
    return tensor.byte_count() == 0 || (offset <= held && tensor.byte_count() <= held - offset);
}

// Compares two tensors by their element type, their sizes and their bytes, so a NaN is equal
// to the same NaN, and 0.0 is not equal to -0.0.  A tensor whose storage no longer holds all
// its bytes is equal to none.  No op runs.  Linear in the bytes up to the first difference.
[[nodiscard]] inline SameBytes compare_runs(SupportedTensor const& left, SupportedTensor const& right) noexcept {
    if (!is_plain_run(left) || !is_plain_run(right)) return SameBytes::unknown;
    const bool is_same = left.scalar_type() == right.scalar_type() && ::fixy::equal(left.sizes(), right.sizes())
                      && has_all_bytes(left) && has_all_bytes(right) && ::fixy::equal(left.bytes(), right.bytes());
    return is_same ? SameBytes::yes : SameBytes::no;
}

// compare_runs for two tensors of any kind.  A kind that no noexcept path can read gives
// unknown.
[[nodiscard]] inline SameBytes compare_bytes(::fixy::Result<SupportedTensor, TensorKind>&& left,
                                             ::fixy::Result<SupportedTensor, TensorKind>&& right) noexcept {
    return static_cast<::fixy::Result<SupportedTensor, TensorKind>&&>(left).match(
        [&right](SupportedTensor one) noexcept {
            return static_cast<::fixy::Result<SupportedTensor, TensorKind>&&>(right).match(
                [&one](SupportedTensor other) noexcept { return compare_runs(one, other); },
                [](TensorKind) noexcept { return SameBytes::unknown; });
        },
        [](TensorKind) noexcept { return SameBytes::unknown; });
}

// The input of a call with this count of arguments, or 0 for a call that is not
// plain.  fold(word, position) folds one argument into the word, and gives false
// for one that is not plain.  The low bit of the input of a plain call is 1, so no
// plain call gives 0.  Linear in the arguments.
template <typename Fold>
[[nodiscard]] inline uint64_t fold_call(std::ptrdiff_t count, Fold&& fold) noexcept {
    uint64_t word = ::fixy::bit_cast<uint64_t>(count);
    const bool has_plain_arguments =
        holds_each(count, [&fold, &word](std::ptrdiff_t position) noexcept { return fold(word, position); });
    return has_plain_arguments && replay::has_plain_dispatch_state() ? word | 1 : 0;
}

// The places of the plans of the process.  The GIL guards them, so each function that opens
// the table takes the proof of the GIL.  The end of a plan can run code of a program, which
// can open the table again.  So each function here closes its frame before it ends one
// (GilCell).
CRUCIBLE_PROCESS_WIDE inline constinit GilCell<PlanTable> plan_table{};

// Drops each plan that ended on another thread than the one of its Vigil.  Each
// prepare, each end of a plan and the end of a session do it, so such a plan holds
// its weights only up to the next one of its session.  Linear in the places.
static void free_waiting_places(GilHeld const& gil) {
    for (const replay::PlanPlace place : ::fixy::IndexRange<replay::kPlanPlaces>{}) {
        const ::fixy::Option<WaitingPlan> waiting =
            plan_table.with(gil, [place](PlanTable const& table) noexcept { return table.waiting_at(place); });
        for (WaitingPlan const& plan : waiting) {
            const uint32_t handle_status = replay::drop_replay(gil, plan.handle, place);
            // The library holds the plan no more.
            if (handle_status == CRUCIBLE_HANDLE_LIVE || handle_status == CRUCIBLE_HANDLE_STALE)
                plan_table.with(gil, [name = plan.name](PlanTable& table) noexcept { table.free_waited(name); });
        }
    }
}

// A place for a plan of handle (PlanTable::open), after the plans that waited.
[[nodiscard]] static ::fixy::Option<PlanName> open_place(GilHeld const& gil, CrucibleHandle handle) {
    free_waiting_places(gil);
    return plan_table.with(gil, [handle](PlanTable& table) noexcept { return table.open(handle); });
}

// True while the plan with the name did not end.
[[nodiscard]] static bool holds_plan(GilHeld const& gil, PlanName name) noexcept {
    return plan_table.with(gil, [name](PlanTable const& table) noexcept { return table.holds(name); });
}

// Ends the plan with the name, when it did not end yet: its watch at once through
// release(gil, place), and the plan of the library now or later (PlanTable).
template <class Release>
static void end_plan(GilHeld const& gil, PlanName name, Release&& release) {
    if (plan_table.with(gil, [name](PlanTable& table) noexcept { return table.end(name); })) release(gil, name.place);
    free_waiting_places(gil);
}

// Ends the plan with the name (end_plan), and drops what the last armed forward left for
// its prepare.
template <class Release>
static void end_plan_and_forward(GilHeld const& gil, PlanName name, Release&& release) {
    end_plan(gil, name, release);
    replay::drop_made_tensors(gil);
}

// Ends the watch of the plan with the name through release(gil, place), when the plan did not
// end yet.
template <class Release>
static void end_watch_of_plan(GilHeld const& gil, PlanName name, Release&& release) {
    if (plan_table.with(gil, [name](PlanTable& table) noexcept { return table.end_watch(name); }))
        release(gil, name.place);
}

// Frees each place, and ends its watch through release(gil, place).
template <class Release>
static void free_every_place(GilHeld const& gil, Release&& release) {
    for (const replay::PlanPlace place : ::fixy::IndexRange<replay::kPlanPlaces>{}) {
        plan_table.with(gil, [place](PlanTable& table) noexcept { table.free_place(place); });
        release(gil, place);
    }
}

// True when the plan with the name did not end and no event changed what it reads.
[[nodiscard]] static bool is_current_plan(GilHeld const& gil, PlanName name) noexcept {
    return plan_table.with(gil, [name](PlanTable const& table) noexcept { return table.is_current(name); });
}

// A replay starts on the plan with the name (PlanTable::start_run).  Gives the Vigil of the plan.
[[nodiscard]] static CrucibleHandle start_run(GilHeld const& gil, PlanName name) noexcept {
    return plan_table.with(gil, [name](PlanTable& table) noexcept {
        table.start_run(name);
        return table.handle_at(name.place);
    });
}

// A replay ends on the plan with the name.  Gives true when the plan ended during the replay.
[[nodiscard]] static bool end_run(GilHeld const& gil, PlanName name) noexcept {
    return plan_table.with(gil, [name](PlanTable& table) noexcept { return table.end_run(name); });
}

// The counts of the watched writes, of the stale calls and of the used places.
struct PlanCounts {
    uint64_t watched_writes = 0;
    uint64_t stale_calls = 0;
    uint64_t used_places = 0;
};

[[nodiscard]] static PlanCounts counts_of_plans(GilHeld const& gil) noexcept {
    return plan_table.with(gil, [](PlanTable const& table) noexcept {
        return PlanCounts{.watched_writes = table.watched_writes(),
                          .stale_calls = table.stale_calls(),
                          .used_places = table.used_places()};
    });
}

// Keeps the arguments of the class torch.nn.Parameter of a plan (PlanTable::keep_parameters).
static void keep_parameters(GilHeld const& gil, PlanName name, uint32_t parameter_arguments) noexcept {
    plan_table.with(gil, [name, parameter_arguments](PlanTable& table) noexcept {
        table.keep_parameters(name, parameter_arguments);
    });
}

// The arguments of keep_parameters, when the plan with the name can answer a call, or none
// (PlanTable::admit).  holds_references() runs inside of the frame of the table.
template <class HoldsReferences>
[[nodiscard]] static ::fixy::Option<uint32_t> admit_plan(GilHeld const& gil, PlanName name,
                                                         HoldsReferences&& holds_references) {
    return plan_table.with(
        gil, [name, &holds_references](PlanTable& table) noexcept { return table.admit(name, holds_references); });
}

// Makes each plan of a run of watch rows stale that reads what an event changed, and counts
// the event when there is one.  The run starts at the row first, and place_at(row) gives the
// place of the plan of a row.  Linear in the rows of the run.
template <class IsInRun, class PlaceAt, class IsRead>
static void note_event(GilHeld const& gil, std::size_t first, IsInRun&& is_in_run, PlaceAt&& place_at,
                       IsRead&& is_read) {
    plan_table.with(gil, [first, &is_in_run, &place_at, &is_read](PlanTable& table) noexcept {
        table.count_event(count_run(first, is_in_run, [&table, &place_at, &is_read](std::size_t row) {
            return table.note_change(place_at(row), is_read(row));
        }));
    });
}

// The ids of the watchers of the dicts, of the types and of the functions, or -1 for none.
struct WatcherIds {
    int dicts = -1;
    int types = -1;
    int functions = -1;
};

// The words of the module that name no object of Python: the ids of its watchers, the count of
// the live module objects, and the arm of an eager forward (arm and disarm).
//
// The words belong to the process, not to one module object: each exec of the module from
// this library, such as a second module_from_spec of its path, gives a new module object over
// the same words.  A watcher is a resource of the interpreter, which gives an interpreter only
// a few ids of each kind, so the first exec registers them and each later exec takes the same
// ids.  The free of the last live module object drops the plans and the watches and clears the
// three watchers.
struct ModuleWords {
    WatcherIds watchers{};
    uint32_t live_modules = 0;
    OutputArm armed_outputs{};
};
CRUCIBLE_PROCESS_WIDE inline constinit GilCell<ModuleWords> module_words{};

[[nodiscard]] static WatcherIds watchers_of_module(GilHeld const& gil) noexcept {
    return module_words.with(gil, [](ModuleWords const& words) noexcept { return words.watchers; });
}

// Gives the module each id that it does not have, in the order of the functions, and true.
// False when a function gives none, and the later ones do not run then.
template <class AddDicts, class AddTypes, class AddFunctions>
[[nodiscard]] static bool add_watchers(GilHeld const& gil, AddDicts&& add_dicts, AddTypes&& add_types,
                                       AddFunctions&& add_functions) {
    WatcherIds ids = watchers_of_module(gil);
    const auto fill = [](int& id, auto&& add) {
        if (id < 0) id = add();
        return id >= 0;
    };
    const bool has_each =
        fill(ids.dicts, add_dicts) && fill(ids.types, add_types) && fill(ids.functions, add_functions);
    module_words.with(gil, [ids](ModuleWords& words) noexcept { words.watchers = ids; });
    return has_each;
}

// Takes each id from the module, and gives it to the function that clears it.
template <class ClearDicts, class ClearTypes, class ClearFunctions>
static void clear_watchers(GilHeld const& gil, ClearDicts&& clear_dicts, ClearTypes&& clear_types,
                           ClearFunctions&& clear_functions) {
    const WatcherIds ids = watchers_of_module(gil);
    module_words.with(gil, [](ModuleWords& words) noexcept { words.watchers = WatcherIds{}; });
    if (ids.dicts >= 0) static_cast<void>(clear_dicts(ids.dicts));
    if (ids.types >= 0) static_cast<void>(clear_types(ids.types));
    if (ids.functions >= 0) static_cast<void>(clear_functions(ids.functions));
}

[[nodiscard]] static bool has_live_module(GilHeld const& gil) noexcept {
    return module_words.with(gil, [](ModuleWords const& words) noexcept { return words.live_modules != 0; });
}

// Counts one more live module object.
static void count_module(GilHeld const& gil) noexcept {
    module_words.with(gil, [](ModuleWords& words) noexcept { ++words.live_modules; });
}

// Counts one live module object less.  Gives true for the last one, and ends the watch of the
// outputs then.
[[nodiscard]] static bool uncount_module(GilHeld const& gil) noexcept {
    return module_words.with(gil, [&gil](ModuleWords& words) noexcept {
        if (words.live_modules == 0) return false;
        --words.live_modules;
        if (words.live_modules != 0) return false;
        words.armed_outputs.end(gil);
        return true;
    });
}

// Starts the watch of the outputs of a Vigil (OutputArm::start).
[[nodiscard]] static uint32_t start_arm(GilHeld const& gil, CrucibleHandle handle) noexcept {
    return module_words.with(
        gil, [&gil, handle](ModuleWords& words) noexcept { return words.armed_outputs.start(gil, handle); });
}

// Ends the watch of the outputs of a Vigil (OutputArm::end_of).
static void end_arm(GilHeld const& gil, CrucibleHandle handle) noexcept {
    module_words.with(gil, [&gil, handle](ModuleWords& words) noexcept { words.armed_outputs.end_of(gil, handle); });
}

}  // namespace crucible::vessel::replay_module

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-module](downcast, stale-borrow): the replay module gives the replay entries to CPython.  A test of the type comes before each cast to the struct of an object, in the same function or at the prepare.  The pinned tuple holds a strong reference of each object of a watch row")

namespace crucible::vessel::replay_module {

// The most tensor arguments of a replayed forward.  A call with more runs
// eagerly with the outcome BINDING.
inline constexpr std::size_t kMaxArgs = 8;

// The bytes of the text of an error of PyTorch that a RuntimeError carries.
inline constexpr uint32_t kErrorTextBytes = 512;

// The place of a reference in the memory of its holder (place_of_reference), with
// the object that it named at the prepare.
struct PinnedReference {
    PyObject* const* place = nullptr;
    PyObject* object = nullptr;
};

// An object with the class and the __dict__ that it had at the prepare, and the place where
// the object keeps its __dict__, or null when the class alone counts.
struct PinnedObject {
    PyObject* object = nullptr;
    PyObject* cls = nullptr;
    PyObject* const* dict_place = nullptr;
    PyObject* dict = nullptr;
};

// The pinned state of a plan: the tuple of its prepare (PinnedPart), or null,
// and the references that each replay compares (holds_references), in two
// arrays.  The tuple is a strong reference, and the arrays borrow the objects
// that it holds.  So the three leave together (release_watch).  The arrays are
// no HeapArray, because its heap door would link a second copy of the allocator
// into this library, and the copy that starts the process-wide root registers
// its own code as the fork hooks of the process, which is the work of the two
// libraries that this one links (cmake/HeapDoor.cmake).
struct PinnedState {
    PyObject* tuple = nullptr;
    std::vector<PinnedReference> references{};
    std::vector<PinnedObject> objects{};
};

// One object that a plan watches: a dict, a type or a function, or a globals
// dict with the names that the plan reads in it.  The names are null for an
// object whose each change makes the plan stale.  The tuple of the pinned state
// of the plan holds the two references.
struct WatchRow {
    PyObject* object = nullptr;
    PyObject* names = nullptr;
    crucible::vessel::replay::PlanPlace place = ::fixy::index<0>();
};

// The objects of Python that the module holds: the exception type of a refused
// handle, the lists of its logs, and what each plan of plan_table watches.  They
// belong to the process, as ModuleWords does.
struct ModuleState {
    PyObject* handle_status_error = nullptr;
    // The open logs (begin_log and end_log), and each dict and each type whose watch can end
    // after the last log (stop_listening).  The first exec makes the two lists of Python, and
    // the process keeps them.
    PyObject* logs = nullptr;
    PyObject* listened = nullptr;
    // The pinned state of the plan at each place, which the first exec of the
    // module fills.  The arrays of a pinned state have a destructor, and a static
    // object with one registers with the C library.  So the states are in an
    // Immortal, and release_watch empties each one.
    ::foundation::core::Immortal<std::array<PinnedState, crucible::vessel::replay::kPlanPlaces>> pins{};
    // The watch rows of all plans, in the order of the address of their objects.  So
    // an event finds the plans of its object with one search, however many plans the
    // process holds.  A loop of a script writes some globals in each iteration, and
    // each of these writes is an event.  The order decides nothing that a caller
    // sees.  The rows are in an Immortal as the pinned states are.
    ::foundation::core::Immortal<std::vector<WatchRow>> rows{};

    // The pinned state of the plan at a place.
    [[nodiscard]] PinnedState& pins_at(crucible::vessel::replay::PlanPlace place) noexcept {
        return (*pins.get())[place.raw()];
    }
};

// The one such state.  The GIL guards it, so each function that opens it takes
// the proof of the GIL.  No body calls anything that can run code of a program, such as
// the end of an object of Python, because that code can end a plan and open the state
// again (GilCell).
CRUCIBLE_PROCESS_WIDE inline constinit crucible::vessel::GilCell<ModuleState> module_state{};

// A field of the state that holds one object of Python, or null.
using ObjectField = PyObject* ModuleState::*;

// The object of a field, a borrow of the reference that the state holds.
[[nodiscard]] static PyObject* read_field(GilHeld const& gil, ObjectField field) noexcept {
    return module_state.with(gil, [field](ModuleState const& state) noexcept { return state.*field; });
}

// Gives a field the reference of an object, or null, and gives the reference before it to the
// caller, who ends it after the frame.
[[nodiscard]] static PyObject* exchange_field(GilHeld const& gil, ObjectField field, PyObject* next) noexcept {
    return module_state.with(gil,
                             [field, next](ModuleState& state) noexcept { return std::exchange(state.*field, next); });
}

// The item at place of a tuple, a borrow of the reference that the tuple holds.
// CPython makes sure that the object is a tuple with that place, and the process
// ends for another one.  This is the one read of a tuple in the module.
[[nodiscard]] static PyObject* item_of(PyObject* tuple, std::ptrdiff_t place) noexcept {
    PyObject* const item = PyTuple_GetItem(tuple, place);
    CRUCIBLE_FATAL_INVARIANT(item != nullptr);
    return item;
}

[[nodiscard]] static bool is_tuple(PyObject* item) noexcept { return PyTuple_Check(item) != 0; }

[[nodiscard]] static bool is_dict(PyObject* item) noexcept { return PyDict_Check(item) != 0; }

[[nodiscard]] static bool is_type(PyObject* item) noexcept { return PyType_Check(item) != 0; }

[[nodiscard]] static bool is_function(PyObject* item) noexcept { return PyFunction_Check(item) != 0; }

[[nodiscard]] static bool is_slot(PyObject* item) noexcept { return Py_IS_TYPE(item, &PyMemberDescr_Type) != 0; }

// The status or the outcome of a call that gives no tensor, as an int of Python.
static PyObject* outcome_object(uint32_t outcome) noexcept { return PyLong_FromUnsignedLong(outcome); }

// The count of the items of a tuple or of a list.
[[nodiscard]] static std::ptrdiff_t count_of(PyObject* items) noexcept { return Py_SIZE(items); }

// The tuple of one part of a pinned state.
[[nodiscard]] static PyObject* part_of(PyObject* pinned, PinnedPart part) noexcept {
    return item_of(pinned, place_of(part));
}

// The place of the first item of the tuple for which is_item holds, or none.
// Linear in the tuple.
template <class IsItem>
[[nodiscard]] static ::fixy::Option<std::ptrdiff_t> place_of_item(PyObject* tuple, IsItem&& is_item) {
    return find_place(count_of(tuple), [&](std::ptrdiff_t place) { return is_item(item_of(tuple, place)); });
}

// True when is_item holds for an item of the tuple.  The walk stops at the
// first such item.  Linear in the tuple.
template <class IsItem>
[[nodiscard]] static bool has_item(PyObject* tuple, IsItem&& is_item) {
    return place_of_item(tuple, is_item).is_some();
}

// Body on each item of the tuple, in order.  Linear in the tuple.
template <class Body>
static void for_each_item(PyObject* tuple, Body&& body) {
    static_cast<void>(has_item(tuple, [&](PyObject* item) {
        body(item);
        return false;
    }));
}

// The objects of CPython that keep a reference with no event for its write.
using CellPointer = PyCellObject*;
using HeapTypePointer = PyHeapTypeObject*;
using SlotPointer = PyMemberDescrObject*;
using BytePointer = char const*;
using ReferencePointer = PyObject* const*;

// The member of an object that a descriptor reads.
[[nodiscard]] static PyMemberDef const& member_of(PyObject* slot) noexcept {
    return *_Py_CAST(SlotPointer, slot)->d_member;
}

// True for a member of a class of C that reads as None while it is null, such as func of
// functools.partial.  A slot of a class of Python reads as an error then.
[[nodiscard]] static bool reads_null_as_none(PyObject* name) noexcept {
    return is_slot(name) && member_of(name).type == _Py_T_OBJECT;
}

// The place where an object keeps a slot, or null for an object of another class.  A slot
// of a class of Python and a member of a class of C with an object are a reference at a
// fixed distance from the start of the object, which is null while the slot is empty.
[[nodiscard]] static PyObject* const* place_of_slot(PyObject* holder, PyObject* slot) noexcept {
    PyMemberDef const& member = member_of(slot);
    const bool has_object = member.type == Py_T_OBJECT_EX || member.type == _Py_T_OBJECT;
    if (!PyObject_TypeCheck(holder, PyDescr_TYPE(slot)) || !has_object || (member.flags & ~Py_READONLY) != 0)
        return nullptr;
    return _Py_CAST(ReferencePointer, _Py_CAST(BytePointer, holder) + member.offset);
}

// The place where a closure cell keeps its content, where an object keeps a slot, or
// where a function or a class of the heap keeps a field, or null for another holder and
// for another number.  name is the descriptor of the slot, or a number, which follows
// _OWN_NAMES of replay_pins.py, and the one after them is the __dict__ of a function.  A
// write replaces the reference there, and CPython gives no event for it.
[[nodiscard]] static PyObject* const* place_of_reference(PyObject* holder, PyObject* name) noexcept {
    if (is_slot(name)) return place_of_slot(holder, name);
    if (PyCell_Check(holder)) return &_Py_CAST(CellPointer, holder)->ob_ref;
    const std::ptrdiff_t field = PyLong_AsLong(name);
    if (is_function(holder)) {
        PyFunctionObject const& function = *_PyFunction_CAST(holder);
        return value_at<PyObject* const*>(field, nullptr, &function.func_name, &function.func_qualname,
                                          &function.func_module, &function.func_doc, &function.func_annotations,
                                          &function.func_dict);
    }
    if (!is_type(holder)) return nullptr;
    PyHeapTypeObject const& type = *_Py_CAST(HeapTypePointer, holder);
    if ((type.ht_type.tp_flags & Py_TPFLAGS_HEAPTYPE) == 0) return nullptr;
    // A write of each other field of a class gives an event.
    return value_at<PyObject* const*>(field, nullptr, &type.ht_name, &type.ht_qualname);
}

// The number of the annotations of a function in _OWN_NAMES of replay_pins.py.
inline constexpr long kAnnotationsField = 4;

// The place of a slot in an object that got a class with no such slot after the read.  No
// read gives a slot this content, apart from one that holds NotImplemented, and then the
// class of the object tells the change (PinnedObject).
inline constinit PyObject* const lost_slot = Py_NotImplemented;

// The reference of a holder with a name (place_of_reference), and the object that a read
// gave.  An empty slot comes with its descriptor as the object, and a function that nobody
// asked for its annotations with the number of this field.  Both are null in the memory.
[[nodiscard]] static PinnedReference reference_of(PyObject* name, PyObject* holder, PyObject* object) {
    PyObject* const* const place = place_of_reference(holder, name);
    if (place == nullptr && is_slot(name)) return {.place = &lost_slot, .object = object};
    const bool can_be_empty = is_slot(name) || (is_function(holder) && PyLong_AsLong(name) == kAnnotationsField);
    const bool is_null = place != nullptr && *place == nullptr && object == Py_None && reads_null_as_none(name);
    return {.place = place, .object = (can_be_empty && object == name) || is_null ? nullptr : object};
}

// The place of the __dict__ of an object that has none.
inline constinit PyObject* const no_dict = Py_None;

// An object with the class and the __dict__ that a read gave.  The class stands in the place
// of the __dict__ when it alone counts, as for a class, whose names give events.  The place
// of a __dict__ in its object stays the same while the class does.
[[nodiscard]] static PinnedObject object_of(PyObject* object, PyObject* cls, PyObject* dict) {
    if (dict == cls) return {.object = object, .cls = cls};
    PyObject* const* const place = _PyObject_GetDictPtr(object);
    return {.object = object, .cls = cls, .dict_place = place == nullptr ? &no_dict : place, .dict = dict};
}

// True when an object stands before another one in a pinned state, by its address.  Each
// compare reads all of them or finds one, so the order decides nothing that a caller sees.
[[nodiscard]] static bool is_object_before(PinnedObject const& left, PinnedObject const& right) noexcept {
    return std::less<PyObject*>{}(left.object, right.object);
}

// The pinned state of the tuple of a prepare (is_pinned_state), which the
// result borrows.  Linear in the references, plus the sort of the objects.
[[nodiscard]] static PinnedState pinned_state_of(PyObject* tuple) {
    PinnedState pinned{.tuple = tuple, .references = {}, .objects = {}};
    PyObject* const references = part_of(tuple, PinnedPart::references);
    PyObject* const objects = part_of(tuple, PinnedPart::objects);
    for_each_entry(count_of(references), kReferenceItems, [&pinned, references](std::ptrdiff_t place) {
        pinned.references.push_back(
            reference_of(item_of(references, place), item_of(references, place + 1), item_of(references, place + 2)));
    });
    for_each_entry(count_of(objects), kObjectItems, [&pinned, objects](std::ptrdiff_t place) {
        pinned.objects.push_back(
            object_of(item_of(objects, place), item_of(objects, place + 1), item_of(objects, place + 2)));
    });
    std::sort(pinned.objects.begin(), pinned.objects.end(), is_object_before);
    return pinned;
}

// True when an object is one of the objects of a pinned state.  Logarithmic in them.
[[nodiscard]] static bool is_pinned_object(PinnedState const& pinned, PyObject* object) noexcept {
    std::vector<PinnedObject> const& objects = pinned.objects;
    const std::size_t place = first_place(objects.size(), [&objects, object](std::size_t at) {
        return is_object_before(objects[at], {.object = object});
    });
    return place < objects.size() && objects[place].object == object;
}

// True when an OrderedDict or a set has other keys than a tuple, or the same ones in
// another order.  The iterator is the one of C, so it runs no code of a subclass.  The
// walk of the pins holds only keys whose hash and compare are code of C.  Linear in the
// keys.
[[nodiscard]] CRUCIBLE_COLD static bool has_other_order(PyObject* table, PyObject* keys) {
    const bool is_set = PySet_CheckExact(table);
    if ((is_set ? PySet_GET_SIZE(table) : PyODict_SIZE(table)) != count_of(keys)) return true;
    PyObject* const order = (is_set ? PySet_Type : PyODict_Type).tp_iter(table);
    const bool is_same = order != nullptr && holds_each(count_of(keys), [order, keys](std::ptrdiff_t place) {
                             PyObject* const key = PyIter_Next(order);
                             Py_XDECREF(key);
                             return key == item_of(keys, place);
                         });
    Py_XDECREF(order);
    PyErr_Clear();
    return !is_same;
}

// True when the first item of a pair has other items than the tuple, the second one,
// holds.  The first one is a list, a set, or an OrderedDict, whose items are its keys
// (has_other_order).  The compare is by identity, because 1, 1.0 and True are equal
// and give other texts.  A list and a tuple hold their items in one array of addresses.
// Linear in the items.
[[nodiscard]] CRUCIBLE_COLD static bool has_other_items(PyObject* pair) {
    if (!PyList_Check(item_of(pair, 0))) return has_other_order(item_of(pair, 0), item_of(pair, 1));
    const std::ptrdiff_t count = count_of(item_of(pair, 1));
    return count_of(item_of(pair, 0)) != count
        || !holds_each(count,
                       [rows = &PyList_GET_ITEM(item_of(pair, 0), 0), items = &PyTuple_GET_ITEM(item_of(pair, 1), 0)](
                           std::ptrdiff_t place) { return rows[place] == items[place]; });
}

// True when a probe gives another value than at the prepare.  A probe is a pair of a
// builtin function of CPython (is_probe) and the value of its call with no argument, such as
// the cache token of abc.  The call runs no Python code, so no plan ends inside of it.  The
// compare is by identity, apart from two numbers of the class int, because the one of other
// objects can run Python code.  An error of the call counts as another value, and it ends
// here.
[[nodiscard]] CRUCIBLE_COLD static bool gives_other_value(PyObject* probe) {
    PyObject* const expected = item_of(probe, 1);
    PyObject* const found = PyObject_CallNoArgs(item_of(probe, 0));
    const bool is_same = found != nullptr
                      && (found == expected
                          || (PyLong_CheckExact(found) && PyLong_CheckExact(expected)
                              && PyObject_RichCompareBool(found, expected, Py_EQ) == 1));
    Py_XDECREF(found);
    PyErr_Clear();
    return !is_same;
}

// True when the place of a pinned reference still holds its object.
[[nodiscard]] static bool holds_reference(PinnedReference const& held) noexcept { return *held.place == held.object; }

// True when a pinned object still has its class and its __dict__.  The read of a
// __dict__ makes none, because the pinned state holds the dict that the object
// already has.
[[nodiscard]] static bool holds_object(PinnedObject const& held) noexcept {
    return &Py_TYPE(held.object)->ob_base.ob_base == held.cls
        && (held.dict_place == nullptr || *held.dict_place == held.dict);
}

// The most references and objects of a plan that a replay compares with no ask to
// the cache (holds_references).  A model with so few pins has small kernels, which
// leave the memory of its pins in the cache.
inline constexpr std::size_t kFewPins = 128;

// True when each reference and each object of a large pinned state holds
// (holds_every_ahead).  Linear in the two.
[[nodiscard]] CRUCIBLE_NOINLINE static bool holds_many_pins(PinnedState const& pinned) noexcept {
    std::vector<PinnedReference> const& references = pinned.references;
    std::vector<PinnedObject> const& objects = pinned.objects;
    return holds_every_ahead(
               references.size(), [&references](std::size_t later) { __builtin_prefetch(references[later].place); },
               [&references](std::size_t place) { return holds_reference(references[place]); })
        && holds_every_ahead(
               objects.size(),
               [&objects](std::size_t later) {
                   __builtin_prefetch(objects[later].object);
                   __builtin_prefetch(objects[later].dict_place);
               },
               [&objects](std::size_t place) { return holds_object(objects[place]); });
}

// True when each closure cell of the pinned state still holds its content and each
// class and each function its name, each object still has its class and its
// __dict__, each probe its value and each list its items.  Each replay asks this, so
// it reads the arrays.  Linear in the references and the objects, one load and one
// compare for each reference, in the probes, one call for each, and in the items of
// the lists.  A usual plan has no probe and no list.
[[nodiscard]] static bool holds_references(PinnedState const& pinned) {
    const bool is_large = pinned.references.size() + pinned.objects.size() > kFewPins;
    return (is_large ? holds_many_pins(pinned)
                     : holds_every(pinned.references, holds_reference) && holds_every(pinned.objects, holds_object))
        && !has_item(part_of(pinned.tuple, PinnedPart::probes), gives_other_value)
        && !has_item(part_of(pinned.tuple, PinnedPart::lists), has_other_items);
}

// The error of the program across a call that can raise another one.  CPython
// can call a watcher and the free of an object while an error is set.  The caller
// takes this error out of the thread (PyErr_GetRaisedException) and gives it to
// the scope, whose end drops each error that came since then and gives the first
// one back.
class PendingError {
public:
    explicit PendingError(PyObject* error) : error_{error} {}
    PendingError(PendingError const&) = delete("a scope gives its error back one time");
    PendingError& operator=(PendingError const&) = delete("a scope gives its error back one time");
    ~PendingError() { PyErr_SetRaisedException(error_); }

private:
    PyObject* error_;
};

// True when a watch row stands before another one, by the address of its object.
[[nodiscard]] static bool stands_before(WatchRow const& left, WatchRow const& right) noexcept {
    return std::less<PyObject*>{}(left.object, right.object);
}

// The place of the first watch row of object, or of a row of another object when
// no plan watches it.  Logarithmic in the rows.
[[nodiscard]] static std::size_t first_watch_of(std::vector<WatchRow> const& rows, PyObject* object) noexcept {
    const WatchRow sought{.object = object};
    return first_place(rows.size(), [&rows, &sought](std::size_t at) { return stands_before(rows[at], sought); });
}

// True when the row at a place is a watch row of object.
[[nodiscard]] static bool is_watch_of(std::vector<WatchRow> const& rows, PyObject* object, std::size_t place) noexcept {
    return place < rows.size() && rows[place].object == object;
}

// True when a plan watches object.
[[nodiscard]] static bool is_watched(std::vector<WatchRow> const& rows, PyObject* object) noexcept {
    return is_watch_of(rows, object, first_watch_of(rows, object));
}

// Adds the watch rows of the pinned state of the plan at a place.  Linear in the
// rows of all plans, plus the sort of the new ones.
static void add_watches(GilHeld const& gil, PyObject* pinned, replay::PlanPlace place) {
    std::vector<WatchRow> added{};
    const auto add = [&added, place](PyObject* object) { added.push_back({.object = object, .place = place}); };
    for_each_item(part_of(pinned, PinnedPart::dicts), add);
    for_each_item(part_of(pinned, PinnedPart::types), add);
    for_each_item(part_of(pinned, PinnedPart::functions), add);
    for_each_item(part_of(pinned, PinnedPart::globals), [&added, place](PyObject* pair) {
        added.push_back({.object = item_of(pair, 0), .names = item_of(pair, 1), .place = place});
    });
    std::sort(added.begin(), added.end(), stands_before);
    module_state.with(gil, [&added](ModuleState& state) noexcept {
        std::vector<WatchRow>& rows = *state.rows.get();
        std::vector<WatchRow> merged(rows.size() + added.size());
        std::merge(rows.begin(), rows.end(), added.begin(), added.end(), merged.begin(), stands_before);
        rows = std::move(merged);
    });
}

// True when a change of the watched object of a row, at key, changes what its
// plan reads.  The key is null for a change of the whole object, such as a clear
// of a dict.  The names are objects of the class str itself (NameRecorder of
// replay_pins.py), so the lookup of such a key runs no Python code.  A key of
// another class can hold a hash and a compare of its own, so it counts as a name
// that the plan reads.
[[nodiscard]] static bool is_read(WatchRow const& row, PyObject* key) {
    return row.names == nullptr || key == nullptr || !PyUnicode_CheckExact(key) || PySet_Contains(row.names, key) != 0;
}

// Makes each plan stale that reads what an event changed (is_read), and counts
// the event when there is one.  Each other plan goes on.  The walk runs no Python
// code: such code can end a plan, whose rows leave, and the walk would then pass
// over the row of another plan.  Logarithmic in the rows, and linear in the plans
// that watch object.
static void note_change(GilHeld const& gil, PyObject* object, PyObject* key) {
    const PendingError program{PyErr_GetRaisedException()};
    module_state.with(gil, [&gil, object, key](ModuleState& state) noexcept {
        std::vector<WatchRow> const& rows = *state.rows.get();
        note_event(
            gil, first_watch_of(rows, object),
            [&rows, object](std::size_t row) { return is_watch_of(rows, object, row); },
            [&rows](std::size_t row) { return rows[row].place; },
            [&rows, key](std::size_t row) { return is_read(rows[row], key); });
    });
}

// The item at place of a list, a borrow of the reference that the list holds.  The caller
// gives a place below the count.
[[nodiscard]] static PyObject* row_of(PyObject* list, std::ptrdiff_t place) noexcept {
    PyObject* const row = PyList_GetItem(list, place);
    CRUCIBLE_FATAL_INVARIANT(row != nullptr);
    return row;
}

// Body on each item of the list, in order.  Body leaves the list as it is.  Linear in the list.
template <class Body>
static void for_each_row(PyObject* list, Body&& body) {
    for_each_entry(count_of(list), 1, [list, &body](std::ptrdiff_t place) { body(row_of(list, place)); });
}

// The value of a name in a dict before an event of it, a borrow of the reference that the
// dict holds, or NotImplemented for no value, for a type or a function, and for a key whose
// hash or compare can run code of a program.  CPython calls a dict watcher before the change.
[[nodiscard]] static PyObject* former_value_of(PyObject* object, PyObject* key) noexcept {
    PyObject* const value =
        is_dict(object) && PyUnicode_CheckExact(key) ? PyDict_GetItemWithError(object, key) : nullptr;
    return value == nullptr ? Py_NotImplemented : value;
}

// The code object of the Python code that runs in this thread, a new reference, or None for a
// thread with no such code.  A function of C has the code that called it, and a finalizer of
// Python has its own.
[[nodiscard]] static PyObject* code_of_writer() noexcept {
    PyFrameObject* const frame = PyEval_GetFrame();
    return frame == nullptr ? Py_NewRef(Py_None) : &PyFrame_GetCode(frame)->ob_base.ob_base;
}

// Adds an event to a log that has room and that holds no event of the same object, key, thread
// and code.  So the former value is the one before the first write of that code.  A lost event
// could give a plan with a former object, so the process ends when CPython has no memory for
// the event.  Linear in the log.
static void add_event(PyObject* log, PyObject* object, PyObject* key, PyObject* code) {
    const unsigned long thread = PyThread_get_thread_ident();
    const auto is_other = [log, object, key, thread, code](std::ptrdiff_t place) {
        PyObject* const event = row_of(log, place);
        return item_of(event, 0) != object || item_of(event, 1) != key
            || PyLong_AsUnsignedLong(item_of(event, 3)) != thread || item_of(event, 4) != code;
    };
    if (!takes_event(count_of(log), is_other)) return;
    PyObject* const writer = PyLong_FromUnsignedLong(thread);
    CRUCIBLE_FATAL_INVARIANT(writer != nullptr);
    PyObject* const event = PyTuple_Pack(5, object, key, former_value_of(object, key), writer, code);
    CRUCIBLE_FATAL_INVARIANT(event != nullptr && PyList_Append(log, event) == 0);
    Py_DECREF(event);
    Py_DECREF(writer);
}

// Adds an event of a watched dict, type or function to each open log.  The key is null for a
// change of the whole object, and the log then holds None.  Linear in the logs.
static void log_event(GilHeld const& gil, PyObject* object, PyObject* key) {
    PyObject* const logs = read_field(gil, &ModuleState::logs);
    if (count_of(logs) == 0) return;
    const PendingError program{PyErr_GetRaisedException()};
    PyObject* const code = code_of_writer();
    for_each_row(logs,
                 [object, key, code](PyObject* log) { add_event(log, object, key == nullptr ? Py_None : key, code); });
    Py_DECREF(code);
}

// The callback of the dict watcher: the plans that read what the event changed
// are stale (note_change), and each open log gets the event.
static int on_dict_event(GilHeld const& gil, PyDict_WatchEvent /*event*/, PyObject* dict, PyObject* key,
                         PyObject* /*value*/) {
    note_change(gil, dict, key);
    log_event(gil, dict, key);
    return 0;
}

// The callback of the type watcher: a change of a watched type, such as the
// set of a class attribute or a change of its bases, makes each plan stale that
// watches the type.  CPython calls a type watcher only while the type has a
// valid version tag.  A change of the type, or of a type in the order of its
// bases, calls the watcher first and then clears the tag.  PyType_Watch gives
// the type a tag, and each prepare watches each type of its plan again.  A
// prepare gives no plan when a type has no tag then (is_silent_type).
//
// So no change stays without an event.  A plan starts with a tag on each type.
// The change that clears a tag ends the plan first, also when the tag was the
// last one that CPython gives to the type.  The next prepare then finds a type
// with no tag.
static int on_type_event(GilHeld const& gil, PyTypeObject* type) {
    note_change(gil, &type->ob_base.ob_base, nullptr);
    log_event(gil, &type->ob_base.ob_base, nullptr);
    return 0;
}

// The callback of the function watcher.  CPython calls it for each event of
// each function of the interpreter, so an event other than a change returns
// at once.  A change of the code, the defaults or the keyword defaults of a
// function makes each plan stale that watches the function.
static int on_function_event(GilHeld const& gil, PyFunction_WatchEvent event, PyFunctionObject* function,
                             PyObject* /*new_value*/) {
    if (event != PyFunction_EVENT_MODIFY_CODE && event != PyFunction_EVENT_MODIFY_DEFAULTS
        && event != PyFunction_EVENT_MODIFY_KWDEFAULTS)
        return 0;
    note_change(gil, &function->ob_base, nullptr);
    log_event(gil, &function->ob_base, nullptr);
    return 0;
}

// The id of the watcher of a dict or of a type.
[[nodiscard]] static int watcher_of(WatcherIds ids, PyObject* object) noexcept {
    return is_dict(object) ? ids.dicts : ids.types;
}

// Unwatches a dict or a type that no plan watches.
static void unwatch(GilHeld const& gil, PyObject* object) {
    if (module_state.with(gil, [object](ModuleState& state) noexcept { return is_watched(*state.rows.get(), object); }))
        return;
    const int watcher = watcher_of(watchers_of_module(gil), object);
    static_cast<void>(is_dict(object) ? PyDict_Unwatch(watcher, object) : PyType_Unwatch(watcher, object));
}

// Ends the watch of each object that waits for the end of the last log and that no plan
// watches.  A try can listen to it, so an open log keeps them all.  Linear in these objects.
static void stop_listening(GilHeld const& gil, PyObject* listened) {
    if (count_of(read_field(gil, &ModuleState::logs)) != 0) return;
    for_each_row(listened, [&gil](PyObject* object) { unwatch(gil, object); });
    static_cast<void>(PyList_SetSlice(listened, 0, count_of(listened), nullptr));
}

// Ends the watch of the plan at a place: takes its watch rows away, unwatches
// each of its dicts, globals dicts and types that no other plan watches, and
// releases its pinned state.  The function watcher reads the rows, so their end
// is the end of the watch of the functions.  It needs no thread of a session.
// Linear in the rows of all plans.
static void release_watch(GilHeld const& gil, replay::PlanPlace place) {
    PyObject* const pinned = module_state.with(gil, [place](ModuleState& state) noexcept {
        PyObject* const tuple = std::exchange(state.pins_at(place), PinnedState{}).tuple;
        if (tuple != nullptr)
            std::erase_if(*state.rows.get(), [place](WatchRow const& row) { return row.place == place; });
        return tuple;
    });
    if (pinned == nullptr) return;
    // The watch of each object can end after the last log (stop_listening).
    PyObject* const listened = read_field(gil, &ModuleState::listened);
    const auto unwatch_later = [listened](PyObject* object) { static_cast<void>(PyList_Append(listened, object)); };
    for_each_item(part_of(pinned, PinnedPart::dicts), unwatch_later);
    for_each_item(part_of(pinned, PinnedPart::globals),
                  [&unwatch_later](PyObject* pair) { unwatch_later(item_of(pair, 0)); });
    for_each_item(part_of(pinned, PinnedPart::types), unwatch_later);
    stop_listening(gil, listened);
    Py_DECREF(pinned);
    PyErr_Clear();
}

// A plan as an object of Python.  The forward that a session put on a model owns
// the object, so the plan ends with the model.
//
// The pinned state of a plan holds the dicts and the objects of the model, and
// the model holds the plan through its forward.  So the two are a cycle, and the
// garbage collector must see it: traverse_plan shows the pinned state, and
// clear_plan releases it.  The collector clears an object only when no reference
// from outside the cycle holds it, and a replay owns a reference to its plan
// for the whole run (run_call).  So no clear and no free of a plan comes while a
// kernel reads it.
//
// CPython gives an object of zeros, whose name names no plan, because the number
// of the first plan is 1.  The prepare then gives it the name of its plan.
//
// The object holds plain numbers, because CPython gives its storage.  name_of
// makes the checked place of them.
struct PlanObject {
    PyObject ob_base{};
    uint64_t number = 0;
    uint64_t place = 0;
};

// The plan object of an object of the type of the plans.  CPython gives its
// storage from the size of the type, and PlanObject starts with its PyObject.
[[nodiscard]] static PlanObject& plan_in(PyObject* object) noexcept {
    return *static_cast<PlanObject*>(static_cast<void*>(object));
}

// The name of the plan of an object of the type of the plans.
[[nodiscard]] static PlanName name_of(PyObject* object) noexcept {
    PlanObject const& plan = plan_in(object);
    return PlanName{.place = replay::PlanPlace::check(plan.place).expect("the place of a plan"), .number = plan.number};
}

// Gives an object the name of its plan.
static void set_name(PyObject* object, PlanName name) noexcept {
    PlanObject& plan = plan_in(object);
    plan.number = name.number;
    plan.place = name.place.raw();
}

// The tuple of the pinned state of the plan of an object, a borrow, or null after
// the end of the plan or of its watch.
[[nodiscard]] static PyObject* pinned_tuple_of(GilHeld const& gil, PyObject* object) noexcept {
    return module_state.with(gil, [&gil, name = name_of(object)](ModuleState& state) noexcept {
        return holds_plan(gil, name) ? state.pins_at(name.place).tuple : nullptr;
    });
}

static int traverse_plan(GilHeld const& gil, PyObject* self, visitproc visit, void* arg) {
    PyObject* const pinned = pinned_tuple_of(gil, self);
    return pinned == nullptr ? 0 : visit(pinned, arg);
}

static int clear_plan(GilHeld const& gil, PyObject* self) {
    end_watch_of_plan(gil, name_of(self), release_watch);
    return 0;
}

// The free of a plan object, on the thread that dropped the last reference or
// that ran the garbage collector.  The error of the thread stays as it is.
static void free_plan(GilHeld const& gil, PyObject* self) {
    PyObject_GC_UnTrack(self);
    const PendingError program{PyErr_GetRaisedException()};
    end_plan(gil, name_of(self), release_watch);
    Py_TYPE(self)->tp_free(self);
}

// The type of the plans.  It is a static type, so it lives as long as the
// process, and an object holds no reference to it.  No Python code makes an
// object of it.  PyType_Ready completes it at the import of the module.
[[nodiscard]] constexpr PyTypeObject make_plan_type() noexcept {
    PyTypeObject type{};
    type.tp_name = "_crucible_replay.Plan";
    type.tp_basicsize = sizeof(PlanObject);
    type.tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC | Py_TPFLAGS_DISALLOW_INSTANTIATION;
    type.tp_doc = "The plan of a replay, from prepare to drop or to the end of its model.";
    type.tp_traverse = gil_entry<&traverse_plan>;
    type.tp_clear = gil_entry<&clear_plan>;
    type.tp_dealloc = gil_entry<&free_plan>;
    return type;
}

CRUCIBLE_PROCESS_WIDE inline PyTypeObject plan_type = make_plan_type();

// Sets a TypeError with the text and gives null, the result of an entry that
// fails.
[[nodiscard]] static PyObject* raise_type_error(char const* text) {
    PyErr_SetString(PyExc_TypeError, text);
    return nullptr;
}

// Sets a TypeError with the text and gives false, the answer of a judge that
// refuses.
[[nodiscard]] static bool refuse_with_type_error(char const* text) { return raise_type_error(text) != nullptr; }

// Raises the error of a handle status other than LIVE and gives null.
static PyObject* raise_status(GilHeld const& gil, uint32_t handle_status) {
    if (handle_status == CRUCIBLE_HANDLE_FOREIGN_ERROR) {
        std::array<char, kErrorTextBytes> text{};
        uint32_t length = 0;
        static_cast<void>(crucible_dispatch_last_error(text.data(), kErrorTextBytes, &length));
        PyErr_Format(PyExc_RuntimeError, "the replay entry: PyTorch raised an error: %s", text.data());
        return nullptr;
    }
    PyObject* const code = outcome_object(handle_status);
    if (code != nullptr) {
        PyErr_SetObject(read_field(gil, &ModuleState::handle_status_error), code);
        Py_DECREF(code);
    }
    return nullptr;
}

// The handle, or the word of a mark, that an argument holds, or none with a
// Python error.  Each caller leaves at none, because CPython permits no read of
// an object while an error is set.
[[nodiscard]] static ::fixy::Option<CrucibleHandle> handle_of(PyObject* value) {
    const CrucibleHandle handle = PyLong_AsUnsignedLongLong(value);
    return handle == ~CrucibleHandle{0} && PyErr_Occurred() != nullptr ? ::fixy::Option<CrucibleHandle>{::fixy::none}
                                                                       : ::fixy::some(handle);
}

// The tensors of a tuple into tensors, or false with a Python error: a
// TypeError, or the error of a failed isinstance of an item.  Linear in the
// tuple.
[[nodiscard]] static bool read_tensors(PyObject* tuple, std::vector<at::Tensor>& tensors) {
    if (!is_tuple(tuple)) return refuse_with_type_error("the tensors of a prepare come in a tuple");
    for (Py_ssize_t position = 0; position < count_of(tuple); ++position) {
        const bool is_tensor =
            crucible::vessel::read_thp_variable(item_of(tuple, position))
                .match(
                    [&tensors](at::Tensor const& tensor) {
                        tensors.push_back(tensor);
                        return true;
                    },
                    [] { return refuse_with_type_error("each item of the tensors of a prepare is a tensor"); },
                    [] { return false; });
        if (!is_tensor) return false;
    }
    return true;
}

// True when tuple is a tuple and each of its items passes is_item, else false
// with a TypeError that names what.
template <class IsItem>
[[nodiscard]] static bool is_tuple_of(PyObject* tuple, IsItem is_item, char const* what) {
    if (is_tuple(tuple) && !has_item(tuple, [&](PyObject* item) { return !is_item(item); })) return true;
    PyErr_Format(PyExc_TypeError, "the %s come in a tuple whose items have the right type", what);
    return false;
}

// True when tuple is a tuple of dicts, else false with a TypeError.
[[nodiscard]] static bool is_dict_tuple(PyObject* tuple) { return is_tuple_of(tuple, is_dict, "dicts"); }

// Watches a dict or a type, and gives true with a Python error when the watch fails.
[[nodiscard]] static bool fails_to_watch(WatcherIds ids, PyObject* object) {
    const int watcher = watcher_of(ids, object);
    return (is_dict(object) ? PyDict_Watch(watcher, object) : PyType_Watch(watcher, object)) != 0;
}

// The result of a prepare: the outcome, the name and the index of the refused
// op (RefusedOp), whether an op of the plan can draw, and the plan, a strong
// reference that the result takes, or None.  The name is None for an outcome
// that names no op, and for an op that no schema table names.
static PyObject* prepare_result(crucible::vessel::replay::ReplayStatus const& status, PyObject* plan) {
    for (const auto& name : crucible::vessel::replay::schema_name_of(status.refused_op.schema_hash))
        return Py_BuildValue("(IsIpN)", status.outcome, ::foundation::core::foreign_c_str(name.value()),
                             status.refused_op.index, status.can_draw, plan);
    return Py_BuildValue("(IOIpN)", status.outcome, Py_None, status.refused_op.index, status.can_draw, plan);
}

// The result of a prepare that built no plan.
static PyObject* refused_prepare(crucible::vessel::replay::ReplayStatus const& status) {
    return prepare_result(status, Py_NewRef(Py_None));
}

// The result of a prepare that a status refused after it made the object of its
// plan, whose reference the call takes: the outcome, or the error of a handle
// status other than LIVE.
static PyObject* refused_prepare_of(GilHeld const& gil, PyObject* plan,
                                    crucible::vessel::replay::ReplayStatus const& status) {
    Py_DECREF(plan);
    return status.handle_status == CRUCIBLE_HANDLE_LIVE ? refused_prepare(status)
                                                        : raise_status(gil, status.handle_status);
}

// True when item is a tuple with a count of items.
template <std::ptrdiff_t kCount>
[[nodiscard]] static bool is_tuple_with(PyObject* item) {
    return is_tuple(item) && count_of(item) == kCount;
}

// True when item is a pair of a dict and a frozenset: one entry of the
// globals of a prepare.
[[nodiscard]] static bool is_global_pair(PyObject* item) {
    return is_tuple_with<2>(item) && is_dict(item_of(item, 0)) && PyFrozenSet_Check(item_of(item, 1));
}

// True when item is a pair of a list, a set or an OrderedDict and a tuple: one entry of
// the lists of a prepare.
[[nodiscard]] static bool is_list_pair(PyObject* item) {
    return is_tuple_with<2>(item)
        && (PyList_Check(item_of(item, 0)) || PySet_CheckExact(item_of(item, 0)) || PyODict_Check(item_of(item, 0)))
        && is_tuple(item_of(item, 1));
}

// True when item is a pair of a builtin function of CPython and a value: one probe of a
// prepare.  Each replay calls the function while it reads the pinned state
// (gives_other_value).  A function of Python could run the collector there, which walks the
// plans and opens the same state again.
[[nodiscard]] static bool is_probe(PyObject* item) {
    return is_tuple_with<2>(item) && PyCFunction_CheckExact(item_of(item, 0));
}

// The fields of a class.  The caller gives a class and no other object.
[[nodiscard]] static PyTypeObject* fields_of_class(PyObject* cls) { return _PyType_CAST(cls); }

// True for a type whose changes give no event, because CPython gives it no
// version tag.  A type gets a bounded count of tags in its life, 1000 in
// CPython 3.14, and a change after a read takes one.  A type whose metaclass has
// an mro() of its own gets none.  A type gets a tag only when each type in the
// order of its bases has one.
[[nodiscard]] static bool is_silent_type(PyObject* type) {
    return PyUnstable_Type_AssignVersionTag(fields_of_class(type)) == 0;
}

// Watches each dict, each globals dict and each type of the pinned state, or
// returns false with a Python error.  Linear in them.
[[nodiscard]] static bool watch_pinned(WatcherIds ids, PyObject* pinned) {
    return !has_item(part_of(pinned, PinnedPart::dicts), [ids](PyObject* dict) { return fails_to_watch(ids, dict); })
        && !has_item(part_of(pinned, PinnedPart::globals),
                     [ids](PyObject* pair) { return fails_to_watch(ids, item_of(pair, 0)); })
        && !has_item(part_of(pinned, PinnedPart::types), [ids](PyObject* type) { return fails_to_watch(ids, type); });
}

// True when tuple is a flat tuple of entries with a count of items each.  Else
// false with a TypeError that names what.
[[nodiscard]] static bool is_flat_tuple(PyObject* tuple, std::ptrdiff_t entry_items, char const* what) {
    if (is_tuple(tuple) && count_of(tuple) % entry_items == 0) return true;
    PyErr_Format(PyExc_TypeError, "the %s come in a flat tuple with %zd items for each", what, entry_items);
    return false;
}

// True when the holder of each reference is a closure cell, a function or a class of
// the heap (place_of_reference).  Else false with a TypeError.  Linear in the
// references.
[[nodiscard]] static bool holds_right_types(PinnedState const& pinned) {
    return holds_every(pinned.references, [](PinnedReference const& held) { return held.place != nullptr; })
        || refuse_with_type_error("an item of the references has the wrong type");
}

// True when item is the pinned state of a prepare: a tuple of the parts, each
// of the shape of PinnedPart, whose watched parts hold the types of it.  Else
// false with a TypeError.
[[nodiscard]] static bool is_pinned_state(PyObject* item) {
    if (!is_tuple_with<kPinnedParts>(item))
        return refuse_with_type_error("the pinned state of a prepare is a tuple of eight tuples");
    return is_dict_tuple(part_of(item, PinnedPart::dicts))
        && is_tuple_of(part_of(item, PinnedPart::globals), is_global_pair, "globals")
        && is_tuple_of(part_of(item, PinnedPart::types), is_type, "types")
        && is_tuple_of(part_of(item, PinnedPart::functions), is_function, "functions")
        && is_flat_tuple(part_of(item, PinnedPart::references), kReferenceItems, "references")
        && is_flat_tuple(part_of(item, PinnedPart::objects), kObjectItems, "objects")
        && is_tuple_of(part_of(item, PinnedPart::probes), is_probe, "probes")
        && is_tuple_of(part_of(item, PinnedPart::lists), is_list_pair, "lists");
}

// True for a tensor whose class is a subclass of torch.Tensor other than
// torch.nn.Parameter (plain_tensor_of).
[[nodiscard]] static bool is_subclass_tensor(PyObject* tensor) {
    return crucible::vessel::plain_tensor_of(tensor) == nullptr;
}

// One bit for each of the first kMaxArgs arguments of a forward: the class of
// the argument is torch.nn.Parameter.  A forward can branch on it through
// isinstance, which runs no op.  argument_at gives the object at a position.
// Linear in the arguments.
template <class ArgumentAt>
[[nodiscard]] static uint32_t parameters_of(std::size_t count, ArgumentAt&& argument_at) {
    return mask_of(::fixy::min(count, kMaxArgs), [&argument_at](std::size_t position) {
        return crucible::vessel::is_parameter(argument_at(position));
    });
}

// The tensor of each object of a tuple (exact_tensor_of) into tensors, in order, and true.
// Linear in the tuple.
[[nodiscard]] static bool read_exact_tensors(PyObject* tuple, std::vector<at::Tensor>& tensors) {
    return holds_each(count_of(tuple), [tuple, &tensors](std::ptrdiff_t position) {
        tensors.push_back(crucible::vessel::exact_tensor_of(item_of(tuple, position)));
        return true;
    });
}

// Gives a plan object with a name its pinned state, whose tuple its place then holds, and
// watches the state.  Gives the object back, or drops it and gives null with a Python error
// when a watch fails.  Linear in the state and in the rows of all plans.
[[nodiscard]] static PyObject* start_watch(GilHeld const& gil, PyObject* plan, PinnedState pinned) {
    PyObject* const tuple = Py_NewRef(pinned.tuple);
    const replay::PlanPlace place = name_of(plan).place;
    module_state.with(gil, [place, pinned = std::move(pinned)](ModuleState& state) mutable noexcept {
        state.pins_at(place) = std::move(pinned);
    });
    add_watches(gil, tuple, place);
    if (watch_pinned(watchers_of_module(gil), tuple)) return plan;
    Py_DECREF(plan);
    return nullptr;
}

static PyObject* prepare(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 7 || !PyBool_Check(args[6]) || !is_tuple(args[5]))
        return raise_type_error("prepare takes a handle, the tuple of the pinned state, three tuples of tensors, the "
                                "tuple of the objects that the forward returned, and a bool that tells whether the "
                                "forward drew random numbers");
    CRUCIBLE_LET_ELSE(handle, handle_of(args[0]), nullptr);
    if (!is_pinned_state(args[1])) return nullptr;
    PinnedState pinned = pinned_state_of(args[1]);
    if (!holds_right_types(pinned)) return nullptr;
    std::vector<at::Tensor> bound;
    std::vector<at::Tensor> call;
    std::vector<at::Tensor> returned;
    if (!read_tensors(args[2], bound) || !read_tensors(args[3], bound) || !read_tensors(args[4], call)
        || !read_exact_tensors(args[5], returned))
        return nullptr;
    if (!holds_references(pinned))
        return refused_prepare(crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_STALE});
    if (has_item(args[2], is_subclass_tensor) || has_item(args[3], is_subclass_tensor)
        || has_item(args[4], is_subclass_tensor) || has_item(args[4], crucible::vessel::has_own_attributes))
        return refused_prepare(crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_BINDING});
    // The object owns the place of its plan, so each error below ends the plan.
    PyObject* const plan = plan_type.tp_alloc(&plan_type, 0);
    if (plan == nullptr) return nullptr;
    CRUCIBLE_LET_ELSE(
        name, open_place(gil, handle),
        refused_prepare_of(gil, plan, crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_NO_PLACE}));
    set_name(plan, name);
    const crucible::vessel::replay::ReplayStatus status = crucible::vessel::replay::prepare_replay(
        gil, handle, name.place, bound,
        ::fixy::narrow<uint32_t>(count_of(args[3])).expect("the tensors of one forward"), call, returned,
        args[6] == Py_True ? crucible::vessel::replay::ForwardDraws::some
                           : crucible::vessel::replay::ForwardDraws::none);
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE || status.outcome != CRUCIBLE_REPLAY_DONE)
        return refused_prepare_of(gil, plan, status);
    keep_parameters(gil, name, parameters_of(call.size(), [items = args[4]](std::size_t position) {
                        return item_of(items, ::fixy::narrow<Py_ssize_t>(position).expect("a position of one call"));
                    }));
    if (start_watch(gil, plan, std::move(pinned)) == nullptr) return nullptr;
    // The plan holds the tuple now.
    PyObject* const types = part_of(pinned_tuple_of(gil, plan), PinnedPart::types);
    if (has_item(types, is_silent_type))
        return refused_prepare_of(gil, plan, silent_type_status(place_of_item(types, is_silent_type)));
    return prepare_result(status, plan);
}

// Drops a plan object and gives None.
static PyObject* none_after(PyObject* plan) {
    Py_DECREF(plan);
    return Py_NewRef(Py_None);
}

// A plan object with no op that watches a state, or None when no place is free or a type of
// the state is silent.  Null with a Python error when a watch fails.
static PyObject* watch_of(GilHeld const& gil, CrucibleHandle handle, PinnedState pinned) {
    PyObject* const plan = plan_type.tp_alloc(&plan_type, 0);
    if (plan == nullptr) return nullptr;
    CRUCIBLE_LET_ELSE(name, open_place(gil, handle), none_after(plan));
    set_name(plan, name);
    if (start_watch(gil, plan, std::move(pinned)) == nullptr) return nullptr;
    return has_item(part_of(pinned_tuple_of(gil, plan), PinnedPart::types), is_silent_type) ? none_after(plan) : plan;
}

// holds(plan) -> bool.  Linear in the references of the state.
static PyObject* holds(GilHeld const& gil, PyObject* /*module*/, PyObject* plan) {
    if (!Py_IS_TYPE(plan, &plan_type)) return raise_type_error("holds takes the plan of a keep or of a prepare");
    const bool is_held = module_state.with(gil, [&gil, name = name_of(plan)](ModuleState& state) noexcept {
        return is_current_plan(gil, name) && holds_references(state.pins_at(name.place));
    });
    return PyBool_FromLong(is_held ? 1 : 0);
}

// give_back_tags(cls, count) -> None: lowers the count of the version tags that the class
// cls got, to 0 at least.  CPython reads this count only as the bound of a class that
// changes without end, and each tag stays the only one of its number.  A class whose
// attributes CPython never caches keeps its mark in the place of a count.
static PyObject* give_back_tags(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 2 || !PyType_Check(args[0]) || !PyLong_Check(args[1]))
        return raise_type_error("give_back_tags takes a class and a count of tags");
    const unsigned long given = PyLong_AsUnsignedLong(args[1]);
    if (PyErr_Occurred() != nullptr) return nullptr;
    PyTypeObject* const cls = fields_of_class(args[0]);
    cls->tp_versions_used = lower_count(cls->tp_versions_used, _Py_ATTR_CACHE_UNUSED, given);
    Py_RETURN_NONE;
}

// The run of one replay on a plan.  It owns a reference of the plan object, so
// no thread frees the plan during the run, and the garbage collector sees a
// reference from outside each cycle.  A drop of the plan during the run ends its
// watch at once, and the plan of the library goes at the end of the run.
//
// The run can end with an error, and the end of a weight can run Python code, so
// the free of an ended plan keeps the error.
class PlanRun {
public:
    PlanRun(GilHeld const& gil, PyObject* plan)
        : gil_{gil}, plan_{Py_NewRef(plan)}, handle_{start_run(gil, name_of(plan))} {}
    PlanRun(PlanRun const&) = delete("a run is on the stack of one call");
    PlanRun& operator=(PlanRun const&) = delete("a run is on the stack of one call");
    ~PlanRun() {
        if (end_run(gil_, name_of(plan_))) {
            const PendingError program{PyErr_GetRaisedException()};
            free_waiting_places(gil_);
        }
        Py_DECREF(plan_);
    }

    // The Vigil of the plan.
    [[nodiscard]] CrucibleHandle handle() const noexcept { return handle_; }

private:
    GilHeld const& gil_;
    PyObject* plan_;
    CrucibleHandle handle_;
};

// Whether the plan with the name can answer a call with these arguments, as an outcome: STALE
// for a plan that ended or that a change made useless, BINDING for arguments of other classes
// than at the prepare (parameters_of) and for a pinned object, else DONE.  Linear in the
// pinned state, and logarithmic in its objects for each argument.
//
// A forward can compare its argument with a tensor that it knows, such as a buffer, with "is",
// which runs no op.  So a plan stands only for calls whose arguments are no pinned object.
[[nodiscard]] static uint32_t admit_call(GilHeld const& gil, PlanName name, std::span<PyObject* const> arguments) {
    return module_state.with(gil, [&gil, name, arguments](ModuleState& state) noexcept {
        return admit_plan(gil, name, [&pinned = state.pins_at(name.place)] { return holds_references(pinned); })
            .match(
                [&pinned = state.pins_at(name.place), arguments](uint32_t parameter_arguments) noexcept {
                    return parameters_of(arguments.size(), [arguments](std::size_t at) { return arguments[at]; })
                                    == parameter_arguments
                                && holds_every(
                                    arguments,
                                    [&pinned](PyObject* argument) { return !is_pinned_object(pinned, argument); })
                             ? uint32_t{CRUCIBLE_REPLAY_DONE}
                             : uint32_t{CRUCIBLE_REPLAY_BINDING};
                },
                [] noexcept { return uint32_t{CRUCIBLE_REPLAY_STALE}; });
    });
}

// The tuple of the tensors that a replay gave, or null with an error of Python.  Linear in
// the tensors.
static PyObject* tuple_of_results(crucible::vessel::replay::ReplayResults& results) {
    PyObject* const tuple = PyTuple_New(::fixy::narrow<Py_ssize_t>(results.size()).expect("the results of one call"));
    if (tuple != nullptr && holds_each(PyTuple_GET_SIZE(tuple), [tuple, &results](std::ptrdiff_t position) {
            PyObject* const object = THPVariable_Wrap(
                std::move(results[::fixy::narrow<std::size_t>(position).expect("a position of one tuple")]));
            return object != nullptr && PyTuple_SetItem(tuple, position, object) == 0;
        }))
        return tuple;
    Py_XDECREF(tuple);
    return nullptr;
}

// One forward through a plan for a call of Python, whose arguments are the plan
// and the tensors of the forward: the body of replay and of follow.
static PyObject* run_call(GilHeld const& gil, PyObject* const* args, Py_ssize_t nargs,
                          crucible::vessel::replay::ReplayUse use) {
    if (nargs < 1 || !Py_IS_TYPE(args[0], &plan_type))
        return raise_type_error("a replay takes the plan of a prepare and the tensors of the forward");
    const PlanName name = name_of(args[0]);
    const std::size_t count = ::fixy::narrow<std::size_t>(nargs - 1).expect("a count of arguments of one call");
    const std::span<PyObject* const> arguments{args + 1, count};
    const uint32_t admission = admit_call(gil, name, arguments);
    if (admission != CRUCIBLE_REPLAY_DONE) return outcome_object(admission);
    if (count > kMaxArgs) return outcome_object(CRUCIBLE_REPLAY_BINDING);
    std::array<at::Tensor, kMaxArgs> tensors{};
    for (std::size_t position = 0; position < count; ++position) {
        at::Tensor const* const tensor = crucible::vessel::plain_tensor_of(arguments[position]);
        if (tensor == nullptr || crucible::vessel::has_own_attributes(arguments[position]))
            return outcome_object(CRUCIBLE_REPLAY_BINDING);
        tensors[position] = *tensor;
    }
    crucible::vessel::replay::ReplayResults results;
    const PlanRun run{gil, args[0]};
    const crucible::vessel::replay::ReplayStatus status = status_of_run(crucible::vessel::replay::run_replay(
        gil, run.handle(), name.place, std::span<at::Tensor const>{tensors.data(), count}, use, results));
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(gil, status.handle_status);
    if (status.outcome != CRUCIBLE_REPLAY_DONE) return outcome_object(status.outcome);
    return results.size() == 1 ? THPVariable_Wrap(std::move(results[0])) : tuple_of_results(results);
}

// replay(plan, *args) -> Tensor | tuple | int.
static PyObject* replay(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return run_call(gil, args, nargs, crucible::vessel::replay::ReplayUse::answer);
}

// follow(plan, *args) -> Tensor | tuple | int.
static PyObject* follow(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return run_call(gil, args, nargs, crucible::vessel::replay::ReplayUse::compare);
}

// input_of(*args) -> int.  Linear in the arguments and their ranks.
static PyObject* input_of(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    const auto fold = [args](uint64_t& word, std::ptrdiff_t position) noexcept {
        if (is_subclass_tensor(args[position]) || crucible::vessel::has_own_attributes(args[position])) return false;
        word = crucible::vessel::replay_module::fold_argument(
            word, crucible::vessel::mint_supported_tensor(*crucible::vessel::plain_tensor_of(args[position])));
        return true;
    };
    return PyLong_FromUnsignedLongLong(crucible::vessel::replay_module::fold_call(nargs, fold));
}

// has_plain_classes(*tensors) -> bool.  Linear in the tensors.
static PyObject* has_plain_classes(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return PyBool_FromLong(
        holds_each(nargs, [args](std::ptrdiff_t position) { return !is_subclass_tensor(args[position]); }) ? 1 : 0);
}

// The result that made gives for the two arguments of a call, or a TypeError with the
// text for another count of arguments.
template <class Made>
static PyObject* call_with_two(PyObject* const* args, Py_ssize_t nargs, char const* text, Made&& made) {
    if (nargs != 2) return raise_type_error(text);
    return made(args[0], args[1]);
}

// same_bytes(left, right) -> bool | None.  None for an object of another class than torch.Tensor and
// torch.nn.Parameter too.
static PyObject* same_bytes(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return call_with_two(args, nargs, "same_bytes takes two tensors", [](PyObject* left, PyObject* right) {
        if (is_subclass_tensor(left) || is_subclass_tensor(right)) return Py_NewRef(Py_None);
        const crucible::vessel::replay_module::SameBytes same = crucible::vessel::replay_module::compare_bytes(
            crucible::vessel::mint_supported_tensor(*crucible::vessel::plain_tensor_of(left)),
            crucible::vessel::mint_supported_tensor(*crucible::vessel::plain_tensor_of(right)));
        return Py_NewRef(crucible::vessel::replay_module::value_at(
            ::fixy::widen<std::ptrdiff_t>(::fixy::bit_cast<uint8_t>(same)), Py_None, Py_False, Py_True));
    });
}

// runs_unseen(thread) -> bool.
static PyObject* runs_unseen(PyObject* /*module*/, PyObject* thread) {
    const unsigned long number = PyLong_AsUnsignedLong(thread);
    if (PyErr_Occurred() != nullptr) return nullptr;
    return PyBool_FromLong(number == PyThread_get_thread_ident() && crucible::vessel::replay::runs_unseen() ? 1 : 0);
}

// The result that made gives for the two numbers of a call, a handle and a word,
// or null with a Python error: a TypeError with the text for another count of
// arguments, or the error of an argument that is no number of 64 bits.
template <class Made>
static PyObject* call_with_word(PyObject* const* args, Py_ssize_t nargs, char const* text, Made&& made) {
    return call_with_two(args, nargs, text, [&made](PyObject* first, PyObject* second) -> PyObject* {
        CRUCIBLE_LET_ELSE(handle, handle_of(first), nullptr);
        CRUCIBLE_LET_ELSE(word, handle_of(second), nullptr);
        return made(handle, word);
    });
}

// mark_forward(handle, word) -> int.
static PyObject* mark_forward(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return call_with_word(
        args, nargs, "mark_forward takes a handle and the word of a mark",
        [&gil](CrucibleHandle handle, uint64_t word) { return outcome_object(mark_by_word(gil, handle, word)); });
}

// The content hash of the region of a module, or the error of its handle status.
static PyObject* region_result(GilHeld const& gil, crucible::vessel::replay::ModelRegion region) {
    return region.handle_status == CRUCIBLE_HANDLE_LIVE ? PyLong_FromUnsignedLongLong(region.content_hash)
                                                        : raise_status(gil, region.handle_status);
}

// region_of(handle, model) -> int.
static PyObject* region_of(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return call_with_word(args, nargs, "region_of takes a handle and the number of a module",
                          [&gil](CrucibleHandle handle, uint64_t model) {
                              return region_result(gil, crucible::vessel::replay::region_of_model(
                                                            gil, handle, ::fixy::saturating_narrow<uint8_t>(model)));
                          });
}

// The result of a scan in the form of a prepare that gave no plan, or the error of its handle status.
static PyObject* scan_result(GilHeld const& gil, crucible::vessel::replay::ReplayStatus const& status) {
    return status.handle_status == CRUCIBLE_HANDLE_LIVE ? prepare_result(status, Py_NewRef(Py_None))
                                                        : raise_status(gil, status.handle_status);
}

// scan(handle, model) -> tuple.
static PyObject* scan(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return call_with_word(args, nargs, "scan takes a handle and the number of a module",
                          [&gil](CrucibleHandle handle, uint64_t model) {
                              return scan_result(gil, crucible::vessel::replay::scan_region_of_model(
                                                          gil, handle, ::fixy::saturating_narrow<uint8_t>(model)));
                          });
}

// keep(handle, pinned) -> Plan | None.  Linear in the state and in the rows of all plans.
static PyObject* keep(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return call_with_two(args, nargs, "keep takes a handle and the tuple of the pinned state",
                         [&gil](PyObject* number, PyObject* tuple) -> PyObject* {
                             CRUCIBLE_LET_ELSE(handle, handle_of(number), nullptr);
                             if (!is_pinned_state(tuple)) return nullptr;
                             PinnedState pinned = pinned_state_of(tuple);
                             return !holds_right_types(pinned) ? nullptr
                                  : holds_references(pinned)   ? watch_of(gil, handle, std::move(pinned))
                                                               : Py_NewRef(Py_None);
                         });
}

// drop(plan | None) -> None.  None gives the name of no plan.
static PyObject* drop(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 1 || (!Py_IS_TYPE(args[0], &plan_type) && args[0] != Py_None))
        return raise_type_error("drop takes the plan of a prepare, or None");
    end_plan_and_forward(gil, args[0] == Py_None ? PlanName{} : name_of(args[0]), release_watch);
    Py_RETURN_NONE;
}

// The counts of the plans as a dict of Python.
static PyObject* dict_of_counts(PlanCounts held) {
    return Py_BuildValue("{s:K,s:K,s:K}", "watched_writes", static_cast<unsigned long long>(held.watched_writes),
                         "stale_calls", static_cast<unsigned long long>(held.stale_calls), "plans",
                         static_cast<unsigned long long>(held.used_places));
}

// counts() -> dict.
static PyObject* counts(GilHeld const& gil, PyObject* /*module*/, PyObject* const* /*args*/, Py_ssize_t /*nargs*/) {
    return dict_of_counts(counts_of_plans(gil));
}

// None for the status LIVE of a handle, or the error of the status.
static PyObject* none_or_raise(GilHeld const& gil, uint32_t handle_status) {
    return handle_status == CRUCIBLE_HANDLE_LIVE ? Py_NewRef(Py_None) : raise_status(gil, handle_status);
}

// arm(handle) -> None: watches the outputs of the ops of the Vigil of handle across one
// eager forward of a bound module.
static PyObject* arm(GilHeld const& gil, PyObject* /*module*/, PyObject* argument) {
    CRUCIBLE_LET_ELSE(handle, handle_of(argument), nullptr);
    return none_or_raise(gil, start_arm(gil, handle));
}

// disarm(handle) -> None: ends the watch of arm for this handle.  It leaves the one of another
// handle, so the end of a forward whose arm failed ends no other arm.
static PyObject* disarm(GilHeld const& gil, PyObject* /*module*/, PyObject* argument) {
    CRUCIBLE_LET_ELSE(handle, handle_of(argument), nullptr);
    end_arm(gil, handle);
    Py_RETURN_NONE;
}

// begin_log(log) -> None: opens a log.
static PyObject* begin_log(GilHeld const& gil, PyObject* /*module*/, PyObject* log) {
    if (!PyList_CheckExact(log)) return raise_type_error("begin_log takes a list");
    return PyList_Append(read_field(gil, &ModuleState::logs), log) == 0 ? Py_NewRef(Py_None) : nullptr;
}

// listen(object) -> None: watches a dict or a type up to the end of the last log.  The watch
// comes first, so an object that listened holds has one.
static PyObject* listen(GilHeld const& gil, PyObject* /*module*/, PyObject* object) {
    const bool is_heard = !fails_to_watch(watchers_of_module(gil), object)
                       && PyList_Append(read_field(gil, &ModuleState::listened), object) == 0;
    return is_heard ? Py_NewRef(Py_None) : nullptr;
}

// listen_to_modules(modules) -> None: listens to a dict of modules, such as sys.modules, and
// to the names of each module in it.  A value of another class has no names of a module.  A
// module that comes after the watch of the dict has an event there.  Most of these dicts are in
// no cache at the first try of a process, so a first pass asks for each one.  Then their misses
// overlap.  Linear in the modules.
static PyObject* listen_to_modules(GilHeld const& gil, PyObject* module, PyObject* modules) {
    if (!is_dict(modules)) return raise_type_error("listen_to_modules takes a dict of modules");
    Py_XDECREF(listen(gil, module, modules));
    PyObject* const values = PyDict_Values(modules);
    if (values == nullptr) return nullptr;
    for_each_row(values, [](PyObject* value) {
        if (PyModule_Check(value))
            ::foundation::core::prefetch<::foundation::core::PrefetchAccess::write, 3>(*PyModule_GetDict(value));
    });
    for_each_row(values, [&gil, module](PyObject* value) {
        if (PyModule_Check(value)) Py_XDECREF(listen(gil, module, PyModule_GetDict(value)));
    });
    Py_DECREF(values);
    return PyErr_Occurred() == nullptr ? Py_NewRef(Py_None) : nullptr;
}

// end_log(log) -> None: closes a log, and leaves each other one.  The process ends when CPython
// has no memory for the list of the others, because a lost log misses events (add_event).
static PyObject* end_log(GilHeld const& gil, PyObject* /*module*/, PyObject* log) {
    PyObject* const others = PyList_New(0);
    CRUCIBLE_FATAL_INVARIANT(others != nullptr);
    for_each_row(read_field(gil, &ModuleState::logs), [others, log](PyObject* open) {
        if (open != log) CRUCIBLE_FATAL_INVARIANT(PyList_Append(others, open) == 0);
    });
    Py_DECREF(exchange_field(gil, &ModuleState::logs, others));
    stop_listening(gil, read_field(gil, &ModuleState::listened));
    Py_RETURN_NONE;
}

// The free of a module object.  The free of the last live one drops each
// plan and each watch, clears the watcher and releases the exception type,
// as the last step of the state.  An earlier free keeps the state, which the
// other module objects still use.
static void free_module(GilHeld const& gil, void* /*module*/) {
    if (!uncount_module(gil)) return;
    PyObject* const logs = read_field(gil, &ModuleState::logs);
    static_cast<void>(PyList_SetSlice(logs, 0, count_of(logs), nullptr));
    free_every_place(gil, release_watch);
    stop_listening(gil, read_field(gil, &ModuleState::listened));
    const std::vector<WatchRow> ended = module_state.with(
        gil, [](ModuleState& state) noexcept { return std::exchange(*state.rows.get(), std::vector<WatchRow>{}); });
    crucible::vessel::replay::drop_all_replays(gil);
    clear_watchers(gil, PyDict_ClearWatcher, PyType_ClearWatcher, PyFunction_ClearWatcher);
    Py_XDECREF(exchange_field(gil, &ModuleState::handle_status_error, nullptr));
    PyErr_Clear();
}

// Fills an empty field of the state with the object that make() gives outside of a frame.
// False when make() failed, with a Python error.
template <class Make>
[[nodiscard]] static bool fill_field(GilHeld const& gil, ObjectField field, Make&& make) {
    if (read_field(gil, field) != nullptr) return true;
    PyObject* const made = make();
    return made != nullptr && exchange_field(gil, field, made) == nullptr;
}

// Registers the three watchers and makes the exception type for the first live module object.
// Each later one takes them, so an interpreter gives this library one id of each watcher
// however often the module execs.  The lists of the logs come first, because each callback
// reads them.  False with a Python error.
[[nodiscard]] static bool fill_state(GilHeld const& gil) {
    return has_live_module(gil)
        || (module_state.with(gil,
                              [](ModuleState& state) noexcept {
                                  return name_reader::fill_once(state.pins) && name_reader::fill_once(state.rows);
                              })
            && fill_field(gil, &ModuleState::logs, [] { return PyList_New(0); })
            && fill_field(gil, &ModuleState::listened, [] { return PyList_New(0); })
            && add_watchers(
                gil, [] { return PyDict_AddWatcher(gil_entry<&on_dict_event>); },
                [] { return PyType_AddWatcher(gil_entry<&on_type_event>); },
                [] { return PyFunction_AddWatcher(gil_entry<&on_function_event>); })
            && fill_field(
                gil, &ModuleState::handle_status_error,
                [] { return PyErr_NewException("_crucible_replay.HandleStatusError", PyExc_RuntimeError, nullptr); })
            && PyType_Ready(&plan_type) == 0);
}

// The methods of the module.  _PyCFunction_CAST of CPython gives a fast-call
// function the type of the slot of a method.  A method that opens the state of the
// module or a plan takes the proof of the GIL (gil_entry).
CRUCIBLE_PROCESS_WIDE inline std::array<PyMethodDef, 23> methods{{
    {"prepare", _PyCFunction_CAST(gil_entry<&prepare>), METH_FASTCALL,
     "Build the plan of the active region, and watch the pinned dicts."},
    {"replay", _PyCFunction_CAST(gil_entry<&replay>), METH_FASTCALL,
     "Run one forward through the plan: the output tensor, or the outcome that refused the call."},
    {"follow", _PyCFunction_CAST(gil_entry<&follow>), METH_FASTCALL,
     "Run one forward through the plan for a compare with the eager forward, which proves the plan."},
    {"input_of", _PyCFunction_CAST(input_of), METH_FASTCALL,
     "The word of the sizes and the element types of the arguments, or 0 for a call that no replay can stand for."},
    {"has_plain_classes", _PyCFunction_CAST(has_plain_classes), METH_FASTCALL,
     "Whether the class of each tensor is torch.Tensor or torch.nn.Parameter itself."},
    {"same_bytes", _PyCFunction_CAST(same_bytes), METH_FASTCALL,
     "Whether two tensors have equal types, sizes and bytes, or None when the bytes alone do not tell it."},
    {"runs_unseen", runs_unseen, METH_O,
     "Whether the calling thread has a number, and an eager forward of it leaves nothing to the session."},
    {"mark_forward", _PyCFunction_CAST(gil_entry<&mark_forward>), METH_FASTCALL,
     "Mark the entry or the exit of an eager forward of a wrapped module."},
    {"region_of", _PyCFunction_CAST(gil_entry<&region_of>), METH_FASTCALL,
     "The content hash of the region that the next forward of a wrapped module replays, or 0."},
    {"scan", _PyCFunction_CAST(gil_entry<&scan>), METH_FASTCALL,
     "The first op of that region which a replay refuses, in the form of the result of a prepare."},
    {"keep", _PyCFunction_CAST(gil_entry<&keep>), METH_FASTCALL,
     "Watch a pinned state with a plan that answers no call, or give None."},
    {"holds", gil_entry<&holds>, METH_O, "Whether the pinned state of a plan is still the one of its start."},
    {"drop", _PyCFunction_CAST(gil_entry<&drop>), METH_FASTCALL, "End a plan and its watch now."},
    {"give_back_tags", _PyCFunction_CAST(give_back_tags), METH_FASTCALL,
     "Lower the count of the version tags that a class got."},
    {"counts", _PyCFunction_CAST(gil_entry<&counts>), METH_FASTCALL,
     "The counts of the watched writes and of the stale calls."},
    {"arm", gil_entry<&arm>, METH_O, "Watch the outputs of a Vigil across one eager forward."},
    {"disarm", gil_entry<&disarm>, METH_O, "End the watch of the outputs of a Vigil."},
    {"begin_log", gil_entry<&begin_log>, METH_O,
     "Append each write of a watched object to a list: the object, the key, the value before it, the thread and the code."},
    {"listen", gil_entry<&listen>, METH_O, "Watch a dict or a type up to the end of the last log."},
    {"listen_to_modules", gil_entry<&listen_to_modules>, METH_O,
     "Watch a dict of modules and the names of each one up to the end of the last log."},
    {"end_log", gil_entry<&end_log>, METH_O, "Close a log."},
    {nullptr, nullptr, 0, nullptr},
}};

CRUCIBLE_PROCESS_WIDE inline PyModuleDef module_def{
    PyModuleDef_HEAD_INIT,
    "_crucible_replay",
    "The hot entries of the replay of a region of Crucible.",
    0,
    methods.data(),
    nullptr,
    nullptr,
    nullptr,
    gil_entry<&free_module>,
};

// A module object over the state of the module, or null with a Python error.
static PyObject* make_module(GilHeld const& gil) {
    if (!fill_state(gil)) return nullptr;
    PyObject* const module = PyModule_Create(&module_def);
    if (module == nullptr) return nullptr;
    // The count goes up before the first DECREF that can free the module, so
    // the free of a refused module object takes back its own count only.
    count_module(gil);
    if (PyModule_AddObjectRef(module, "HandleStatusError", read_field(gil, &ModuleState::handle_status_error)) != 0
        || PyModule_AddIntConstant(module, "MOST_EVENTS", kMostEvents) != 0
        || crucible::vessel::name_reader::add_entries(gil, module) != 0) {
        Py_DECREF(module);
        return nullptr;
    }
    return module;
}

}  // namespace crucible::vessel::replay_module

// The entry that CPython calls at the import of the module.
PyMODINIT_FUNC PyInit__crucible_replay();

PyMODINIT_FUNC PyInit__crucible_replay() {
#ifdef Py_GIL_DISABLED
    PyErr_SetString(PyExc_ImportError,
                    "_crucible_replay needs the GIL: its counts, its watches and the plans of the replay have no lock, "
                    "so a free-threaded interpreter cannot load it");
    return nullptr;
#else
    return crucible::vessel::gil_entry<&crucible::vessel::replay_module::make_module>();
#endif
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
