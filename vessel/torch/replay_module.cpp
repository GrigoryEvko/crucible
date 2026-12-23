// The CPython module _crucible_replay: the hot entries of the replay of a
// region (replay_api.h), called from Python with no ctypes.
//
//   prepare(handle, pinned, bound, args, returned, has_drawn)
//           -> (int, str | None, int, bool)
//       The plan of the replayed region of the Vigil of handle for the
//       parameters and the buffers bound, the tensor arguments args and the
//       object returned that the last followed forward gave.  A returned
//       object that is no tensor of the class torch.Tensor, or that no op of
//       the armed forward gave, gives OUTPUT.  has_drawn tells whether that
//       forward changed the state of the default generator of the CPU, and an
//       op that can draw then gives RANDOM.
//       pinned is the pinned Python state of the bound module that a replay
//       skips, the tuple (dicts, globals, types, functions, cells, objects).
//       With the outcome DONE, the module watches each dict of the tuple
//       dicts, each dict of the pairs (dict, frozenset of names) of the tuple
//       globals for the names of its set, each type of the tuple types, and
//       each function of the tuple functions.  Each replay also compares the
//       references of cells and objects, which no watcher of CPython sees.
//       cells is a flat tuple of a closure cell and its content for each
//       cell, and objects is a flat tuple of an object, its class and its
//       __dict__ for each object.  A prepare whose references do not hold
//       any more gives STALE and builds no plan.
//       The second item is the name of the refused op of the outcomes
//       ARGUMENT_KIND, HOST_READ, MUTATES_INPUT, RANDOM and DYNAMIC_SHAPE,
//       and the third one is the index of this op in the region.  The last item
//       tells whether an op of the plan can draw random numbers.
//   replay(handle, *args) -> Tensor | int
//       One forward through the plan: the tensor of the value that the
//       followed forward returned, or the CRUCIBLE_REPLAY_* outcome that
//       refused the call.  An argument whose class is not torch.Tensor or
//       torch.nn.Parameter itself, that has another of the two classes than at
//       the prepare, or that holds an attribute gives BINDING.  An error of a
//       kernel gives KERNEL_ERROR and drops the plan.  While no follow proved
//       the plan, a call whose input bytes differ from those of the prepare
//       gives UNPROVEN and runs no op.
//   follow(handle, *args) -> Tensor | int
//       The same forward for a compare with the eager one.  It runs on each
//       input, and input bytes that differ from those of the prepare make the
//       plan a proven one.  The caller drops the plan when the compare fails.
//   is_plain_call(*args) -> bool
//       Whether a replay can stand for a forward of these arguments on the
//       calling thread: the class of each argument is torch.Tensor or
//       torch.nn.Parameter itself, no argument holds an attribute that Python
//       code gave it, and no mode, no autocast and no transform changes the
//       ops of the thread (has_plain_dispatch_state).  A verify of another
//       call would trace the Python code of the mode or of the subclass as
//       code of the forward.
//   has_plain_classes(*tensors) -> bool
//       Whether the class of each tensor is torch.Tensor or
//       torch.nn.Parameter itself.
//   drop(handle) -> None
//       Drops the plan of handle and its watch.
//   counts() -> dict
//       watched_writes, the events of the watched dicts, and stale_calls, the
//       calls that a watched write or a changed reference sent to the eager
//       path.
//   arm(handle, dicts) -> None, disarm() -> None | (dict, key)
//       Watch the pinned dicts across one eager forward that can build a
//       plan, and give the first write to one of them in that forward.  A
//       replay runs no Python of the forward, so a forward that writes its
//       own pinned state would replay with a stale state: the wrap refuses
//       such a module for good.  The arm also watches the outputs of the ops
//       of the Vigil of handle (Vigil::start_output_watch), so the prepare
//       after it finds the value that the forward returned.
//
// The watch: one dict watcher, one type watcher and one function watcher of
// the process, each with one callback.  Each event of a watched dict (a
// write, a delete, a clear, a clone, a free), each change of a watched type
// (the set of a class attribute, a change of the bases) and each change of
// the code, the defaults or the keyword defaults of a watched function bumps
// one epoch.  A plan keeps the epoch
// of its prepare, so a replay after a write to any pinned dict or type gives
// STALE, and the wrap runs the forward eagerly as the verify of the next
// plan.  The module holds a strong reference of each watched dict and type,
// so none is freed while a plan holds it.  A submodule removed from _modules
// drops the plan through the write to that dict.
//
// The compare: CPython has no watcher for three changes: a new content of a
// closure cell, a new __dict__ of an object and a new class of an object.
// Each of them is one reference in the memory of the object, so a replay reads
// it and compares it by identity (holds_references).  The tuples hold a strong
// reference of each expected object, so no other object can take its address
// while the plan holds it.  A change that comes back to the first object
// leaves the plan live, because the forward then reads the first state again.
//
// What a replay does not see: the prepare refuses a forward, or a call
// compares a state, for each fact that this build knows.  These facts have no
// check.  A forward that depends on one of them must not replay.
//
//   A sampled follow (ReplayFollow) finds a wrong result of these, on the
//   calls that it follows:
//   - A module that code takes from sys.modules or imports by a computed name.
//   - State inside numpy, the standard library or a C extension, such as the
//     recursion limit.
//   - A flag of torch that the forward reads through a function with an
//     argument.
//   - The gradient of a parameter that the forward reads as an attribute.
//   - The identity of an argument and a buffer of the module: a call that
//     passes a buffer as an argument, and a forward that compares the two
//     with "is".
//   - Ops that an extension of C++ runs with the Crucible key excluded.
//
//   No follow finds these, because the bits of the result are equal:
//   - A side effect of the forward, such as print.  Only an eager call has it.
//   - A result that the forward makes under its own inference mode.  A replay
//     gives an ordinary tensor with the same bits.
//
// The module assumes the GIL: the epoch, the watches and the plans have no
// lock.  A free-threaded interpreter refuses the import.  A refused handle
// raises HandleStatusError with the CRUCIBLE_HANDLE_* status, and an error of
// PyTorch raises RuntimeError with its text.  The free of the module drops
// each plan and each watch, so no reference outlives the interpreter.

