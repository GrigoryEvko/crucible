// The CPython module _crucible_replay: the hot entries of the replay of a
// region (replay_api.h), called from Python with no ctypes.
//
//   prepare(handle, dicts, bound, args) -> int
//       The plan of the active region of the Vigil of handle for the
//       parameters and the buffers bound and the tensor arguments args.  With
//       the outcome DONE, the module watches each dict of the tuple dicts:
//       the pinned Python state of the bound module that a replay skips.
//   replay(handle, *args) -> Tensor | int
//       One forward through the plan: the first output of the last op, or
//       the CRUCIBLE_REPLAY_* outcome that refused the call and ran no op.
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
// The watch: one dict watcher of the process with one callback.  Each event
// of a watched dict (a write, a delete, a clear, a clone, a free) bumps one
// epoch.  A plan keeps the epoch of its prepare, so a replay after a write to
// any pinned dict gives STALE, and the wrap runs the forward eagerly as the
// verify of the next plan.  The module holds a strong reference of each
// watched dict, so no watched dict is freed while a plan holds it.  A
// submodule removed from _modules drops the plan through the write to that
// dict.
//
// The module assumes the GIL: the epoch, the watches and the plans have no
// lock.  A free-threaded interpreter refuses the import.  A refused handle
// raises HandleStatusError with the CRUCIBLE_HANDLE_* status, and an error of
// PyTorch raises RuntimeError with its text.  The free of the module drops
// each plan and each watch, so no reference outlives the interpreter.

#include <Python.h>

#include "dispatch_api.h"
#include "replay_api.h"
#include "vessel_api.h"
#include "vigil_handles.h"

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <fixy/Core.h>

#include <torch/csrc/autograd/python_variable.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI: the replay module gives the replay entries to CPython")

namespace crucible::vessel::replay_module {

// The most tensor arguments of a replayed forward.  A call with more runs
// eagerly with the outcome BINDING.
inline constexpr std::size_t kMaxArgs = 8;

// The bytes of the text of an error of PyTorch that a RuntimeError carries.
inline constexpr uint32_t kErrorTextBytes = 512;

// The watch of the plan of one Vigil slot: its handle, the epoch of its
// prepare, and the tuple of the watched dicts, a strong reference, or null.
struct PlanWatch {
    CrucibleHandle handle = 0;
    uint64_t epoch = 0;
    PyObject* dicts = nullptr;
};

// The state of the module: the id of its dict watcher, the count of the live
// module objects, the epoch, the counts, the watch of each Vigil slot, and
// the exception type of a refused handle.  The GIL guards each field.
//
// The state belongs to the process, not to one module object: each exec of
// the module from this library, such as a second module_from_spec of its
// path, gives a new module object over the same state.  The dict watcher is
// a resource of the interpreter, which gives an interpreter only a few ids,
// so the first exec registers it and each later exec takes the same id.  The
// free of the last live module object drops the plans and the watches and
// clears the watcher.
struct ModuleState {
    int watcher = -1;
    uint32_t live_modules = 0;
    uint64_t epoch = 1;
    uint64_t watched_writes = 0;
    uint64_t stale_calls = 0;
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

// True when the tuple dicts holds dict.  Linear in the tuple.
[[nodiscard]] static bool holds_dict(PyObject* dicts, PyObject* dict) {
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
        if (PyTuple_GET_ITEM(dicts, position) == dict) return true;
    }
    return false;
}

// The callback of the dict watcher: each event of a watched dict bumps the
// epoch, so each plan is stale.  While an eager forward is armed, the first
// event of an armed dict keeps the dict and the key.  An event with no key,
// such as a clear, keeps None.
static int on_dict_event(PyDict_WatchEvent /*event*/, PyObject* dict, PyObject* key, PyObject* /*value*/) {
    ++state.epoch;
    ++state.watched_writes;
    if (state.armed_dicts != nullptr && state.written_dict == nullptr && holds_dict(state.armed_dicts, dict)) {
        state.written_dict = Py_NewRef(dict);
        state.written_key = Py_NewRef(key == nullptr ? Py_None : key);
    }
    return 0;
}

// True when another plan than the one at skip watches dict.  Linear in the
// plans and their dicts.
[[nodiscard]] static bool is_watched_elsewhere(PyObject* dict, std::size_t skip) {
    for (std::size_t index = 0; index < state.plans.size(); ++index) {
        PyObject* const dicts = state.plans[index].dicts;
        if (index != skip && dicts != nullptr && holds_dict(dicts, dict)) return true;
    }
    return false;
}

// Ends the watch of the plan at index: unwatches each of its dicts that no
// other plan watches, and releases its tuple.
static void release_watch(std::size_t index) {
    PlanWatch& watch = state.plans[index];
    PyObject* const dicts = watch.dicts;
    watch = PlanWatch{};
    if (dicts == nullptr) return;
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
        PyObject* const dict = PyTuple_GET_ITEM(dicts, position);
        if (!is_watched_elsewhere(dict, index)) static_cast<void>(PyDict_Unwatch(state.watcher, dict));
    }
    PyErr_Clear();
    Py_DECREF(dicts);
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

// The tensors of a tuple into tensors, or false with a TypeError.  Linear in
// the tuple.
[[nodiscard]] static bool read_tensors(PyObject* tuple, std::vector<at::Tensor>& tensors) {
    if (!PyTuple_Check(tuple)) {
        PyErr_SetString(PyExc_TypeError, "the tensors of a prepare come in a tuple");
        return false;
    }
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(tuple); ++position) {
        PyObject* const item = PyTuple_GET_ITEM(tuple, position);
        if (!THPVariable_Check(item)) {
            PyErr_SetString(PyExc_TypeError, "each item of the tensors of a prepare is a tensor");
            return false;
        }
        tensors.push_back(THPVariable_Unpack(item));
    }
    return true;
}

