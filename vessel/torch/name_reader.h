#pragma once

// The reader of the names that a traced forward asks of its tensors.
//
// Python reads each attribute of an object through one slot of its class,
// tp_getattro.  C code does the same, such as operator.attrgetter and getattr.
// So for the time of a traced forward, the reader puts a slot of its own into
// torch.Tensor and into each class that derives from it.  Its slot tells the
// trace each name that the table of the known names does not hold, and then it
// calls the first slot, so the value and the error are the same.
//
// CPython specializes the bytecode of a read for the version tag of a class,
// and such a read asks no slot.  So the reader also gives each class another tag
// for that time.  A specialized read then finds a foreign tag and asks the slot.
// A write of the slot through Python would do the same, but it takes one of the
// 1000 tags that a class gets in its life, and it calls the type watchers, which
// end each plan of the process.
//
// These rules hold for the tags:
//
// - Each trace gives each class a fresh tag.  A class of the reader takes it from
//   CPython (take_fresh_tag), whose tags only go up.  So bytecode that CPython
//   specialized in one trace is never valid again, also when a program changes
//   the class between two traces.
// - The first tag goes back only when the tag of the trace still stands.  A
//   change of the class in the trace calls the type watchers and clears the tag.
//   The old bytecode must then stay invalid, so the class gets no tag.
// - CPython keeps a table from a tag to its class, and it clears the entry of the
//   tag that a class holds at a change or at its end.  It does not know that the
//   reader took the first tag away.  So after a change in a trace, the end gives
//   the class the first tag for a moment and tells CPython of a change.  Else the
//   table would hold the address of the class after its end.
//
// A class that derives from torch.Tensor holds its own copy of the slot and its
// own tag.  CPython gives a class that a forward makes the slot of object, and a
// write of __getattribute__ gives a class another slot.  A class with such a
// method also takes a simpler slot at its first read.  So the end of a trace
// looks at each class.  When one does not hold the slot of the reader, the trace
// did not see each name (end_names).  Python frees a class only in a garbage
// collection, so the trace looks at the start of each collection too
// (see_classes).  A trace that starts while others run gives such a class the
// slot, and each other one then counts as one that missed a name.
//
// Three reads of a tensor ask no slot: the __get__ of a descriptor of the class,
// an attribute of super(), and object.__getattribute__.  The pins judge these by
// the calls and by the code (ForwardTrace of replay_pins.py).
//
// The reader has a limit.  An extension can give a class a slot of C code that reads
// through the slot of its base.  When that class exists before the trace, both classes
// hold the slot of the reader.  The read of the base then comes back with the same
// object, the reader calls the first slot of its class again, and the recursion has no
// end.  A slot of Python code, such as __getattribute__, does not do that, because it
// calls the function of the base and not its slot.
//
// The GIL guards the state, and a cell holds it (GilCell of gil_cell.h).  A frame
// of the cell only reads and writes the rows of the traces, the list of the
// classes and the fields of a class.  Each call of CPython stands between two
// frames, because it can run other code: the function of a trace, the hash of a
// name, a type watcher, and the end of an object.  That code can start and end
// traces too, so each frame asks again whether the row of its trace still stands
// (trace_book.h).
//
// An op of PyTorch releases the GIL, so another thread can
// read a tensor during a trace.  Its reads go to the first slot, and no trace of
// another thread hears of them.  Two traces of one thread, one inside the other,
// both hear of a name.  A fork in a trace gives a child with one thread, and the
// child ends each trace at once (end_all_names), so its classes are as before.
//
// Each trace has a key, which its owner selects before the start.  So the owner can
// end the trace also when an error, such as one of a signal handler, comes between
// the start and the next line of the owner.
//
// A read in a trace looks for the class in a list, so it is linear in the classes
// that derive from torch.Tensor.  The state belongs to the process.  CPython
// refuses the import of the replay module in an isolated interpreter, and a
// program must not use it in a second interpreter that shares the GIL.
//
// The reader writes two public fields of PyTypeObject, for which CPython has no
// function.  So it works for the versions of CPython that is_known_python
// tells, and the pins go by the names of the code for each other one.

#include <Python.h>

#include "gil_cell.h"
#include "places.h"
#include "thp_variable.h"
#include "trace_book.h"