#include <Python.h>

#include "dispatch_api.h"
#include "replay_api.h"
#include "thp_variable.h"
#include "vessel_api.h"
#include "vigil_handles.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <fixy/Core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace crucible::vessel::replay_module {

// Whether the plan of a handle can replay, by the epochs of the watch.
enum class PlanGate : uint8_t {
    // The prepare of the plan of the handle is the last one of its slot, and
    // no watched event came after it.
    current,
    // The slot holds no plan of the handle.
    absent,
    // A watched event came after the prepare of the plan.
    stale,
};

// The epochs of the watch of the plans: the epoch of the process, which each
// event of a watched object bumps, the counts of the module, and the handle
// and the epoch of the prepare of the plan of each Vigil slot.  The GIL
// guards the table, so it holds no atomic.
class WatchTable {
public:
    // One event of a watched object: each plan is stale.
    void bump() noexcept {
        ++epoch_;
        ++watched_writes_;
    }

    // The prepare of the plan of handle at the epoch of now.
    void keep(CrucibleHandle handle) noexcept {
        slots_.set(index_of_(handle), Kept{.handle = handle, .epoch = epoch_});
    }

    // Forgets the plan of the slot at slot, the low bits of a handle.
    void forget(uint64_t slot) noexcept { slots_.set(index_of_(slot), Kept{}); }

    // The gate of the plan of handle.  A stale plan counts one stale call.
    [[nodiscard]] PlanGate gate_of(CrucibleHandle handle) noexcept {
        Kept const kept = slots_.at(index_of_(handle));
        if (kept.handle != handle || kept.epoch == 0) return PlanGate::absent;
        if (kept.epoch != epoch_) {
            ++stale_calls_;
            return PlanGate::stale;
        }
        return PlanGate::current;
    }

    // One call that a changed reference sent to the eager path.
    void note_stale_call() noexcept { ++stale_calls_; }

    [[nodiscard]] uint64_t watched_writes() const noexcept { return watched_writes_; }
    [[nodiscard]] uint64_t stale_calls() const noexcept { return stale_calls_; }

private:
    // The handle and the epoch of the prepare of one slot.  The epoch of the
    // process starts at 1, so the epoch 0 marks a slot with no plan.
    struct Kept {
        CrucibleHandle handle = 0;
        uint64_t epoch = 0;
    };

    [[nodiscard]] static ::fixy::Index<kVigilSlots> index_of_(CrucibleHandle handle) noexcept {
        return ::fixy::Index<kVigilSlots>::check(handle & kSlotIndexMask).expect("the mask keeps a slot index");
    }

    uint64_t epoch_ = 1;
    uint64_t watched_writes_ = 0;
    uint64_t stale_calls_ = 0;
    ::fixy::FixedArray<Kept, kVigilSlots> slots_{};
};

// The watch of the outputs of one Vigil across an armed forward
// (set_output_watch of replay_api.h).  The GIL guards it.
class OutputArm {
public:
    // Starts the watch of the Vigil of handle, and gives the status of the
    // handle.  A status other than LIVE starts no watch.
    [[nodiscard]] uint32_t start(CrucibleHandle handle) noexcept {
        const uint32_t handle_status = replay::set_output_watch(handle, replay::OutputWatch::on);
        if (handle_status == CRUCIBLE_HANDLE_LIVE) watched_ = ::fixy::Option<CrucibleHandle>::some(handle);
        return handle_status;
    }

    // Ends the watch, when there is one.  A Vigil that ended inside the
    // forward has no watch to end, so the status of its handle says nothing.
    void end() noexcept {
        for (CrucibleHandle const handle : watched_)
            static_cast<void>(replay::set_output_watch(handle, replay::OutputWatch::off));
        watched_ = ::fixy::none;
    }

private:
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
    // A flat tuple of a closure cell and its content for each cell.
    cells,
    // A flat tuple of an object, its class and its __dict__ for each object.
    objects,
};
inline constexpr std::ptrdiff_t kPinnedParts = 6;
inline constexpr std::ptrdiff_t kCellItems = 2;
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

