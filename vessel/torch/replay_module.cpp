// The CPython module _crucible_replay: the hot entries of the replay of a
// region (replay_api.h), called from Python with no ctypes.
//
//   prepare(handle, dicts, globals, types, functions, bound, args)
//           -> (int, str | None)
//       The plan of the active region of the Vigil of handle for the
//       parameters and the buffers bound and the tensor arguments args.  With
//       the outcome DONE, the module watches each dict of the tuple dicts,
//       each dict of the pairs (dict, frozenset of names) of the tuple
//       globals for the names of its set, each type of the tuple types, and
//       each function of the tuple functions: the pinned Python state of the
//       bound module that a replay skips.
//       The second item is the name of the refused op of the outcomes
//       HOST_READ, MUTATES_INPUT and RANDOM.
//   replay(handle, *args) -> Tensor | int
//       One forward through the plan: the first output of the last op, or
//       the CRUCIBLE_REPLAY_* outcome that refused the call and ran no op.
//       An argument whose isinstance with torch.Tensor fails raises its
//       error, as THPVariable_Check of PyTorch.
//   drop(handle) -> None
//       Drops the plan of handle and its watch.
//   counts() -> dict
//       watched_writes, the events of the watched dicts, and stale_calls, the
//       calls that a watched write sent to the eager path.
//   arm(dicts) -> None, disarm() -> None | (dict, key)
//       Watch the pinned dicts across one eager forward that can build a
//       plan, and give the first write to one of them in that forward.  A
//       replay runs no Python of the forward, so a forward that writes its
//       own pinned state would replay with a stale state: the wrap refuses
//       such a module for good.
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

}  // namespace crucible::vessel::replay_module

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[replay-module]: the replay module gives the replay entries to CPython")

namespace crucible::vessel::replay_module {

// The most tensor arguments of a replayed forward.  A call with more runs
// eagerly with the outcome BINDING.
inline constexpr std::size_t kMaxArgs = 8;

// The bytes of the text of an error of PyTorch that a RuntimeError carries.
inline constexpr uint32_t kErrorTextBytes = 512;

// The watch of the plan of one Vigil slot: the tuple of the watched dicts,
// the tuple of the watched globals, each a pair of a dict and the frozenset
// of the names that a forward reads in it, the tuple of the watched types,
// and the tuple of the watched functions, each a strong reference, or null.
// The WatchTable of the state keeps the handle and the epoch of its prepare.
struct PlanWatch {
    PyObject* dicts = nullptr;
    PyObject* globals = nullptr;
    PyObject* types = nullptr;
    PyObject* functions = nullptr;
};

// The state of the module: the id of its dict watcher, of its type watcher
// and of its function watcher, the count of the live module objects, the
// table of the epochs and the counts, the watch of each Vigil slot, and the
// exception type of a refused handle.  The GIL guards each field.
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
    std::array<PlanWatch, crucible::vessel::kVigilSlots> plans{};
    PyObject* handle_status_error = nullptr;
    // The arm of an eager forward (arm and disarm): the tuple of the dicts
    // that it watches, a strong reference or null, and the first dict of
    // the tuple that an event changed, with the key of the event, each a
    // strong reference or null.
    PyObject* armed_dicts = nullptr;
    PyObject* written_dict = nullptr;
    PyObject* written_key = nullptr;
};

CRUCIBLE_PROCESS_WIDE inline constinit ModuleState state{};

// True when is_item holds for an item of the tuple.  The walk stops at the
// first such item.  Linear in the tuple.
template <class IsItem>
[[nodiscard]] static bool has_item(PyObject* tuple, IsItem&& is_item) {
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(tuple); ++position) {
        if (is_item(PyTuple_GET_ITEM(tuple, position))) return true;
    }
    return false;
}

// Body on each item of the tuple, in order.  Linear in the tuple.
template <class Body>
static void for_each_item(PyObject* tuple, Body&& body) {
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(tuple); ++position)
        body(PyTuple_GET_ITEM(tuple, position));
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
    for (PlanWatch const& watch : state.plans) {
        if (watch.dicts != nullptr && holds_object(watch.dicts, dict)) return false;
        if (watch.globals == nullptr) continue;
        for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(watch.globals); ++position) {
            PyObject* const pair = PyTuple_GET_ITEM(watch.globals, position);
            if (PyTuple_GET_ITEM(pair, 0) != dict) continue;
            is_global = true;
            const int contains = PySet_Contains(PyTuple_GET_ITEM(pair, 1), key);
            if (contains < 0) PyErr_Clear();
            if (contains != 0) return false;
        }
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
    for (PlanWatch const& watch : state.plans) {
        if (watch.functions == nullptr || !holds_object(watch.functions, &function->ob_base)) continue;
        state.table.bump();
        return 0;
    }
    return 0;
}