#include <foundation/Quarantine.h>
#include <foundation/core/Immortal.h>
#include <fixy/Core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <forward_list>
#include <utility>

namespace crucible::vessel::name_reader {

// The version 3.14 in the form of PY_VERSION_HEX with no patch number.
inline constexpr uint64_t kKnownPython = 0x030E;

// True for the versions of CPython whose fields and whose specialized bytecode
// the test test_name_reader.py covers: the one of the headers and the one of the
// process.
[[nodiscard]] constexpr bool is_known_python(uint64_t headers, uint64_t process) noexcept {
    return (headers >> 16) == kKnownPython && (process >> 16) == kKnownPython;
}

// The tags of one class around a trace: the first one, and the one of the trace,
// or 0 for a class to which CPython gives no tag.
struct TraceTags {
    uint32_t first = 0;
    uint32_t trace = 0;

    // The tag that the class holds in the trace.
    [[nodiscard]] constexpr uint32_t in_trace() const noexcept { return trace != 0 ? trace : first; }

    // Gives the class its first tag back at the end of the trace.  tag is the one
    // that it holds.  After a change of the class, forget() tells CPython of a
    // change with each of the two tags, so the class ends with no tag, and the
    // table of CPython holds it at no place.
    template <class Forget>
    constexpr void put_back(uint32_t& tag, Forget&& forget) const {
        const bool has_stood = tag == in_trace();
        if (!has_stood) forget();
        tag = first;
        if (!has_stood) forget();
    }
};

// The tags of a class that holds a tag and gets the one of a trace.
[[nodiscard]] constexpr TraceTags tags_around(uint32_t first, uint32_t trace) noexcept {
    return TraceTags{.first = first, .trace = trace};
}

// Fills a holder of a static object one time.  False when it stays empty.
template <class Holder>
[[nodiscard]] bool fill_once(Holder& holder) {
    if (!holder.is_filled()) static_cast<void>(holder.fill());
    return holder.is_filled();
}

}  // namespace crucible::vessel::name_reader

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[name-reader](downcast): the reader stands in a slot of the classes of CPython.  Each cast is between the struct of a class and the object of the same class")

namespace crucible::vessel::name_reader {

// The slot of the reader, which CPython calls for a read of an attribute.
static PyObject* read_name(GilHeld const& gil, PyObject* object, PyObject* name);
static constexpr getattrofunc kReaderSlot = gil_entry<&read_name>;

// A class with the slot of the reader and with the tag of a trace, as a strong
// reference, and the two fields that it had before.
struct HeldClass {
    PyTypeObject* type = nullptr;
    getattrofunc first_slot = nullptr;
    TraceTags tags{};
};
using HeldClasses = std::forward_list<HeldClass>;

// The objects of one trace: the frozenset of the known names, and the function of
// Python that takes a tensor and another name, both strong references.
struct TraceObjects {
    PyObject* known = nullptr;
    PyObject* on_name = nullptr;
};

// The owner of two such references.  The end of a function can run code of a program,
// so an owner ends where no frame of the reader is open.
class OwnedObjects {
public:
    // Takes the references out of objects, which holds none after that.
    explicit OwnedObjects(TraceObjects&& objects) noexcept : objects_{std::exchange(objects, TraceObjects{})} {}
    OwnedObjects(OwnedObjects&& other) noexcept : objects_{std::exchange(other.objects_, TraceObjects{})} {}
    OwnedObjects(OwnedObjects const&) = delete("one owner drops the references");
    OwnedObjects& operator=(OwnedObjects const&) = delete("one owner drops the references");
    OwnedObjects& operator=(OwnedObjects&&) = delete("one owner drops the references");
    ~OwnedObjects() {
        Py_XDECREF(objects_.known);
        Py_XDECREF(objects_.on_name);
    }