// True when holds gives true for the place of each entry of a flat run of size
// items with step items for each entry.  The walk stops at the first false.
// Linear in the entries.
template <class Holds>
[[nodiscard]] constexpr bool holds_each(std::ptrdiff_t size, std::ptrdiff_t step, Holds&& holds) {
    for (std::ptrdiff_t place = 0; place < size; place += step) {
        if (!holds(place)) return false;
    }
    return true;
}

}  // namespace crucible::vessel::replay_module

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-module]: the replay module gives the replay entries to CPython")

namespace crucible::vessel::replay_module {

// The most tensor arguments of a replayed forward.  A call with more runs
// eagerly with the outcome BINDING.
inline constexpr std::size_t kMaxArgs = 8;

// The bytes of the text of an error of PyTorch that a RuntimeError carries.
inline constexpr uint32_t kErrorTextBytes = 512;

// The state of the module: the id of its dict watcher, of its type watcher
// and of its function watcher, the count of the live module objects, the
// table of the epochs and the counts, the pinned state of the plan of each
// Vigil slot, and the exception type of a refused handle.  The GIL guards each
// field.  The pinned state is a strong reference of the tuple of the prepare
// (PinnedPart), or null, and the table keeps the handle and the epoch of that
// prepare.
//
// The state belongs to the process, not to one module object: each exec of
// the module from this library, such as a second module_from_spec of its
// path, gives a new module object over the same state.  A watcher is a
// resource of the interpreter, which gives an interpreter only a few ids of
// each kind, so the first exec registers them and each later exec takes the
// same ids.  The free of the last live module object drops the plans and the
// watches and clears the three watchers.
struct ModuleState {
    int watcher = -1;
    int type_watcher = -1;
    int function_watcher = -1;
    uint32_t live_modules = 0;
    WatchTable table{};
    std::array<PyObject*, crucible::vessel::kVigilSlots> plans{};
    // The arguments of the class torch.nn.Parameter at the prepare of each
    // plan (parameters_of).
    std::array<uint32_t, crucible::vessel::kVigilSlots> parameter_arguments{};
    PyObject* handle_status_error = nullptr;
    // The arm of an eager forward (arm and disarm): the watch of the outputs
    // of its Vigil, the tuple of the dicts that it watches, a strong reference
    // or null, and the first dict of the tuple that an event changed, with the
    // key of the event, each a strong reference or null.
    OutputArm armed_outputs{};
    PyObject* armed_dicts = nullptr;
    PyObject* written_dict = nullptr;
    PyObject* written_key = nullptr;
};

CRUCIBLE_PROCESS_WIDE inline constinit ModuleState state{};

// The tuple of one part of the pinned state of a plan.
[[nodiscard]] static PyObject* part_of(PyObject* pinned, PinnedPart part) noexcept {
    return PyTuple_GET_ITEM(pinned, place_of(part));
}

// True when is_item holds for an item of the tuple.  The walk stops at the
// first such item.  Linear in the tuple.
template <class IsItem>
[[nodiscard]] static bool has_item(PyObject* tuple, IsItem&& is_item) {
    return !holds_each(PyTuple_GET_SIZE(tuple), 1,
                       [&](std::ptrdiff_t place) { return !is_item(PyTuple_GET_ITEM(tuple, place)); });
}

// Body on each item of the tuple, in order.  Linear in the tuple.
template <class Body>
static void for_each_item(PyObject* tuple, Body&& body) {
    static_cast<void>(has_item(tuple, [&](PyObject* item) {
        body(item);
        return false;
    }));
}

// True when each closure cell of the pinned state still holds its content, and
// each object still has its class and its __dict__.  The read of a __dict__
// makes none, because the pinned state holds the dict that the object already
// has.  The prepare judges the shape of the two flat tuples (is_pinned_state), so
// this function does not.  Linear in the cells and the objects, one load and one
// compare for each reference.
[[nodiscard]] static bool holds_references(PyObject* pinned) {
    PyObject* const cells = part_of(pinned, PinnedPart::cells);
    PyObject* const objects = part_of(pinned, PinnedPart::objects);
    return holds_each(PyTuple_GET_SIZE(cells), kCellItems,
                      [cells](std::ptrdiff_t place) {
                          return PyCell_GET(PyTuple_GET_ITEM(cells, place)) == PyTuple_GET_ITEM(cells, place + 1);
                      })
        && holds_each(PyTuple_GET_SIZE(objects), kObjectItems, [objects](std::ptrdiff_t place) {
               PyObject* const object = PyTuple_GET_ITEM(objects, place);
               PyObject* const* const dict = _PyObject_GetDictPtr(object);
               return &Py_TYPE(object)->ob_base.ob_base == PyTuple_GET_ITEM(objects, place + 1) && dict != nullptr
                   && *dict == PyTuple_GET_ITEM(objects, place + 2);
           });
}

// True when the tuple holds object, by identity.  Linear in the tuple.
[[nodiscard]] static bool holds_object(PyObject* tuple, PyObject* object) {
    return has_item(tuple, [object](PyObject* item) { return item == object; });
}

// True when the tuple of pairs globals holds a pair of dict.  Linear in the
// tuple.
[[nodiscard]] static bool holds_global(PyObject* globals, PyObject* dict) {
    return has_item(globals, [dict](PyObject* pair) { return PyTuple_GET_ITEM(pair, 0) == dict; });
}

// True when an event of dict with key changes nothing that a plan reads: the
// dict is the globals of a forward of a plan and no pinned dict, and no plan
// reads the name key in it.  An event with no key, such as a clear, changes
// each name.  Linear in the plans, their tuples and one set lookup each.
[[nodiscard]] static bool is_unread_global(PyObject* dict, PyObject* key) {
    if (key == nullptr) return false;
    bool is_global = false;
    for (PyObject* const pinned : state.plans) {
        if (pinned == nullptr) continue;
        if (holds_object(part_of(pinned, PinnedPart::dicts), dict)) return false;
        const bool is_read = has_item(part_of(pinned, PinnedPart::globals), [&](PyObject* pair) {
            if (PyTuple_GET_ITEM(pair, 0) != dict) return false;
            is_global = true;
            const int contains = PySet_Contains(PyTuple_GET_ITEM(pair, 1), key);
            if (contains < 0) PyErr_Clear();
            return contains != 0;
        });
        if (is_read) return false;
    }
    return is_global;
}

// The callback of the dict watcher: each event of a watched dict bumps the
// epoch, so each plan is stale, except an event of a name of a globals dict
// that no plan reads (is_unread_global).  While an eager forward is armed,
// the first event of an armed dict keeps the dict and the key.  An event with
// no key, such as a clear, keeps None.
static int on_dict_event(PyDict_WatchEvent /*event*/, PyObject* dict, PyObject* key, PyObject* /*value*/) {
    if (!is_unread_global(dict, key)) state.table.bump();
    if (state.armed_dicts != nullptr && state.written_dict == nullptr && holds_object(state.armed_dicts, dict)) {
        state.written_dict = Py_NewRef(dict);
        state.written_key = Py_NewRef(key == nullptr ? Py_None : key);
    }
    return 0;
}

// The callback of the type watcher: a change of a watched type, such as the
// set of a class attribute or a change of its bases, bumps the epoch, so each
// plan is stale.  CPython calls a type watcher only while the type has a
// valid version tag, and a change clears the tag.  PyType_Watch gives the
// type a tag, and each prepare watches each type of its plan again, so each
// plan starts with a tag on each type.  A change makes each plan stale, so
// the next event that matters comes after the next prepare.  CPython gives a
// type a bounded count of tags, and a type past it gets no tag and no event:
// only the sampled follow sees a change of such a type.
static int on_type_event(PyTypeObject* /*type*/) {
    state.table.bump();
    return 0;
}

// The callback of the function watcher.  CPython calls it for each event of
// each function of the interpreter, so an event other than a change returns
// at once.  A change of the code, the defaults or the keyword defaults of a
// function that a plan watches bumps the epoch, so each plan is stale.
// Linear in the plans and their functions, for a change only.
static int on_function_event(PyFunction_WatchEvent event, PyFunctionObject* function, PyObject* /*new_value*/) {
    if (event != PyFunction_EVENT_MODIFY_CODE && event != PyFunction_EVENT_MODIFY_DEFAULTS
        && event != PyFunction_EVENT_MODIFY_KWDEFAULTS)
        return 0;
    for (PyObject* const pinned : state.plans) {
        if (pinned == nullptr || !holds_object(part_of(pinned, PinnedPart::functions), &function->ob_base)) continue;
        state.table.bump();
        return 0;
    }
    return 0;
}

// True when another plan than the one at skip watches object: as a dict, as
// a globals dict or as a type.  Linear in the plans and their tuples.
[[nodiscard]] static bool is_watched_elsewhere(PyObject* object, std::size_t skip) {
    for (std::size_t index = 0; index < state.plans.size(); ++index) {
        PyObject* const pinned = state.plans[index];
        if (index == skip || pinned == nullptr) continue;
        if (holds_object(part_of(pinned, PinnedPart::dicts), object)
            || holds_global(part_of(pinned, PinnedPart::globals), object)
            || holds_object(part_of(pinned, PinnedPart::types), object))
            return true;
    }
    return false;
}

// Unwatches the dict that no plan other than the one at index watches.
static void unwatch_dict(PyObject* dict, std::size_t index) {
    if (!is_watched_elsewhere(dict, index)) static_cast<void>(PyDict_Unwatch(state.watcher, dict));
}

// Ends the watch of the plan at index: unwatches each of its dicts, globals
// dicts and types that no other plan watches, and releases its pinned state.
// The function watcher reads the pinned states, so the release ends the watch
// of the functions.
static void release_watch(std::size_t index) {
    PyObject* const pinned = std::exchange(state.plans[index], nullptr);
    state.table.forget(index);
    if (pinned == nullptr) return;
    for_each_item(part_of(pinned, PinnedPart::dicts), [index](PyObject* dict) { unwatch_dict(dict, index); });
    for_each_item(part_of(pinned, PinnedPart::globals),
                  [index](PyObject* pair) { unwatch_dict(PyTuple_GET_ITEM(pair, 0), index); });
    for_each_item(part_of(pinned, PinnedPart::types), [index](PyObject* type) {
        if (!is_watched_elsewhere(type, index)) static_cast<void>(PyType_Unwatch(state.type_watcher, type));
    });
    Py_DECREF(pinned);
    PyErr_Clear();
}

// The slot of a handle in the watches.
[[nodiscard]] static std::size_t slot_of(CrucibleHandle handle) noexcept {
    return handle & crucible::vessel::kSlotIndexMask;
}

// Raises the error of a handle status other than LIVE and gives null.
static PyObject* raise_status(uint32_t handle_status) {
    if (handle_status == CRUCIBLE_HANDLE_FOREIGN_ERROR) {
        std::array<char, kErrorTextBytes> text{};
        uint32_t length = 0;
        static_cast<void>(crucible_dispatch_last_error(text.data(), kErrorTextBytes, &length));
        PyErr_Format(PyExc_RuntimeError, "the replay entry: PyTorch raised an error: %s", text.data());
        return nullptr;
    }
    PyObject* const code = PyLong_FromUnsignedLong(handle_status);
    if (code != nullptr) {
        PyErr_SetObject(state.handle_status_error, code);
        Py_DECREF(code);
    }
    return nullptr;
}

// The handle of an argument, or a Python error.
[[nodiscard]] static bool read_handle(PyObject* value, CrucibleHandle& handle) {
    handle = PyLong_AsUnsignedLongLong(value);
    return !(handle == ~CrucibleHandle{0} && PyErr_Occurred() != nullptr);
}

// The tensors of a tuple into tensors, or false with a Python error: a
// TypeError, or the error of a failed isinstance of an item.  Linear in the
// tuple.
[[nodiscard]] static bool read_tensors(PyObject* tuple, std::vector<at::Tensor>& tensors) {
    if (!PyTuple_Check(tuple)) {
        PyErr_SetString(PyExc_TypeError, "the tensors of a prepare come in a tuple");
        return false;
    }
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(tuple); ++position) {
        const bool is_tensor =
            crucible::vessel::read_thp_variable(PyTuple_GET_ITEM(tuple, position))
                .match(
                    [&tensors](at::Tensor const& tensor) {
                        tensors.push_back(tensor);
                        return true;
                    },
                    [] {
                        PyErr_SetString(PyExc_TypeError, "each item of the tensors of a prepare is a tensor");
                        return false;
                    },
                    [] { return false; });
        if (!is_tensor) return false;
    }
    return true;
}

