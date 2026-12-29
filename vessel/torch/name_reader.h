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
// slot, so it first marks that each other one missed a name.
//
// Three reads of a tensor ask no slot: the __get__ of a descriptor of the class,
// an attribute of super(), and object.__getattribute__.  The pins judge these by
// the calls and by the code (ForwardTrace of replay_pins.py).
//
// The GIL guards the state.  An op of PyTorch releases it, so another thread can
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

#include "places.h"
#include "thp_variable.h"

#include <foundation/Quarantine.h>
#include <foundation/core/Immortal.h>
#include <fixy/Core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <forward_list>
#include <utility>

namespace crucible::vessel::name_reader {

// The most traces at one time.  The pins trace with two tool ids of
// sys.monitoring, so two of their forwards trace at one time.
inline constexpr std::size_t kMaxTraces = 8;
using TracePlace = ::fixy::Index<kMaxTraces>;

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

// What names a trace for its owner.  No two traces that run have one key.
enum class TraceKey : uint64_t {
};

// The traced forwards: the number, the key and the thread of each one, at a place
// that it keeps to its end.  A number of 0 is a free place.  The function of a
// trace can release the GIL, and another thread then starts or ends a trace of its
// own.  So a walk over the traces of a thread keeps only the number that it
// reached.  Each function is linear in kMaxTraces, apart from tell_each, which is
// quadratic.
//
// The caller keeps the objects of a trace at its place, and the classes that the
// traces hold.  release_objects(place) ends the first ones, and release_classes()
// ends the second ones when no trace is left.
class TraceBook {
public:
    // Starts a trace of a thread, and calls open(place) for its objects and the
    // classes.  has_each_slot is the look before the start (note_look).  False when
    // the book is full or when open gives false, and nothing of the trace stays
    // then.
    template <class Open, class ReleaseObjects, class ReleaseClasses>
    [[nodiscard]] bool start(TraceKey key, uint64_t thread, bool has_each_slot, Open&& open,
                             ReleaseObjects&& release_objects, ReleaseClasses&& release_classes) {
        static_cast<void>(note_look(has_each_slot));
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            if (rows_.at(place).number != 0) continue;
            ++last_number_;
            rows_.set(place, Row{.number = last_number_, .key = key, .thread = thread});
            if (open(place)) return true;
            end_(place, release_objects, release_classes);
            return false;
        }
        return false;
    }

    // Ends the trace with a key, after a look (note_look).  True when it saw each
    // name.  False for a key with no trace too, as after a fork or a start that
    // failed.
    template <class ReleaseObjects, class ReleaseClasses>
    [[nodiscard]] bool end(TraceKey key, bool has_each_slot, ReleaseObjects&& release_objects,
                           ReleaseClasses&& release_classes) {
        bool has_seen_each = false;
        static_cast<void>(note_look(has_each_slot));
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            const Row row = rows_.at(place);
            if (row.number == 0 || row.key != key) continue;
            has_seen_each = !row.has_missed;
            end_(place, release_objects, release_classes);
        }
        return has_seen_each;
    }

    // Notes a look at the classes: whether each one held the slot of the reader.
    // When one did not, each trace that runs missed a name.  Gives has_each_slot
    // back.
    [[nodiscard]] bool note_look(bool has_each_slot) {
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            Row row = rows_.at(place);
            row.has_missed = row.number != 0 && (row.has_missed || !has_each_slot);
            rows_.set(place, row);
        }
        return has_each_slot;
    }

    // Ends each trace of each thread.  True when a trace ran.
    template <class ReleaseObjects, class ReleaseClasses>
    [[nodiscard]] bool end_each(ReleaseObjects&& release_objects, ReleaseClasses&& release_classes) {
        bool has_ended = false;
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            if (rows_.at(place).number == 0) continue;
            end_(place, release_objects, release_classes);
            has_ended = true;
        }
        return has_ended;
    }

    // Calls tell(place) for each trace of a thread, in the order of their
    // numbers.  While a tell runs, no trace of the thread hears a name, so the
    // reads of the function of a trace tell nothing.  False when a tell gives
    // false.
    template <class Tell>
    [[nodiscard]] bool tell_each(uint64_t thread, Tell&& tell) {
        if (is_telling_(thread)) return true;
        uint64_t number = 0;
        for (::fixy::Option<TracePlace> next = next_(thread, number); next.is_some(); next = next_(thread, number)) {
            const TracePlace place = std::move(next).expect("a trace of the thread");
            number = rows_.at(place).number;
            set_telling_(place, true);
            const bool is_told = tell(place);
            if (rows_.at(place).number == number) set_telling_(place, false);
            if (!is_told) return false;
        }
        return true;
    }