// True when another plan than the one at skip watches object: as a dict, as
// a globals dict or as a type.  Linear in the plans and their tuples.
[[nodiscard]] static bool is_watched_elsewhere(PyObject* object, std::size_t skip) {
    for (std::size_t index = 0; index < state.plans.size(); ++index) {
        if (index == skip) continue;
        PlanWatch const& watch = state.plans[index];
        if ((watch.dicts != nullptr && holds_object(watch.dicts, object))
            || (watch.globals != nullptr && holds_global(watch.globals, object))
            || (watch.types != nullptr && holds_object(watch.types, object)))
            return true;
    }
    return false;
}

// Unwatches the dict that no plan other than the one at index watches.
static void unwatch_dict(PyObject* dict, std::size_t index) {
    if (!is_watched_elsewhere(dict, index)) static_cast<void>(PyDict_Unwatch(state.watcher, dict));
}

// Ends the watch of the plan at index: unwatches each of its dicts, globals
// dicts and types that no other plan watches, and releases its four tuples.
// The function watcher reads the tuples of the plans, so the release of the
// tuple of functions ends their watch.
static void release_watch(std::size_t index) {
    PlanWatch& watch = state.plans[index];
    PyObject* const dicts = watch.dicts;
    PyObject* const globals = watch.globals;
    PyObject* const types = watch.types;
    PyObject* const functions = watch.functions;
    watch = PlanWatch{};
    state.table.forget(index);
    Py_XDECREF(functions);
    if (dicts != nullptr) {
        for_each_item(dicts, [index](PyObject* dict) { unwatch_dict(dict, index); });
        Py_DECREF(dicts);
    }
    if (globals != nullptr) {
        for_each_item(globals, [index](PyObject* pair) { unwatch_dict(PyTuple_GET_ITEM(pair, 0), index); });
        Py_DECREF(globals);
    }
    if (types != nullptr) {
        for_each_item(types, [index](PyObject* type) {
            if (!is_watched_elsewhere(type, index)) static_cast<void>(PyType_Unwatch(state.type_watcher, type));
        });
        Py_DECREF(types);
    }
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
        PyErr_Format(PyExc_TypeError, "the %s of a prepare come in a tuple", what);
        return false;
    }
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(tuple); ++position) {
        if (!is_item(PyTuple_GET_ITEM(tuple, position))) {
            PyErr_Format(PyExc_TypeError, "an item of the %s of a prepare has the wrong type", what);
            return false;
        }
    }
    return true;
}

// The result of a prepare: the outcome, and the name of the refused op for
// the outcomes HOST_READ, MUTATES_INPUT and RANDOM, else None.
static PyObject* prepare_result(crucible::vessel::replay::ReplayStatus const& status) {
    const auto outcome = static_cast<unsigned long>(status.outcome);
    if (status.refused_op.raw() != 0) {
        for (const auto& name : crucible::vessel::replay::schema_name_of(status.refused_op))
            return Py_BuildValue("(ks)", outcome, ::foundation::core::foreign_c_str(name.value()));
    }
    return Py_BuildValue("(kO)", outcome, Py_None);
}

// True when item is a pair of a dict and a frozenset: one entry of the
// globals of a prepare.
[[nodiscard]] static bool is_global_pair(PyObject* item) {
    return PyTuple_Check(item) && PyTuple_GET_SIZE(item) == 2 && PyDict_Check(PyTuple_GET_ITEM(item, 0))
        && PyFrozenSet_Check(PyTuple_GET_ITEM(item, 1));
}