// True when tuple is a tuple and each of its items passes is_item, else false
// with a TypeError that names what.
template <class IsItem>
[[nodiscard]] static bool is_tuple_of(PyObject* tuple, IsItem is_item, char const* what) {
    if (!PyTuple_Check(tuple)) {
        PyErr_Format(PyExc_TypeError, "the %s come in a tuple", what);
        return false;
    }
    const bool has_other = has_item(tuple, [&](PyObject* item) { return !is_item(item); });
    if (has_other) PyErr_Format(PyExc_TypeError, "an item of the %s has the wrong type", what);
    return !has_other;
}

// True when tuple is a tuple of dicts, else false with a TypeError.
[[nodiscard]] static bool is_dict_tuple(PyObject* tuple) {
    return is_tuple_of(tuple, [](PyObject* dict) { return PyDict_Check(dict) != 0; }, "dicts");
}

// Watches a dict, and gives true with a Python error when the watch fails.
[[nodiscard]] static bool fails_to_watch(PyObject* dict) { return PyDict_Watch(state.watcher, dict) != 0; }

// The result of a prepare: the outcome, the name and the index of the refused
// op (RefusedOp), and whether an op of the plan can draw.  The name is None for
// an outcome that names no op, and for an op that no schema table names.
static PyObject* prepare_result(crucible::vessel::replay::ReplayStatus const& status) {
    PyObject* const can_draw = status.can_draw ? Py_True : Py_False;
    for (const auto& name : crucible::vessel::replay::schema_name_of(status.refused_op.schema_hash))
        return Py_BuildValue("(IsIO)", status.outcome, ::foundation::core::foreign_c_str(name.value()),
                             status.refused_op.index, can_draw);
    return Py_BuildValue("(IOIO)", status.outcome, Py_None, status.refused_op.index, can_draw);
}