    [[nodiscard]] TraceObjects get() const noexcept { return objects_; }

private:
    TraceObjects objects_{};
};

// A trace that hears a name, and a trace whose row is gone.  Each has its own
// references of the objects, so they live when the trace ends before the walk over
// it (tell_each and end_each of trace_book.h).
struct ToldTrace {
    TraceName trace{};
    OwnedObjects objects;
};
struct EndedTrace {
    ClosedTrace trace{};
    OwnedObjects objects;
};

struct ReaderState {
    TraceBook book{};
    // The objects of the trace at each place of the book.
    std::array<TraceObjects, kMaxTraces> objects{};
    // The latest class is the first one, and a class can stand in the list two
    // times: a program can write the slot of a held class, and a later trace holds
    // it again.  The end of the last trace takes each one out.
    ::foundation::core::Immortal<HeldClasses> classes{};
    // The class that takes the tags from CPython, or null.  It lives to the end
    // of the process.
    PyTypeObject* tag_source = nullptr;
};
CRUCIBLE_PROCESS_WIDE inline constinit GilCell<ReaderState> reader{};

// Two more strong references.
[[nodiscard]] static TraceObjects hold_objects(TraceObjects const& objects) noexcept {
    return TraceObjects{.known = Py_XNewRef(objects.known), .on_name = Py_XNewRef(objects.on_name)};
}

// The first slot of the nearest held class in the line of the bases of a type.  A type
// with no held base has its own slot, and the one of object when it holds the slot of
// the reader.  The trace of a read can end while it hears the name, and then no class is
// held, and the type has its first slot back.  Linear in the held classes and in the
// bases.
[[nodiscard]] static getattrofunc first_slot_in(HeldClasses const& classes, PyTypeObject* type) noexcept {
    for (PyTypeObject* base = type; base != nullptr; base = base->tp_base) {
        for (HeldClass const& held : classes) {
            if (held.type == base) return held.first_slot;
        }
    }
    return type->tp_getattro == kReaderSlot ? PyObject_GenericGetAttr : type->tp_getattro;
}

// The same for a read of an object of the type.
[[nodiscard]] static getattrofunc first_slot_of(GilHeld const& gil, PyTypeObject* type) noexcept {
    return reader.with(gil,
                       [type](ReaderState const& state) noexcept { return first_slot_in(*state.classes.get(), type); });
}

// Calls the function of a trace for a name that code asks of object, unless the
// name is a known one.  The events of sys.monitoring rest for that time.  False with
// an error of Python.
[[nodiscard]] static bool call_on_name(TraceObjects const& objects, PyObject* object, PyObject* name) {
    if (PySet_Contains(objects.known, name) != 0) return PyErr_Occurred() == nullptr;
    PyThreadState* const thread = PyThreadState_Get();
    PyObject* const args[] = {object, name};
    PyThreadState_EnterTracing(thread);
    PyObject* const told = PyObject_Vectorcall(objects.on_name, args, 2, nullptr);
    PyThreadState_LeaveTracing(thread);
    Py_XDECREF(told);
    return told != nullptr;
}

// The next trace of a thread that hears a name (TraceBook::start_tell).
[[nodiscard]] static ::fixy::Option<ToldTrace> start_tell(GilHeld const& gil, TraceThread thread,
                                                          TraceNumber after) noexcept {
    return reader.with(gil, [thread, after](ReaderState& state) noexcept {
        return state.book.start_tell(thread, after).map([&objects = state.objects](TraceName trace) noexcept {
            return ToldTrace{.trace = trace, .objects = OwnedObjects{hold_objects(objects[trace.place.raw()])}};
        });
    });
}

// Takes the mark of start_tell away.  The function of the trace can end the trace, and
// another thread can do that while the function runs.  False then.
[[nodiscard]] static bool end_tell(GilHeld const& gil, ToldTrace const& told) noexcept {
    return reader.with(gil, [trace = told.trace](ReaderState& state) noexcept { return state.book.end_tell(trace); });
}

static PyObject* read_name(GilHeld const& gil, PyObject* object, PyObject* name) {
    const TraceThread thread{PyThread_get_thread_ident()};
    const bool is_told =
        tell_each([&gil, thread](TraceNumber after) noexcept { return start_tell(gil, thread, after); },
                  [object, name](ToldTrace const& told) { return call_on_name(told.objects.get(), object, name); },
                  [&gil](ToldTrace const& told) noexcept { return end_tell(gil, told); });
    return is_told ? first_slot_of(gil, Py_TYPE(object))(object, name) : nullptr;
}

// The class that takes the tags from CPython, or null.
[[nodiscard]] static PyTypeObject* tag_source_of(GilHeld const& gil) noexcept {
    return reader.with(gil, [](ReaderState const& state) noexcept { return state.tag_source; });
}

// Makes another class that takes the tags, and gives it, or null with an error of
// Python.
[[nodiscard]] static PyTypeObject* renew_tag_source(GilHeld const& gil) {
    PyType_Slot slots[] = {{0, nullptr}};
    PyType_Spec spec{"_crucible_replay.TagSource", 0, 0, Py_TPFLAGS_DEFAULT, slots};
    PyTypeObject* const made = _PyType_CAST(PyType_FromSpec(&spec));
    Py_XDECREF(reader.with(gil, [made](ReaderState& state) noexcept { return std::exchange(state.tag_source, made); }));
    return tag_source_of(gil);
}

// A tag that no class has and that no class gets later, or 0 with an error of
// Python when CPython gives none.  A class of the reader asks CPython for a tag,
// and it gives the tag up at once.  After its 1000 tags, another class takes its
// place.
[[nodiscard]] static uint32_t take_fresh_tag(GilHeld const& gil) {
    PyTypeObject* source = tag_source_of(gil);
    if (source == nullptr || PyUnstable_Type_AssignVersionTag(source) == 0) {
        source = renew_tag_source(gil);
        if (source == nullptr) return 0;
        if (PyUnstable_Type_AssignVersionTag(source) == 0)
            PyErr_SetString(PyExc_RuntimeError, "CPython gives no version tag to a class");
    }
    const uint32_t tag = source->tp_version_tag;
    PyType_Modified(source);
    return tag;
}

// The class torch.Tensor.
[[nodiscard]] static PyTypeObject* tensor_class() noexcept { return _PyType_CAST(THPVariableClass); }

// Calls visit(subclass) for type and for each class that derives from it.  False
// when a visit gives false, or when CPython has no memory for the walk.  Linear in
// the classes.
template <class Visit>
[[nodiscard]] static bool visit_classes(PyTypeObject* type, Visit&& visit) {
    if (!visit(type)) return false;
    PyObject* const subclasses = PyObject_CallMethod(&PyType_Type.ob_base.ob_base, "__subclasses__", "O", type);
    if (subclasses == nullptr) {
        PyErr_Clear();
        return false;
    }
    const bool is_done = holds_each(PyList_GET_SIZE(subclasses), [&](std::ptrdiff_t place) {
        return visit_classes(_PyType_CAST(PyList_GET_ITEM(subclasses, place)), visit);
    });
    Py_DECREF(subclasses);
    return is_done;
}

// Puts the slot of the reader and the tag of a trace into a class, and the class into the
// list.
static void add_class(HeldClasses& classes, PyTypeObject* type, uint32_t tag) {
    const TraceTags tags = tags_around(type->tp_version_tag, tag);
    Py_INCREF(type);
    classes.push_front(HeldClass{.type = type, .first_slot = type->tp_getattro, .tags = tags});
    type->tp_getattro = kReaderSlot;
    type->tp_version_tag = tags.in_trace();
}

// Holds a class one time for a trace that starts, with a fresh tag.  A class to which
// CPython gives no tag has no specialized bytecode, and it stays so.  False when
// CPython gives no fresh tag, and when the row of the trace is gone.
[[nodiscard]] static bool hold_class(GilHeld const& gil, TraceName trace, PyTypeObject* type) {
    if (type->tp_getattro == kReaderSlot) return true;
    const uint32_t tag = PyUnstable_Type_AssignVersionTag(type) != 0 ? take_fresh_tag(gil) : 0;
    if (PyErr_Occurred() != nullptr) {
        PyErr_Clear();
        return false;
    }
    return reader.with(gil, [trace, type, tag](ReaderState& state) noexcept {
        return state.book.hold_class(
            trace, type->tp_getattro == kReaderSlot,
            [&classes = state.classes, type, tag]() noexcept { add_class(*classes.get(), type, tag); });
    });
}

// Gives a class the first slot of its nearest held base in place of the slot of the
// reader, and gives true.
static bool put_slot_back(HeldClasses const& classes, PyTypeObject* type) noexcept {
    if (type->tp_getattro == kReaderSlot) type->tp_getattro = first_slot_in(classes, type);
    return true;
}

// Takes each class out of the list, with its first slot.
[[nodiscard]] static HeldClasses empty_list(HeldClasses& classes) noexcept {
    for (HeldClass const& held : classes) {
        if (held.type->tp_getattro == kReaderSlot) held.type->tp_getattro = held.first_slot;
    }
    return std::exchange(classes, HeldClasses{});
}

// Takes the slot of the reader out of each class when no trace starts or runs, and gives
// the held classes, whose tags the caller puts back.  Else the classes serve the other
// traces, the walk stops at the first one, and the list that it gives is empty.  A class
// that C code made in a forward has the slot of the reader and stands in no list, so the
// walk gives it the slot of its held base.
[[nodiscard]] static HeldClasses take_classes(GilHeld const& gil) {
    static_cast<void>(visit_classes(tensor_class(), [&gil](PyTypeObject* type) {
        return reader.with(gil, [type](ReaderState const& state) noexcept {
            return state.book.is_empty() && put_slot_back(*state.classes.get(), type);
        });
    }));
    return reader.with(gil, [](ReaderState& state) noexcept {
        return state.book.is_empty() ? empty_list(*state.classes.get()) : HeldClasses{};
    });
}

// Gives each held class its fields back when no trace is left.  True when the list had a
// class.  A type watcher can run a whole trace of its own here, so the classes are out of the
// list, and each one has its first slot.  An error of Python that is set stays set.
[[nodiscard]] static bool release_classes(GilHeld const& gil) {
    PyObject* const error = PyErr_GetRaisedException();
    const HeldClasses classes = take_classes(gil);
    for (HeldClass const& held : classes) {
        held.tags.put_back(held.type->tp_version_tag, [&held] { PyType_Modified(held.type); });
        Py_DECREF(held.type);
    }
    PyErr_SetRaisedException(error);
    return !classes.empty();
}

// Frees the row that close(book) selects, and gives the objects of its trace to the
// caller.
template <class Close>
[[nodiscard]] static ::fixy::Option<EndedTrace> close_trace(GilHeld const& gil, Close&& close) noexcept {
    return reader.with(gil, [&close](ReaderState& state) noexcept {
        return close(state.book).map([&objects = state.objects](ClosedTrace closed) noexcept {
            return EndedTrace{.trace = closed, .objects = OwnedObjects{std::move(objects[closed.place.raw()])}};
        });
    });
}

// Ends each trace whose row close(book) selects, one after the other.
template <class Close>
[[nodiscard]] static EndedTraces end_traces(GilHeld const& gil, Close&& close) {
    return end_each([&gil, &close]() noexcept { return close_trace(gil, close); },
                    [&gil] { return release_classes(gil); });
}

// True when torch.Tensor and each class that derives from it hold the slot of the
// reader.  Else each trace that runs missed a name.  Linear in the classes.
[[nodiscard]] static bool look_at_classes(GilHeld const& gil) {
    const bool has_each =
        visit_classes(tensor_class(), [](PyTypeObject* type) { return type->tp_getattro == kReaderSlot; });
    return reader.with(gil, [has_each](ReaderState& state) noexcept { return state.book.note_look(has_each); });
}

// Takes a row for a trace of the calling thread, with references to its objects, or
// gives none when each place has a trace.
[[nodiscard]] static ::fixy::Option<TraceName> open_trace(GilHeld const& gil, TraceKey key,
                                                          TraceObjects const& objects) noexcept {
    const TraceThread thread{PyThread_get_thread_ident()};
    return reader.with(gil, [key, thread, &objects](ReaderState& state) noexcept {
        return state.book.open(key, thread).map([&state, &objects](TraceName trace) noexcept {
            state.objects[trace.place.raw()] = hold_objects(objects);
            return trace;
        });
    });
}

// Starts a trace of the calling thread (start_trace of trace_book.h).
[[nodiscard]] static bool start_names(GilHeld const& gil, TraceKey key, TraceObjects const& objects) {
    return start_trace(
        [&gil, key, &objects]() noexcept { return open_trace(gil, key, objects); },
        [&gil](TraceName trace) {
            return visit_classes(tensor_class(),
                                 [&gil, trace](PyTypeObject* type) { return hold_class(gil, trace, type); });
        },
        [&gil](TraceName trace) noexcept {
            return reader.with(gil, [trace](ReaderState& state) noexcept { return state.book.run(trace); });
        },
        [&gil](TraceName trace) {
            return end_traces(gil, [trace](TraceBook& book) noexcept { return book.close(trace); });
        });
}

// The key of a trace from an integer of Python.
[[nodiscard]] static TraceKey key_of(PyObject* key) { return TraceKey{PyLong_AsUnsignedLongLongMask(key)}; }

// read_names(key, known, on_name) -> bool.  Starts a trace of the calling thread
// with an integer as its key, or gives False with the classes as before, when
// CPython is no known version, when it gives no fresh tag, and when kMaxTraces run.
// Linear in the classes that derive from torch.Tensor.
static PyObject* read_names(GilHeld const& gil, PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 3 || !PyLong_Check(args[0]) || !PyFrozenSet_Check(args[1]) || !PyCallable_Check(args[2])) {
        PyErr_SetString(PyExc_TypeError, "read_names takes the key of a trace, a frozenset of names and a function");
        return nullptr;
    }
    const bool can_read = is_known_python(PY_VERSION_HEX, Py_Version) && THPVariableClass != nullptr;
    return PyBool_FromLong(can_read
                           && start_names(gil, key_of(args[0]), TraceObjects{.known = args[1], .on_name = args[2]}));
}