static PyObject* prepare(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 7) {
        PyErr_SetString(PyExc_TypeError,
                        "prepare takes a handle, a tuple of dicts, a tuple of globals, a tuple of types, a tuple of "
                        "functions, and two tuples of tensors");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    PyObject* const dicts = args[1];
    PyObject* const globals = args[2];
    PyObject* const types = args[3];
    PyObject* const functions = args[4];
    if (!is_tuple_of(dicts, [](PyObject* item) { return PyDict_Check(item) != 0; }, "dicts")) return nullptr;
    if (!is_tuple_of(globals, is_global_pair, "globals")) return nullptr;
    if (!is_tuple_of(types, [](PyObject* item) { return PyType_Check(item) != 0; }, "types")) return nullptr;
    if (!is_tuple_of(functions, [](PyObject* item) { return PyFunction_Check(item) != 0; }, "functions"))
        return nullptr;
    std::vector<at::Tensor> bound;
    std::vector<at::Tensor> call;
    if (!read_tensors(args[5], bound) || !read_tensors(args[6], call)) return nullptr;
    const std::size_t index = slot_of(handle);
    release_watch(index);
    const crucible::vessel::replay::ReplayStatus status = crucible::vessel::replay::prepare_replay(handle, bound, call);
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(status.handle_status);
    if (status.outcome == CRUCIBLE_REPLAY_DONE) {
        // The plan keeps the four tuples first, so a failed watch below
        // releases each watch that it made.
        Py_INCREF(dicts);
        Py_INCREF(globals);
        Py_INCREF(types);
        Py_INCREF(functions);
        state.plans[index] = PlanWatch{.dicts = dicts, .globals = globals, .types = types, .functions = functions};
        state.table.keep(handle);
        bool is_watched = true;
        for (Py_ssize_t position = 0; is_watched && position < PyTuple_GET_SIZE(dicts); ++position)
            is_watched = PyDict_Watch(state.watcher, PyTuple_GET_ITEM(dicts, position)) == 0;
        for (Py_ssize_t position = 0; is_watched && position < PyTuple_GET_SIZE(globals); ++position)
            is_watched = PyDict_Watch(state.watcher, PyTuple_GET_ITEM(PyTuple_GET_ITEM(globals, position), 0)) == 0;
        for (Py_ssize_t position = 0; is_watched && position < PyTuple_GET_SIZE(types); ++position)
            is_watched = PyType_Watch(state.type_watcher, PyTuple_GET_ITEM(types, position)) == 0;
        if (!is_watched) {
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

// replay(handle, *args) -> Tensor | int.
static PyObject* replay(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs < 1) {
        PyErr_SetString(PyExc_TypeError, "replay takes a handle and the tensor arguments of the forward");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    if (state.table.gate_of(handle) != PlanGate::current) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_STALE);
    const std::size_t count = ::fixy::narrow<std::size_t>(nargs - 1).expect("a count of arguments of one call");
    if (count > kMaxArgs) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
    std::array<at::Tensor, kMaxArgs> tensors{};
    for (std::size_t position = 0; position < count; ++position) {
        // The refusal of an argument: the outcome BINDING for an object that
        // is no tensor, or null with the error of a failed isinstance.
        PyObject* refusal = nullptr;
        const bool is_tensor = crucible::vessel::read_thp_variable(args[position + 1])
                                   .match(
                                       [&tensors, position](at::Tensor const& tensor) {
                                           tensors[position] = tensor;
                                           return true;
                                       },
                                       [&refusal] {
                                           refusal = PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
                                           return false;
                                       },
                                       [] { return false; });
        if (!is_tensor) return refusal;
    }
    at::Tensor result;
    const crucible::vessel::replay::ReplayStatus status =
        crucible::vessel::replay::run_replay(handle, std::span<at::Tensor const>{tensors.data(), count}, result);
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(status.handle_status);
    if (status.outcome != CRUCIBLE_REPLAY_DONE) return PyLong_FromUnsignedLong(status.outcome);
    return THPVariable_Wrap(std::move(result));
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

// Ends the arm of an eager forward: unwatches each armed dict that no plan
// watches, and gives the dict and the key of the first write, each a new
// reference, through dict and key, or null for both.
static void end_arm(PyObject*& dict, PyObject*& key) {
    PyObject* const dicts = state.armed_dicts;
    dict = state.written_dict;
    key = state.written_key;
    state.armed_dicts = nullptr;
    state.written_dict = nullptr;
    state.written_key = nullptr;
    if (dicts == nullptr) return;
    for_each_item(dicts, [](PyObject* watched) {
        if (!is_watched_elsewhere(watched, state.plans.size()))
            static_cast<void>(PyDict_Unwatch(state.watcher, watched));
    });
    PyErr_Clear();
    Py_DECREF(dicts);
}

// arm(dicts) -> None: watches each dict of the tuple dicts across one eager
// forward of a bound module, and keeps the first write to one of them.
static PyObject* arm(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 1 || !PyTuple_Check(args[0])) {
        PyErr_SetString(PyExc_TypeError, "arm takes a tuple of dicts");
        return nullptr;
    }
    if (state.armed_dicts != nullptr) {
        PyErr_SetString(PyExc_RuntimeError, "arm runs inside an armed forward: disarm the first forward before");
        return nullptr;
    }
    PyObject* const dicts = args[0];
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
        PyObject* const dict = PyTuple_GET_ITEM(dicts, position);
        if (!PyDict_Check(dict)) {
            PyErr_SetString(PyExc_TypeError, "each item of the dicts of an arm is a dict");
            return nullptr;
        }
        if (PyDict_Watch(state.watcher, dict) != 0) return nullptr;
    }
    state.armed_dicts = Py_NewRef(dicts);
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
CRUCIBLE_PROCESS_WIDE inline std::array<PyMethodDef, 7> methods{{
    {"prepare", _PyCFunction_CAST(prepare), METH_FASTCALL,
     "Build the plan of the active region, and watch the pinned dicts."},
    {"replay", _PyCFunction_CAST(replay), METH_FASTCALL,
     "Run one forward through the plan: the output tensor, or the outcome that refused the call."},
    {"drop", _PyCFunction_CAST(drop), METH_FASTCALL, "Drop the plan of a handle and its watch."},
    {"counts", _PyCFunction_CAST(counts), METH_FASTCALL, "The counts of the watched writes and of the stale calls."},
    {"arm", _PyCFunction_CAST(arm), METH_FASTCALL, "Watch the pinned dicts across one eager forward."},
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