// True when item is a pair of a dict and a frozenset: one entry of the
// globals of a prepare.
[[nodiscard]] static bool is_global_pair(PyObject* item) {
    return PyTuple_Check(item) && PyTuple_GET_SIZE(item) == 2 && PyDict_Check(PyTuple_GET_ITEM(item, 0))
        && PyFrozenSet_Check(PyTuple_GET_ITEM(item, 1));
}

// Watches each dict, each globals dict and each type of the pinned state, or
// returns false with a Python error.  Linear in them.
[[nodiscard]] static bool watch_pinned(PyObject* pinned) {
    return !has_item(part_of(pinned, PinnedPart::dicts), fails_to_watch)
        && !has_item(part_of(pinned, PinnedPart::globals),
                     [](PyObject* pair) { return fails_to_watch(PyTuple_GET_ITEM(pair, 0)); })
        && !has_item(part_of(pinned, PinnedPart::types),
                     [](PyObject* type) { return PyType_Watch(state.type_watcher, type) != 0; });
}

// True when tuple is a flat tuple of entries with a count of items each, and
// the first item of each entry passes is_first.  Else false with a TypeError
// that names what.  Linear in the entries.
template <class IsFirst>
[[nodiscard]] static bool is_flat_tuple(PyObject* tuple, std::ptrdiff_t entry_items, IsFirst is_first,
                                        char const* what) {
    if (!PyTuple_Check(tuple) || PyTuple_GET_SIZE(tuple) % entry_items != 0) {
        PyErr_Format(PyExc_TypeError, "the %s come in a flat tuple with %zd items for each", what, entry_items);
        return false;
    }
    const bool is_each = holds_each(PyTuple_GET_SIZE(tuple), entry_items,
                                    [&](std::ptrdiff_t place) { return is_first(PyTuple_GET_ITEM(tuple, place)); });
    if (!is_each) PyErr_Format(PyExc_TypeError, "an item of the %s has the wrong type", what);
    return is_each;
}