private:
    struct Row {
        uint64_t number = 0;
        TraceKey key{};
        uint64_t thread = 0;
        bool is_telling = false;
        bool has_missed = false;
        ::fixy::FixedArray<uint8_t, 6> pad{};
    };

    // Another thread can mark a miss while the function of a trace runs, so this
    // changes one field of the row.
    void set_telling_(TracePlace place, bool is_telling) {
        Row row = rows_.at(place);
        row.is_telling = is_telling;
        rows_.set(place, row);
    }

    // Frees a place and releases its objects, and the classes after the last trace.
    template <class ReleaseObjects, class ReleaseClasses>
    void end_(TracePlace place, ReleaseObjects&& release_objects, ReleaseClasses&& release_classes) {
        rows_.set(place, Row{});
        bool is_last = true;
        for (const TracePlace other : ::fixy::IndexRange<kMaxTraces>{})
            is_last = is_last && rows_.at(other).number == 0;
        if (is_last) release_classes();
        release_objects(place);
    }

    // True while the function of a trace of a thread runs.
    [[nodiscard]] bool is_telling_(uint64_t thread) const {
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            const Row row = rows_.at(place);
            if (row.number != 0 && row.thread == thread && row.is_telling) return true;
        }
        return false;
    }

    // The place of the trace of a thread with the first number after another one,
    // or none.
    [[nodiscard]] ::fixy::Option<TracePlace> next_(uint64_t thread, uint64_t after) const {
        ::fixy::Option<TracePlace> next{::fixy::none};
        uint64_t number = 0;
        for (const TracePlace place : ::fixy::IndexRange<kMaxTraces>{}) {
            const Row row = rows_.at(place);
            if (row.thread != thread || row.number <= after || (number != 0 && row.number > number)) continue;
            number = row.number;
            next = ::fixy::some(place);
        }
        return next;
    }

    ::fixy::FixedArray<Row, kMaxTraces> rows_{};
    uint64_t last_number_ = 0;
};

// Fills a holder of a static object one time.  False when it stays empty.
template <class Holder>
[[nodiscard]] bool fill_once(Holder& holder) {
    if (!holder.is_filled()) static_cast<void>(holder.fill());
    return holder.is_filled();
}

}  // namespace crucible::vessel::name_reader

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[name-reader](downcast, escaped-borrow): the reader stands in a slot of the classes of CPython.  Each cast is between the struct of a class and the object of the same class.  The list of the reader holds each held class until the end of its trace, so a borrow of one stays right for its reader")

namespace crucible::vessel::name_reader {

// The slot of the reader.
static PyObject* read_name(PyObject* object, PyObject* name);

// The two fields of one class that the reader writes.  The constructor puts the
// slot of the reader and the tag of a trace in, and the end puts each one back,
// so no way out of a trace can miss one.  It holds a strong reference of the
// class, and it never moves.  A class that holds the slot of the reader already,
// because C code made it in a forward, gets the first slot of its held base.
class HeldClass {
public:
    HeldClass(PyTypeObject* cls, HeldClass const* base, uint32_t trace_tag) noexcept
        : type_{cls},
          first_slot_{base != nullptr ? base->first_slot() : cls->tp_getattro},
          tags_{tags_around(cls->tp_version_tag, trace_tag)} {
        Py_INCREF(type_);
        type_->tp_getattro = read_name;
        type_->tp_version_tag = tags_.in_trace();
    }
    HeldClass(HeldClass const&) = delete("one object puts the fields of a class back");
    HeldClass(HeldClass&&) = delete("one object puts the fields of a class back");
    HeldClass& operator=(HeldClass const&) = delete("one object puts the fields of a class back");
    HeldClass& operator=(HeldClass&&) = delete("one object puts the fields of a class back");
    ~HeldClass() {
        if (type_->tp_getattro == read_name) type_->tp_getattro = first_slot_;
        tags_.put_back(type_->tp_version_tag, [this] { PyType_Modified(type_); });
        Py_DECREF(type_);
    }