// see_classes() -> bool.  True when each class holds the slot of the reader.  Else
// code made a class or wrote the slot of one, and each trace that runs missed a
// name.  Linear in the classes that derive from torch.Tensor.
static PyObject* see_classes(GilHeld const& gil, PyObject* /*module*/, PyObject* /*no_argument*/) {
    return PyBool_FromLong(look_at_classes(gil));
}

// end_names(key) -> bool.  Ends the trace with a key, and tells whether it saw each
// name.  False for a key with no trace, such as an object that is no integer.
// Linear in the classes that derive from torch.Tensor.
static PyObject* end_names(GilHeld const& gil, PyObject* /*module*/, PyObject* key) {
    return PyBool_FromLong(PyLong_Check(key)
                           && end_after([&gil] { return look_at_classes(gil); },
                                        [&gil, name = key_of(key)] {
                                            return end_traces(
                                                gil, [name](TraceBook& book) noexcept { return book.close_key(name); });
                                        })
                                  .has_heard_each);
}

// end_all_names() -> bool.  Ends each trace of each thread, for the child of a
// fork.  True when a trace ran.
static PyObject* end_all_names(GilHeld const& gil, PyObject* /*module*/, PyObject* /*no_argument*/) {
    return PyBool_FromLong(end_traces(gil, [](TraceBook& book) noexcept { return book.close_some(); }).has_ended);
}