// True when item is the pinned state of a prepare: a tuple of the parts, each
// of the shape and with the types of PinnedPart.  Else false with a TypeError.
[[nodiscard]] static bool is_pinned_state(PyObject* item) {
    if (!PyTuple_Check(item) || PyTuple_GET_SIZE(item) != kPinnedParts) {
        PyErr_SetString(PyExc_TypeError, "the pinned state of a prepare is a tuple of six tuples");
        return false;
    }
    return is_dict_tuple(part_of(item, PinnedPart::dicts))
        && is_tuple_of(part_of(item, PinnedPart::globals), is_global_pair, "globals")
        && is_tuple_of(
               part_of(item, PinnedPart::types), [](PyObject* type) { return PyType_Check(type) != 0; }, "types")
        && is_tuple_of(
               part_of(item, PinnedPart::functions), [](PyObject* function) { return PyFunction_Check(function) != 0; },
               "functions")
        && is_flat_tuple(
               part_of(item, PinnedPart::cells), kCellItems, [](PyObject* cell) { return PyCell_Check(cell) != 0; },
               "cells")
        && is_flat_tuple(
               part_of(item, PinnedPart::objects), kObjectItems, [](PyObject* /*object*/) { return true; }, "objects");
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

static PyObject* prepare(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 6 || !PyBool_Check(args[5])) {
        PyErr_SetString(PyExc_TypeError, "prepare takes a handle, the tuple of the pinned state, two tuples of "
                                         "tensors, the object that the forward returned, and a bool that tells "
                                         "whether the forward drew random numbers");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle) || !is_pinned_state(args[1])) return nullptr;
    std::vector<at::Tensor> bound;
    std::vector<at::Tensor> call;
    if (!read_tensors(args[2], bound) || !read_tensors(args[3], call)) return nullptr;
    const std::size_t index = slot_of(handle);
    release_watch(index);
    if (!holds_references(args[1]))
        return prepare_result(crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_STALE});
    if (has_item(args[2], is_subclass_tensor) || has_item(args[3], is_subclass_tensor)
        || has_item(args[3], crucible::vessel::has_own_attributes))
        return prepare_result(crucible::vessel::replay::ReplayStatus{.outcome = CRUCIBLE_REPLAY_BINDING});
    const crucible::vessel::replay::ReplayStatus status =
        crucible::vessel::replay::prepare_replay(handle, bound, call, crucible::vessel::exact_tensor_of(args[4]),
                                                 args[5] == Py_True ? crucible::vessel::replay::ForwardDraws::some
                                                                    : crucible::vessel::replay::ForwardDraws::none);
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(status.handle_status);
    if (status.outcome == CRUCIBLE_REPLAY_DONE) {
        // The plan keeps the pinned state first, so a failed watch below
        // releases each watch that it made.
        state.plans[index] = Py_NewRef(args[1]);
        state.parameter_arguments[index] = parameters_of(call.size(), [items = args[3]](std::size_t position) {
            return PyTuple_GET_ITEM(items, ::fixy::narrow<Py_ssize_t>(position).expect("a position of one call"));
        });
        state.table.keep(handle);
        if (!watch_pinned(args[1])) {
            PyObject* type = nullptr;
            PyObject* value = nullptr;
            PyObject* traceback = nullptr;
            PyErr_Fetch(&type, &value, &traceback);
            release_watch(index);
            static_cast<void>(crucible::vessel::replay::drop_replay(handle));
            PyErr_Restore(type, value, traceback);
            return nullptr;
        }
    }
    return prepare_result(status);
}