// prepare(handle, dicts, bound, args) -> int.
static PyObject* prepare(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 4) {
        PyErr_SetString(PyExc_TypeError, "prepare takes a handle, a tuple of dicts, and two tuples of tensors");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    PyObject* const dicts = args[1];
    if (!PyTuple_Check(dicts)) {
        PyErr_SetString(PyExc_TypeError, "the dicts of a prepare come in a tuple");
        return nullptr;
    }
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
        if (!PyDict_Check(PyTuple_GET_ITEM(dicts, position))) {
            PyErr_SetString(PyExc_TypeError, "each item of the dicts of a prepare is a dict");
            return nullptr;
        }
    }
    std::vector<at::Tensor> bound;
    std::vector<at::Tensor> call;
    if (!read_tensors(args[2], bound) || !read_tensors(args[3], call)) return nullptr;
    const std::size_t index = slot_of(handle);
    release_watch(index);
    const crucible::vessel::replay::ReplayStatus status = crucible::vessel::replay::prepare_replay(handle, bound, call);
    if (status.handle_status != CRUCIBLE_HANDLE_LIVE) return raise_status(status.handle_status);
    if (status.outcome == CRUCIBLE_REPLAY_DONE) {
        for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
            if (PyDict_Watch(state.watcher, PyTuple_GET_ITEM(dicts, position)) != 0) {
                static_cast<void>(crucible::vessel::replay::drop_replay(handle));
                return nullptr;
            }
        }
        Py_INCREF(dicts);
        state.plans[index] = PlanWatch{.handle = handle, .epoch = state.epoch, .dicts = dicts};
    }
    return PyLong_FromUnsignedLong(status.outcome);
}

// replay(handle, *args) -> Tensor | int.
static PyObject* replay(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs < 1) {
        PyErr_SetString(PyExc_TypeError, "replay takes a handle and the tensor arguments of the forward");
        return nullptr;
    }
    CrucibleHandle handle = 0;
    if (!read_handle(args[0], handle)) return nullptr;
    PlanWatch const& watch = state.plans[slot_of(handle)];
    if (watch.handle != handle || watch.dicts == nullptr) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_STALE);
    if (watch.epoch != state.epoch) {
        ++state.stale_calls;
        return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_STALE);
    }
    const std::size_t count = ::fixy::narrow<std::size_t>(nargs - 1).expect("a count of arguments of one call");
    if (count > kMaxArgs) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
    std::array<at::Tensor, kMaxArgs> tensors{};
    for (std::size_t position = 0; position < count; ++position) {
        PyObject* const item = args[position + 1];
        if (!THPVariable_Check(item)) return PyLong_FromUnsignedLong(CRUCIBLE_REPLAY_BINDING);
        tensors[position] = THPVariable_Unpack(item);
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
    return Py_BuildValue("{s:K,s:K}", "watched_writes", static_cast<unsigned long long>(state.watched_writes),
                         "stale_calls", static_cast<unsigned long long>(state.stale_calls));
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
    for (Py_ssize_t position = 0; position < PyTuple_GET_SIZE(dicts); ++position) {
        PyObject* const watched = PyTuple_GET_ITEM(dicts, position);
        if (!is_watched_elsewhere(watched, state.plans.size()))
            static_cast<void>(PyDict_Unwatch(state.watcher, watched));
    }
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
    // The first live module object registers the watcher and makes the
    // exception type.  Each later one takes them, so an interpreter gives
    // this library one watcher id however often the module execs.
    if (state.live_modules == 0) {
        if (state.watcher < 0) state.watcher = PyDict_AddWatcher(&replay_module::on_dict_event);
        if (state.watcher < 0) return nullptr;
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