CRUCIBLE_PROCESS_WIDE inline std::array<PyMethodDef, 5> entries{{
    {"read_names", _PyCFunction_CAST(gil_entry<&read_names>), METH_FASTCALL,
     "Tell a function each other name that code of the thread asks of a tensor, or give False."},
    {"see_classes", gil_entry<&see_classes>, METH_NOARGS,
     "Mark a miss in each trace of names when a class of a tensor has no reader."},
    {"end_names", gil_entry<&end_names>, METH_O,
     "End the trace of names with a key, and tell whether it saw each name."},
    {"end_all_names", gil_entry<&end_all_names>, METH_NOARGS, "End each trace of names of each thread."},
    {nullptr, nullptr, 0, nullptr},
}};

// Gives a module the entries of the reader, and the flag reads_names, which is
// true for a version of CPython that the reader knows.  Not 0 with an error of
// Python.
[[nodiscard]] static int add_entries(GilHeld const& gil, PyObject* module) {
    if (!reader.with(gil, [](ReaderState& state) noexcept { return fill_once(state.classes); })
        || PyModule_AddFunctions(module, entries.data()) != 0)
        return -1;
    PyObject* const reads_names = is_known_python(PY_VERSION_HEX, Py_Version) ? Py_True : Py_False;
    return PyModule_AddObjectRef(module, "reads_names", reads_names);
}

}  // namespace crucible::vessel::name_reader

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