// One forward through the plan for a call of Python, whose arguments are the
// handle and the tensors of the forward: the body of replay and of follow.
static PyObject* run_call(PyObject* const* args, Py_ssize_t nargs, crucible::vessel::replay::ReplayUse use) {
    if (nargs < 1) {
        PyErr_SetString(PyExc_TypeError, "a replay takes a handle and the tensor arguments of the forward");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    if (state.table.gate_of(handle) != PlanGate::current) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_STALE);
    if (!holds_references(state.plans[slot_of(handle)])) {
        state.table.note_stale_call();
        return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_STALE);
    }
    const std::size_t count = ::fixy::narrow<std::size_t>(nargs - 1).expect("a count of arguments of one call");
    if (count > kMaxArgs) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
    std::array<at::Tensor, kMaxArgs> tensors{};
    for (std::size_t position = 0; position < count; ++position) {
        PyObject* const argument = args[position + 1];
        at::Tensor const* const tensor = crucible::vessel::plain_tensor_of(argument);
        if (tensor == nullptr || crucible::vessel::has_own_attributes(argument))
            return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
        tensors[position] = *tensor;
    }
    if (parameters_of(count, [args](std::size_t position) { return args[position + 1]; })
        != state.parameter_arguments[slot_of(handle)])
        return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
    at::Tensor result;
    const crucible::vessel::replay::ReplayStatus status = status_of_run(
        crucible::vessel::replay::run_replay(handle, std::span<at::Tensor const>{tensors.data(), count}, use, result));
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(status.handle_status);
    if (status.outcome != CRUCIBLE_REPLAY_DONE) return PyLong_FromUnsignedLong(status.outcome);
    return THPVariable_Wrap(std::move(result));
}

// replay(handle, *args) -> Tensor | int.
static PyObject* replay(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return run_call(args, nargs, crucible::vessel::replay::ReplayUse::answer);
}

// follow(handle, *args) -> Tensor | int.
static PyObject* follow(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return run_call(args, nargs, crucible::vessel::replay::ReplayUse::compare);
}

// is_plain_call(*args) -> bool.  Linear in the arguments.
static PyObject* is_plain_call(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    const bool has_plain_arguments = holds_each(nargs, 1, [args](std::ptrdiff_t position) {
        return !is_subclass_tensor(args[position]) && !crucible::vessel::has_own_attributes(args[position]);
    });
    return PyBool_FromLong(has_plain_arguments && crucible::vessel::replay::has_plain_dispatch_state() ? 1 : 0);
}

// has_plain_classes(*tensors) -> bool.  Linear in the tensors.
static PyObject* has_plain_classes(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    return PyBool_FromLong(
        holds_each(nargs, 1, [args](std::ptrdiff_t position) { return !is_subclass_tensor(args[position]); }) ? 1 : 0);
}

// drop(handle) -> None.
static PyObject* drop(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 1) {
        PyErr_SetString(PyExc_TypeError, "drop takes a handle");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    release_watch(slot_of(handle));
    const uint32_t handle_status = crucible::vessel::replay::drop_replay(handle);
    if (handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(handle_status);
    Py_RETURN_NONE;
}

// counts() -> dict.
static PyObject* counts(PyObject* /*module*/, PyObject* const* /*args*/, Py_ssize_t /*nargs*/) {
    return Py_BuildValue("{s:K,s:K}", "watched_writes", static_cast<unsigned long long>(state.table.watched_writes()),
                         "stale_calls", static_cast<unsigned long long>(state.table.stale_calls()));
}

// Ends the arm of an eager forward: ends the watch of the outputs, unwatches
// each armed dict that no plan watches, and gives the dict and the key of the
// first write, each a new reference, through dict and key, or null for both.
static void end_arm(PyObject*& dict, PyObject*& key) {
    state.armed_outputs.end();
    PyObject* const dicts = state.armed_dicts;
    dict = state.written_dict;
    key = state.written_key;
    state.armed_dicts = nullptr;
    state.written_dict = nullptr;
    state.written_key = nullptr;
    if (dicts == nullptr) return;
    for_each_item(dicts, [](PyObject* watched) { unwatch_dict(watched, state.plans.size()); });
    PyErr_Clear();
    Py_DECREF(dicts);
}

// arm(handle, dicts) -> None: watches the outputs of the ops of the Vigil of
// handle and each dict of the tuple dicts across one eager forward of a bound
// module, and keeps the first write to one of the dicts.
static PyObject* arm(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 2) {
        PyErr_SetString(PyExc_TypeError, "arm takes a handle and a tuple of dicts");
        return nullptr;
    }
    if (state.armed_dicts != nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "arm runs inside an armed forward: disarm the first forward before");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle) || !is_dict_tuple(args[1])) return nullptr;
    const uint32_t handle_status = state.armed_outputs.start(handle);
    if (handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(handle_status);
    state.armed_dicts = Py_NewRef(args[1]);
    if (has_item(args[1], fails_to_watch)) {
        PyObject* const error = PyErr_GetRaisedException();
        PyObject* dict = nullptr;
        PyObject* key = nullptr;
        end_arm(dict, key);
        Py_XDECREF(dict);
        Py_XDECREF(key);
        PyErr_SetRaisedException(error);
        return nullptr;
    }
    Py_RETURN_NONE;
}