    [[nodiscard]] PyTypeObject* type() const noexcept { return type_; }
    [[nodiscard]] getattrofunc first_slot() const noexcept { return first_slot_; }

private:
    PyTypeObject* type_ = nullptr;
    getattrofunc first_slot_ = nullptr;
    TraceTags tags_{};
};

// The objects of the trace at one place of the book: the frozenset of the known
// names, and the function of Python that takes a tensor and another name, both
// strong references.
struct TraceObjects {
    PyObject* known = nullptr;
    PyObject* on_name = nullptr;
};

// The GIL guards the state.  classes is empty when no trace runs.
struct ReaderState {
    TraceBook book{};
    std::array<TraceObjects, kMaxTraces> objects{};
    std::forward_list<HeldClass> classes{};
    // The class that takes the tags from CPython, or null.  It lives to the end
    // of the process.
    PyTypeObject* tag_source = nullptr;
};
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Immortal<ReaderState> reader{};

// The nearest held class in the line of the bases of a type, or null.  Linear in
// the held classes and in the bases.
[[nodiscard]] static HeldClass const* held_base_of(PyTypeObject* type) noexcept {
    for (PyTypeObject* base = type; base != nullptr; base = base->tp_base) {
        for (HeldClass const& held : reader.get()->classes) {
            if (held.type() == base) return &held;
        }
    }
    return nullptr;
}

// The first slot of a type, and the one of object for a type with no held base.
[[nodiscard]] static getattrofunc first_slot_of(PyTypeObject* type) noexcept {
    HeldClass const* const base = held_base_of(type);
    return base != nullptr ? base->first_slot() : PyObject_GenericGetAttr;
}

// Tells a trace that code asks object for name, unless the name is a known one.
// The events of sys.monitoring rest for that time.  False with an error of
// Python.
[[nodiscard]] static bool tell_name(TraceObjects const& trace, PyObject* object, PyObject* name) {
    if (PySet_Contains(trace.known, name) != 0) return PyErr_Occurred() == nullptr;
    PyThreadState* const thread = PyThreadState_Get();
    PyObject* const args[] = {object, name};
    PyThreadState_EnterTracing(thread);
    PyObject* const told = PyObject_Vectorcall(trace.on_name, args, 2, nullptr);
    PyThreadState_LeaveTracing(thread);
    Py_XDECREF(told);
    return told != nullptr;
}

static PyObject* read_name(PyObject* object, PyObject* name) {
    const bool is_told = reader.get()->book.tell_each(PyThread_get_thread_ident(), [&](TracePlace place) {
        return tell_name(reader.get()->objects[place.raw()], object, name);
    });
    return is_told ? first_slot_of(Py_TYPE(object))(object, name) : nullptr;
}

// A tag that no class has and that no class gets later, or 0 with an error of
// Python when CPython gives none.  A class of the reader asks CPython for a tag,
// and it gives the tag up at once.  After its 1000 tags, another class takes its
// place.
[[nodiscard]] static uint32_t take_fresh_tag() {
    PyTypeObject*& source = reader.get()->tag_source;
    if (source == nullptr || PyUnstable_Type_AssignVersionTag(source) == 0) {
        PyType_Slot slots[] = {{0, nullptr}};
        PyType_Spec spec{"_crucible_replay.TagSource", 0, 0, Py_TPFLAGS_DEFAULT, slots};
        Py_XDECREF(std::exchange(source, _PyType_CAST(PyType_FromSpec(&spec))));
        if (source == nullptr) return 0;
        if (PyUnstable_Type_AssignVersionTag(source) == 0)
            PyErr_SetString(PyExc_RuntimeError, "CPython gives no version tag to a class");
    }
    const uint32_t tag = source->tp_version_tag;
    PyType_Modified(source);
    return tag;
}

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

// Holds a class one time, with a fresh tag.  A class to which CPython gives no
// tag has no specialized bytecode, and it stays so.  False when CPython gives no
// fresh tag.
[[nodiscard]] static bool hold_class(PyTypeObject* type) {
    if (type->tp_getattro == read_name) return true;
    const uint32_t tag = PyUnstable_Type_AssignVersionTag(type) != 0 ? take_fresh_tag() : 0;
    if (PyErr_Occurred() != nullptr) {
        PyErr_Clear();
        return false;
    }
    reader.get()->classes.emplace_front(type, nullptr, tag);
    return true;
}

// Puts the fields of each class back.  A class that C code made in a forward gets
// one more HeldClass for that.  An error of Python that is set stays set.
static void release_classes() {
    PyObject* const error = PyErr_GetRaisedException();
    static_cast<void>(visit_classes(_PyType_CAST(THPVariableClass), [](PyTypeObject* type) {
        if (type->tp_getattro == read_name) {
            const HeldClass made{type, held_base_of(type), 0};
        }
        return true;
    }));
    reader.get()->classes.clear();
    PyErr_SetRaisedException(error);
}

// Releases the objects of a trace that the book ends.
static void release_objects(TracePlace place) {
    Py_XDECREF(std::exchange(reader.get()->objects[place.raw()].known, nullptr));
    Py_XDECREF(std::exchange(reader.get()->objects[place.raw()].on_name, nullptr));
}

// True when torch.Tensor and each class that derives from it hold the slot of the
// reader.  Linear in the classes.
[[nodiscard]] static bool has_each_slot() {
    return visit_classes(_PyType_CAST(THPVariableClass),
                         [](PyTypeObject* type) { return type->tp_getattro == read_name; });
}

// The key of a trace from an integer of Python.
[[nodiscard]] static TraceKey key_of(PyObject* key) { return TraceKey{PyLong_AsUnsignedLongLongMask(key)}; }

// read_names(key, known, on_name) -> bool.  Starts a trace of the calling thread
// with an integer as its key, or gives False with the classes as before, when
// CPython is no known version, when it gives no fresh tag, and when kMaxTraces run.
// Linear in the classes that derive from torch.Tensor.
static PyObject* read_names(PyObject* /*module*/, PyObject* const* args, Py_ssize_t nargs) {
    if (nargs != 3 || !PyLong_Check(args[0]) || !PyFrozenSet_Check(args[1]) || !PyCallable_Check(args[2])) {
        PyErr_SetString(PyExc_TypeError, "read_names takes the key of a trace, a frozenset of names and a function");
        return nullptr;
    }
    const auto open = [args](TracePlace place) {
        reader.get()->objects[place.raw()] = TraceObjects{.known = Py_NewRef(args[1]), .on_name = Py_NewRef(args[2])};
        return visit_classes(_PyType_CAST(THPVariableClass), hold_class);
    };
    const bool can_read = is_known_python(PY_VERSION_HEX, Py_Version) && THPVariableClass != nullptr;
    return PyBool_FromLong(can_read
                           && reader.get()->book.start(key_of(args[0]), PyThread_get_thread_ident(), has_each_slot(),
                                                       open, release_objects, release_classes));
}

// see_classes() -> bool.  True when each class holds the slot of the reader.  Else
// code made a class or wrote the slot of one, and each trace that runs missed a
// name.  Linear in the classes that derive from torch.Tensor.
static PyObject* see_classes(PyObject* /*module*/, PyObject* /*no_argument*/) {
    return PyBool_FromLong(reader.get()->book.note_look(has_each_slot()));
}

// end_names(key) -> bool.  Ends the trace with a key, and tells whether it saw each
// name.  False for a key with no trace, such as an object that is no integer.
// Linear in the classes that derive from torch.Tensor.
static PyObject* end_names(PyObject* /*module*/, PyObject* key) {
    return PyBool_FromLong(PyLong_Check(key)
                           && reader.get()->book.end(key_of(key), has_each_slot(), release_objects, release_classes));
}

// end_all_names() -> bool.  Ends each trace of each thread, for the child of a
// fork.  True when a trace ran.
static PyObject* end_all_names(PyObject* /*module*/, PyObject* /*no_argument*/) {
    return PyBool_FromLong(reader.get()->book.end_each(release_objects, release_classes));
}

CRUCIBLE_PROCESS_WIDE inline std::array<PyMethodDef, 5> entries{{
    {"read_names", _PyCFunction_CAST(read_names), METH_FASTCALL,
     "Tell a function each other name that code of the thread asks of a tensor, or give False."},
    {"see_classes", see_classes, METH_NOARGS,
     "Mark a miss in each trace of names when a class of a tensor has no reader."},
    {"end_names", end_names, METH_O, "End the trace of names with a key, and tell whether it saw each name."},
    {"end_all_names", end_all_names, METH_NOARGS, "End each trace of names of each thread."},
    {nullptr, nullptr, 0, nullptr},
}};

// Gives a module the entries of the reader, and the flag reads_names, which is
// true for a version of CPython that the reader knows.  Not 0 with an error of
// Python.
[[nodiscard]] static int add_entries(PyObject* module) {
    if (!fill_once(reader) || PyModule_AddFunctions(module, entries.data()) != 0) return -1;
    PyObject* const reads_names = is_known_python(PY_VERSION_HEX, Py_Version) ? Py_True : Py_False;
    return PyModule_AddObjectRef(module, "reads_names", reads_names);
}

}  // namespace crucible::vessel::name_reader

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