// disarm() -> None | tuple: ends the arm, and gives (dict, key) of the first
// write to an armed dict during the forward, or None.
static PyObject* disarm(PyObject* /*module*/, PyObject* const* /*args*/, Py_ssize_t /*nargs*/) {
    PyObject* dict = nullptr;
    PyObject* key = nullptr;
    end_arm(dict, key);
    if (dict == nullptr) Py_RETURN_NONE;
    PyObject* const written = PyTuple_Pack(2, dict, key);
    Py_DECREF(dict);
    Py_DECREF(key);
    return written;
}

// The free of a module object.  The free of the last live one drops each
// plan and each watch, clears the watcher and releases the exception type,
// as the last step of the state.  An earlier free keeps the state, which the
// other module objects still use.
static void free_module(void* /*module*/) {
    if (state.live_modules == 0) return;
    --state.live_modules;
    if (state.live_modules != 0) return;
    PyObject* dict = nullptr;
    PyObject* key = nullptr;
    end_arm(dict, key);
    Py_XDECREF(dict);
    Py_XDECREF(key);
    for (std::size_t index = 0; index < state.plans.size(); ++index)
        release_watch(index);
    crucible::vessel::replay::drop_all_replays();
    if (state.watcher >= 0) static_cast<void>(PyDict_ClearWatcher(state.watcher));
    state.watcher = -1;
    if (state.type_watcher >= 0) static_cast<void>(PyType_ClearWatcher(state.type_watcher));
    state.type_watcher = -1;
    if (state.function_watcher >= 0) static_cast<void>(PyFunction_ClearWatcher(state.function_watcher));
    state.function_watcher = -1;
    Py_CLEAR(state.handle_status_error);
    PyErr_Clear();
}

// The methods of the module.  _PyCFunction_CAST of CPython gives a fast-call
// function the type of the slot of a method.
CRUCIBLE_PROCESS_WIDE inline std::array<PyMethodDef, 11> methods{{
    {"prepare", _PyCFunction_CAST(prepare), METH_FASTCALL,
     "Build the plan of the active region, and watch the pinned dicts."},
    {"replay", _PyCFunction_CAST(replay), METH_FASTCALL,
     "Run one forward through the plan: the output tensor, or the outcome that refused the call."},
    {"follow", _PyCFunction_CAST(follow), METH_FASTCALL,
     "Run one forward through the plan for a compare with the eager forward, which proves the plan."},
    {"is_plain_call", _PyCFunction_CAST(is_plain_call), METH_FASTCALL,
     "Whether a replay can stand for a forward of the arguments on the calling thread."},
    {"has_plain_classes", _PyCFunction_CAST(has_plain_classes), METH_FASTCALL,
     "Whether the class of each tensor is torch.Tensor or torch.nn.Parameter itself."},
    {"drop", _PyCFunction_CAST(drop), METH_FASTCALL, "Drop the plan of a handle and its watch."},
    {"counts", _PyCFunction_CAST(counts), METH_FASTCALL, "The counts of the watched writes and of the stale calls."},
    {"arm", _PyCFunction_CAST(arm), METH_FASTCALL,
     "Watch the outputs of a Vigil and the pinned dicts across one eager forward."},
    {"disarm", _PyCFunction_CAST(disarm), METH_FASTCALL,
     "End the arm, and give the dict and the key of the first write in the forward, or None."},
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
    &free_module,
};

}  // namespace crucible::vessel::replay_module

// The entry that CPython calls at the import of the module.
PyMODINIT_FUNC PyInit__crucible_replay();

PyMODINIT_FUNC PyInit__crucible_replay() {
    namespace replay_module = crucible::vessel::replay_module;
#ifdef Py_GIL_DISABLED
    PyErr_SetString(PyExc_ImportError,
                    "_crucible_replay needs the GIL: its epoch, its watches and the plans of the replay have no lock, "
                    "so a free-threaded interpreter cannot load it");
    return nullptr;
#else
    replay_module::ModuleState& state = replay_module::state;
    // The first live module object registers the three watchers and makes the
    // exception type.  Each later one takes them, so an interpreter gives
    // this library one id of each watcher however often the module execs.
    if (state.live_modules == 0) {
        if (state.watcher < 0) state.watcher = PyDict_AddWatcher(&replay_module::on_dict_event);
        if (state.watcher < 0) return nullptr;
        if (state.type_watcher < 0) state.type_watcher = PyType_AddWatcher(&replay_module::on_type_event);
        if (state.type_watcher < 0) return nullptr;
        if (state.function_watcher < 0)
            state.function_watcher = PyFunction_AddWatcher(&replay_module::on_function_event);
        if (state.function_watcher < 0) return nullptr;
        if (state.handle_status_error == nullptr)
            state.handle_status_error =
                PyErr_NewException("_crucible_replay.HandleStatusError", PyExc_RuntimeError, nullptr);
        if (state.handle_status_error == nullptr) return nullptr;
    }
    PyObject* const module = PyModule_Create(&replay_module::module_def);
    if (module == nullptr) return nullptr;
    // The count goes up before the first DECREF that can free the module, so
    // the free of a refused module object takes back its own count only.
    ++state.live_modules;
    if (PyModule_AddObjectRef(module, "HandleStatusError", state.handle_status_error) != 0) {
        Py_DECREF(module);
        return nullptr;
    }
    return module;
#endif
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
