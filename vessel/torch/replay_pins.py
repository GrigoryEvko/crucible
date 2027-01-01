"""The Python state that a region replay skips: what a forward reads, what a watch sees, and what refuses a replay.

A replay runs no Python of the forward (CrucibleNative.enable_region_replay).
So each Python value that decides an op, a branch or a number of the forward
must do one of two things: hold for the life of the plan, or make the plan
stale when it changes.  A value that does neither would give a wrong tensor
with no error.

The state is found in two ways, and each checks the other:

The walk (ReplayPins)
    Before the forward that can build a plan, the walk starts at the classes of
    the modules and follows each value that their code reads by a name: a
    function, a class, a module, a dict, an object, a closure cell and a
    default.  A dict and the __dict__ of an object take a dict watcher of
    CPython, a class takes a type watcher, and a function takes a function
    watcher.  CPython has no watcher for a new content of a closure cell or of a
    slot, a new __dict__ of an object or of a function, a new class of an object and
    a new field of an object of C, so each replay compares these references
    (HeldSlots, ObjectPin, _Door).  A value with other state,
    such as an object of a class of C, has no watcher, and the walk keeps its name
    (UnwatchedState).
    The walk takes no code of a library, but a library holds state too, such as
    the options of torch.set_printoptions and the level of a logger.  So the walk
    follows what the code of the program can read there, and what the code of a
    library read in an earlier forward (_follow_library_state).
    A walk of all code is only for a model with at most _MOST_FUNCTIONS functions.  The
    first try of each other model finds the code that its forward runs, and the walk
    takes this code.  Up to the first plan of a model, a later try goes on with the walk
    of the one before, and such a walk can take some calls (KeptWalk of
    crucible_native.py).

The trace (ForwardTrace)
    The forward that can build a plan runs under sys.monitoring.  The trace
    keeps each code object that ran, each read of a tensor on the host that
    runs no op of the dispatcher, each call that gives another value at each
    call, and each call to a function of torch that reads a flag.  A code
    object that ran and that the walk did not reach refuses the region, so a
    gap of the walk is an error and no silent hole.  A value with no watcher
    refuses the region only when code that ran reads its name.  Each name that the
    code read in a module or in a class of a library gets a watch, such as a flag
    in a global of torch, the function torch.nn.functional.relu or the constant
    math.pi (ReplayPins.hold_library_names).
    The walk follows no code of the standard library, of numpy and of a C
    extension.  So the trace also keeps each call of the program to a function
    there that can read a state (_unseen_state_of), and each import of a module
    by a name that the code does not hold.  Such a call refuses the region.
    A call that C code makes gives no event, so the names of the code tell when
    a forward gives a host read, a clock or id() to other code (_hidden_reads).

The recorder (NameRecorder)
    The code of a forward does not hold a name that it computes, such as
    getattr(self, f"norm{index}").  When the walk finds such a read, a recorder
    keeps the names that the traced forward asks of the objects of the walk and of
    the modules and the classes of a library.  A name that the walk does not know
    gives no plan for that forward, and the next walk follows it like each other
    name.  So a submodule, a buffer or a number under a computed name replays, and
    a list refuses the region with its exact name.  A forward that reads a whole
    namespace by a computed key, such as vars(config)[key], refuses when a value
    with no watcher is in a namespace that the walk reached.

A write of the forward refuses the region too, because a replay does not run
it.  The replay module watches the dicts across the forward, and the pins
compare each global, each class attribute, each closure variable and each
object of the walk before the forward and after it (Binding, ObjectPin).

Identity of an argument
    A forward can compare its argument with a tensor that it knows, such as a
    buffer, with "is".  The pins hold each tensor that the walk reached, and a
    replay refuses a call whose argument is one of them.  A forward that asks
    for the number of the identity, with id() or with a hash, refuses the region.

Facts of a tensor
    Python reads some facts of a tensor with no op, such as x.requires_grad.  A
    call compares the ones that the place of a tensor holds (TensorPlace of
    crucible_fallback.cpp).  A forward that asks for another one refuses the
    region.  So the trace accepts the names that tensor_names.py knows, and it
    refuses each other one.  A reader in the class of a tensor gives the trace
    each name that any code asks of a tensor (name_reader.h), and the event of a
    call gives it each function of torch that takes one.  For a version of CPython
    that the reader does not know, the names in the code of the program decide.

State of the thread
    A replay reads grad mode, the modes, the default element type and the keys
    that the thread gives the dispatcher, such as autocast and inference mode
    (CRUCIBLE_REPLAY_DISPATCH_STATE).

What none of them sees is one list in the head of replay_module.cpp, "What a
replay does not see".

A change from another thread is a change like each other one: the watchers and
the compare see it.
"""

from __future__ import annotations

import abc
import bisect
import builtins
import collections
import contextlib
import contextvars
import ctypes
import dis
import enum
import functools
import gc
import importlib.machinery
import inspect
import itertools
import logging
import math
import operator
import os
import re
import signal
import sys
import threading
import traceback
import types
import typing
import weakref
import _string
import _thread
from collections.abc import Callable, Iterable, Iterator, Mapping, Set as AbstractSet
from typing import TYPE_CHECKING, Any, NamedTuple, Self

import torch

from calls_of_c import (CALLED_PARAMETERS, FRAME_NAMES, MAKERS_OF_TENSORS, METHODS_FOR_PLAIN, NUMBERS_OF_NUMPY,
                        REFUSED_FORMS, WHOLE_NAMES, CallKind, is_array, is_class_of_numbers, kind_in_torch, kind_of, names_asked)
from code_reader import Instruction, instructions_of, new_record, operators_of, units_of, value_of
from tensor_names import (AUTOGRAD_CALLS, FACT_CALLS, FACT_FUNCTIONS, HOST_READS, TENSOR_FACTS, compared_names,
                          is_known_function, is_known_tensor_name, is_silent_name, refused_names, silent_names)

if TYPE_CHECKING:
    from torch import nn

    from result_form import ResultForm

# The top packages whose Python state the walk does not follow: torch, numpy,
# the builtins and the standard library.  The pins watch the names that a forward
# reads there (ReplayPins.hold_library_names).
_LIBRARY_ROOTS = frozenset({"torch", "numpy", "builtins"}) | frozenset(sys.stdlib_module_names)

# The modules whose functions give another value at each call, and the module
# of open().  torch.rand runs an op, and the scan of the prepare names it.
_IMPURE_MODULES = frozenset({"random", "_random", "time", "secrets", "uuid", "io", "_io"})
_IMPURE_PACKAGE = "numpy.random"
# The methods of the classes of datetime that read the clock.
_CLOCK_METHODS = frozenset({"now", "today", "utcnow"})
# The names whose attribute of a name of FACT_CALLS is a function.  An object of
# the program can have such an attribute too, such as config.is_inference.
_FACT_OWNERS = frozenset({"Tensor", "torch", "_C"})

# The functions of these modules that C code can run with no event of a call, by
# the names that no other object is likely to have (_hidden_reads).
_IMPURE_NAMES = frozenset({"perf_counter", "perf_counter_ns", "monotonic", "monotonic_ns", "process_time",
                           "process_time_ns", "thread_time", "thread_time_ns", "time_ns", "getrandbits"})
# The functions of C that a forward can give to other code of C, which then
# reads a tensor on the host, the identity of an object or a clock, by the
# opcode that loads them.  The walk judges the object of each other global
# (_is_hidden_read), such as the module numpy.
_HIDDEN_FUNCTIONS = {"LOAD_ATTR": HOST_READS | _IMPURE_NAMES, "LOAD_GLOBAL": _IMPURE_NAMES | {"id"}}
# The functions that read any attribute of an object and ask no slot of its class.
_READER_NAMES = frozenset({"__get__", "__getattribute__"})
# The classes of C whose objects call a function that is not the first argument.
_HANDING_CLASSES = (itertools.accumulate, itertools.groupby, functools.partial)
# The functions of C that take a function by a keyword.
_KEYED_FUNCTIONS = frozenset({"max", "min", "sort", "sorted", "bisect_left", "bisect_right", "insort_left",
                              "insort_right"})
# The names of the environment of the process.
_ENVIRONMENT_NAMES = frozenset({"environ", "getenv", "urandom"})

# The functions of torch that take no argument and give a state that a replay
# holds in another way.  The dispatch state of a plan holds grad mode, the two
# key sets of the thread, which name inference mode, autocast, the tracer and
# the dispatch modes, the count of the function modes, and the default element
# type.  A replay takes no mode and no subclass, so it does not matter if
# __torch_function__ is off.  The kernels of the CPU take the flag of cuDNN and
# do not read it.  Each other function of torch with no argument reads a flag
# that a replay does not compare, such as torch.get_num_threads.
_HELD_FLAGS = frozenset({"is_grad_enabled", "is_inference_mode_enabled", "is_autocast_enabled",
                         "is_any_autocast_enabled", "get_default_dtype", "_is_tracing", "_get_tracing_state",
                         "_len_torch_dispatch_stack", "_len_torch_function_stack", "_peek_should_skip_torch_function",
                         "_get_cudnn_enabled"})
_FLAG_MODULES = frozenset({"torch", "torch._C"})

# The starts of the names of the functions of torch that read a flag.  With no
# argument, each function of _FLAG_MODULES counts as a read of a flag.  With an
# argument that is no tensor, only a function with such a name does, such as
# torch.get_autocast_dtype("cpu").
_FLAG_NAMES = ("get_", "is_", "are_", "has_", "_get_", "_is_", "_are_", "_has_")

# The modules of the standard library whose functions and classes give the same
# value for the same arguments, and the ones whose calls give no value to a
# forward, such as logging.  A call of a program to another module of the
# standard library can read a state of the process, such as the recursion limit
# or the context of decimal.
_PURE_MODULES = frozenset({
    "abc", "base64", "binascii", "bisect", "builtins", "cmath", "collections", "collections_abc", "contextlib", "copy",
    "dataclasses", "enum", "fractions", "functools", "hashlib", "heapq", "inspect", "itertools", "logging", "math",
    "numbers", "operator", "re", "statistics", "string", "struct", "textwrap", "types", "typing", "typing_extensions",
    "warnings", "weakref", "zlib"})
# The calls of a thread and of a lock that give a forward no value of a state.
_THREAD_CALLS = frozenset({"Thread", "start", "join", "lock", "RLock", "__enter__", "__exit__"})
# The functions of C that start a thread.  The trace hears its own thread only, so
# it hears no read and no call of the other one.
_THREAD_STARTS = tuple(getattr(_thread, name) for name in ("start_new_thread", "start_new", "start_joinable_thread")
                       if hasattr(_thread, name))
# The functions of numpy that read or change its settings, or give a value of
# the build.
_NUMPY_SETTINGS = frozenset({"get_printoptions", "set_printoptions", "printoptions", "geterr", "seterr", "errstate",
                             "geterrcall", "seterrcall", "getbufsize", "setbufsize", "show_config", "get_include"})

# The guards of torch that change the dispatch keys of the thread for their
# body.  A body with the Crucible key excluded can write a tensor in place or
# read a value, and the record holds no op of it.
_KEY_GUARDS: frozenset[type] = frozenset(
    getattr(torch._C, name)
    for name in ("ExcludeDispatchKeyGuard", "_ExcludeDispatchKeyGuard", "_IncludeDispatchKeyGuard",
                 "_ForceDispatchKeyGuard", "_PreserveDispatchKeyGuard", "_SetExcludeDispatchKeyGuard",
                 "_AutoDispatchBelowAutograd", "_AutoDispatchBelowADInplaceOrView")
    if hasattr(torch._C, name))

# The entries of the __dict__ of each module of torch, which the pins of the
# module hold by themselves.
_MODULE_FIELDS = frozenset(vars(torch.nn.Module()))

# The tool ids of sys.monitoring that no tool of the standard library takes.
_TOOL_IDS = (3, 4)

_C_CALLABLES = (types.BuiltinFunctionType, types.MethodDescriptorType, types.MethodWrapperType,
                types.WrapperDescriptorType, types.ClassMethodDescriptorType, types.GetSetDescriptorType,
                types.MemberDescriptorType)
_CALLABLES = (types.FunctionType, types.MethodType, types.BuiltinFunctionType, types.MethodDescriptorType,
              types.MethodWrapperType, types.WrapperDescriptorType)
# The descriptor of the __dict__ of a module.
_MODULE_DICT = vars(types.ModuleType)["__dict__"]
# The objects of C around a function, on which a program can keep a value.
_WRAPPERS = (functools.partial, functools._lru_cache_wrapper, functools.cached_property, property, staticmethod, classmethod)
# The objects of a library that call an object of the program.
_CALLERS = (types.FunctionType, types.MethodType, functools.partial, functools._lru_cache_wrapper, operator.attrgetter,
            operator.methodcaller)
# The classes of the objects that can read a tensor and ask no slot
# (ForwardTrace._judge_direct_read).
_DIRECT_KINDS = (type, functools.partial, types.MethodWrapperType, types.WrapperDescriptorType)
# The classes of C whose objects pass the question for an attribute on to another object.
_FORWARDING = (types.MethodType, types.ModuleType, weakref.ProxyType, weakref.CallableProxyType, super,
               types.GenericAlias)
# The classes of the descriptors of C.
_DESCRIPTORS = (types.GetSetDescriptorType, types.MemberDescriptorType, types.MethodDescriptorType,
                types.WrapperDescriptorType, types.ClassMethodDescriptorType)
# The class of a method that pybind11 gives to its classes.
_EXTENSION_METHOD = type(vars(torch._C.Tag)["__repr__"])
# The classes of a function of C and of a method of C.
_READER_KINDS = (types.BuiltinFunctionType, types.MethodDescriptorType)
# The function of Tensor.to, which can take the element type of a tensor after its first argument.
_TO_OF_CLASS = torch.Tensor.to
# The storage of a tensor, and the address of the StorageImpl of a storage.
_STORAGE_OF_CLASS = torch.Tensor.untyped_storage
_ADDRESS_OF_STORAGE = torch._C.StorageBase._cdata
# The most storages that one forward can make, for the test whether a storage is older than the forward.  The word of
# a generation holds the low 31 bits of one count of the process, so the count of an old storage can be the same as
# the one of a new storage only after about 2^31 storages more (storage_generation.h).
_MOST_NEW_STORAGES = 1 << 24
_GENERATION_COUNT = 1 << 31
# The functions of C that tell a fact of a tensor when other code of C calls them.
_HANDED_READERS = FACT_FUNCTIONS | {"__instancecheck__", "isinstance"}
# The instructions whose error tells no size of a tensor: the statement raise, and a name that is not there.
_ERRORS_OF_NAMES = frozenset({"RAISE_VARARGS", "RERAISE", "LOAD_ATTR", "LOAD_SUPER_ATTR", "LOAD_GLOBAL", "LOAD_NAME",
                              "IMPORT_NAME", "IMPORT_FROM"})
# The objects of C that no code can change after they exist: the field of a
# named tuple, the readers of the module operator, a compiled pattern and a
# compiled function of torch.jit, whose ops go through the dispatcher.  The cache of
# a class of abc counts too, because the cache token tells its changes
# (ReplayPins.token).
_FIXED_OBJECTS = (type(collections.namedtuple("_Pair", "field").field), operator.itemgetter, operator.attrgetter,
                  operator.methodcaller, re.Pattern, torch.jit.ScriptFunction, typing.TypeVar, typing.ParamSpec,
                  typing.TypeVarTuple, contextvars.ContextVar,
                  type(vars(abc.ABC)["_abc_impl"]))
# The code that an import runs only for a module that is not loaded.
_LOADING_CODE = importlib._bootstrap._find_and_load.__code__

# The flag of a class that the heap holds (Py_TPFLAGS_HEAPTYPE).  Each class of
# a program is one.
_HEAP_CLASS = 1 << 9
# The flag of a class that no code can change (Py_TPFLAGS_IMMUTABLETYPE).  An object of it keeps its class.
_FIXED_CLASS = 1 << 8

# The fields of C that the walk of the pins reads (_Door.field), by the id of the class that gives them, because a class of a
# program can have a hash of its own.  CPython gives no event for a write.  A program can write the first ones, by an attribute,
# by __setstate__ or by a second __init__, and nothing can write the other ones.  A field that stands in none of the two tables
# has no answer for a later write.
_WRITTEN_FIELDS: dict[int, tuple[types.MemberDescriptorType, ...]] = {
    id(cls): tuple(vars(cls)[name] for name in names) for cls, names in (
        (functools.partial, ("func", "args", "keywords")), (collections.defaultdict, ("default_factory",)),
        (property, ("fget", "fset", "fdel")), (staticmethod, ("__func__",)), (classmethod, ("__func__",)),
        (types.BuiltinFunctionType, ("__module__",)))}
_LASTING_FIELDS = frozenset((id(cls), name) for cls, name in (
    (types.MethodType, "__func__"), (types.MethodType, "__self__"), (types.BuiltinFunctionType, "__self__"),
    (types.MethodWrapperType, "__self__")))
# The most items of a list or of a set of any objects that a kept walk holds (_Door.items_of).
_MOST_KEPT_ITEMS = 1 << 16

# The ids of the classes of a plain value, whose objects hold nothing else.  An object of a class that derives from one
# can have a __dict__.  A set of the classes would ask a metaclass of the program for a hash and for ==.
_PLAIN_CONSTANTS = frozenset(map(id, (type(None), bool, int, float, complex, str, bytes, *NUMBERS_OF_NUMPY)))

# The operations that read or bind a name in the globals of a function.
_GLOBAL_OPERATIONS = frozenset({"LOAD_GLOBAL", "LOAD_NAME", "LOAD_FROM_DICT_OR_GLOBALS", "STORE_GLOBAL", "DELETE_GLOBAL",
                                "STORE_NAME", "DELETE_NAME"})
# The names of the functions and the fields that read a name from a text.
_NAME_READERS = frozenset({"getattr", "hasattr", "vars", "globals", "attrgetter", "methodcaller", "__dict__"})
# Those whose object calls or reads a name from C code.
_C_READERS = frozenset({"attrgetter", "methodcaller"})
# The functions of builtins that read an attribute by a name, as they are at
# the import of this module.  A NameRecorder puts other functions in their
# place for one forward, and puts these back.
_ATTRIBUTE_READERS: dict[str, Any] = {name: getattr(builtins, name) for name in ("getattr", "hasattr")}
# The fields of a class, which a metaclass of a program cannot hide.
_CLASS_FIELDS = {name: vars(type)[name] for name in ("__dict__", "__dictoffset__", "__flags__", "__module__", "__mro__",
                                                     "__name__", "__qualname__")}
# The methods of a module that call getattr with the names of a text.
_MODULE_LOOKUPS = frozenset({"get_submodule", "get_parameter", "get_buffer"})
# The functions that give a whole namespace, which code can then read by a
# computed key.
_NAMESPACE_FUNCTIONS = frozenset({"vars", "globals"})
# The methods of each object that read a name with no recorder, or give the whole
# __dict__ of the object.
_NAMESPACE_METHODS = frozenset({"__getattribute__", "__getstate__", "__reduce__", "__reduce_ex__"})
# The fields of a function and of a cell that give its defaults and its closure.
_INSIDE_NAMES = frozenset({"__defaults__", "__kwdefaults__", "__closure__", "cell_contents"})
# The functions that import a module by a text.
_MODULE_READERS = frozenset({"__import__", "import_module"})
_IMPORTS = (builtins.__import__, importlib.import_module)
# The code of torch that computes a name for getattr and needs no recorder: it reads a module of C, never an object
# of the program.  Each dropout and each recurrent layer runs it.
_LOOKUP_IN_C = type(torch._VF).__getattr__.__code__
# The functions that decide isinstance() and issubclass() of a class of abc, and the one that tells
# functools.singledispatch() of a new class, by the names in their callers.
_ABC_CHECKS = frozenset({"_abc_instancecheck", "_abc_subclasscheck", "get_cache_token"})
# The errors that a step of the session can raise itself: the ones of the interpreter and of ctypes.
_STEP_ERRORS = frozenset({AssertionError, AttributeError, IndexError, KeyError, MemoryError, NameError, NotImplementedError,
                          OverflowError, RecursionError, ReferenceError, RuntimeError, StopIteration, SystemError, TypeError,
                          UnboundLocalError, ValueError, ZeroDivisionError, ctypes.ArgumentError})
# The fields of a class and of a function whose write gives no event.
_OWN_NAMES = ("__name__", "__qualname__", "__module__", "__doc__", "__annotations__")
# The ones of a class among them.
_NAMES_OF_CLASS = _OWN_NAMES[:2]
# The numbers of two fields of a function for the replay module (place_of_reference): the annotations, whose number also
# stands for a function that nobody asked for them, and the __dict__.
_ANNOTATIONS_FIELD, _DICT_FIELD = _OWN_NAMES.index("__annotations__"), len(_OWN_NAMES)
# Stands in the place of the __dict__ of an object whose class alone counts (ObjectPin).
_CLASS_ALONE: Any = object()
# The files of the code that a trace itself runs inside of the forward: this one and the one of the known names.
_FILES_OF_TRACE = frozenset({__file__, is_silent_name.__code__.co_filename})
# The code of libraries that copies these fields of a function to a new object.  A read of the copy has the name in the
# code that reads it, and it counts there.
_COPYING_CODES = frozenset({contextlib._GeneratorContextManagerBase.__init__.__code__, functools.update_wrapper.__code__})
# The code of libraries that names a class only in the text of an error.
_ERROR_CODES = frozenset({torch.nn.Module.__getattr__.__code__, enum.Enum.__new__.__code__,
                          enum.Flag.__contains__.__code__})
# The most items of all lists that a replay compares, and the most results of a memo.  Each walk looks at the class of each
# item, also in the lists that no forward reads, and a compare of so many items takes 0.1 us of a call.
_MOST_ITEMS = 256
# The steps of a walk: 1 for each value and for each function, and _STEPS_OF_CODE for each code object that counts, which
# the first walk of a process decodes.  One step takes some 12 us.
_STEPS_OF_CODE = 8
# The most values and functions of a walk of all code.  A model with more, such as one of the library transformers, gets a
# walk of the code that its forwards ran.
_MOST_VALUES = 4_000
_MOST_FUNCTIONS = 1_000
# The steps after which a walk of all code counts the functions that it would reach (_has_more_functions).  Most models with
# some layers and helpers take fewer.
_STEPS_BEFORE_COUNT = 400
# The most steps of a walk in a call with no trace, so that a call of the program takes no more than some 40 ms for them, and
# the most steps in a call that also runs its forward under a trace, while a later call can run it (KeptWalk).
STEPS_OF_CALL = 2_000
STEPS_BESIDE_TRACE = 400
# The most names of classes and of functions that a replay compares, for each op of its region and in all.  One name takes
# 1.4 ns up to some thousand names, and more when they leave the cache of the CPU.  The replay of one small layer saves
# 2,000 ns, and its record holds 15 ops.  An op of a recurrent layer saves less, so the count has an end.
_NAMES_PER_OP, _MOST_NAMES = 48, 4096
# The functions that give the identity of an object.  hash() of a tensor runs the
# Python code of Tensor.__hash__, also when a dict or a set asks for it.
_IDENTITY_FUNCTIONS = (id, object.__hash__, object.__repr__)
# The functions that read the weak references of an object.
_WEAK_READERS = (weakref.getweakrefcount, weakref.getweakrefs)
_TENSOR_HASH = torch.Tensor.__hash__.__code__

# The instructions beside BUILD_LIST that make one value of some others.
_TAKE_VALUES = frozenset({"LIST_EXTEND", "SET_UPDATE", "DICT_UPDATE", "BINARY_OP", "COMPARE_OP", "UNARY_NEGATIVE"})
# The classes of a method that an attribute of the same name in the __dict__ of the object hides.
_METHODS = (types.FunctionType, types.MethodDescriptorType, types.WrapperDescriptorType)
# The code of numpy that reads names in a text from the frame of its caller, which np.r_["TABLE"] runs with no call.
_READS_FRAME = frozenset() if "numpy" not in sys.modules else frozenset({sys.modules["numpy"].bmat.__code__})
# The last instructions of a lambda.
_MAKE_FUNCTION = ("MAKE_FUNCTION", "SET_FUNCTION_ATTRIBUTE")
# The functions that give a number or a text for each argument.
_GIVE_NUMBERS = (bool, int, float, str, len, *(getattr(math, name) for name in ("cos", "exp", "log", "log2", "log10", "pow",
                                                                               "sin", "sqrt", "tan")))
# The kinds of a function that calls no other one, and whose reads the function and its first argument tell.
_KINDS_OF_READS = (CallKind.QUIET, CallKind.SHOWS, CallKind.WHOLE, CallKind.GETTER, CallKind.FIELD, CallKind.TEMPLATE)

# The value of a name that a namespace does not bind, and of an empty cell.
_ABSENT = object()


class ReadKind(enum.StrEnum):
    """Where code looks for a name.  A kind is a text, whose hash is one of C: a walk hashes some thousand reads."""

    GLOBAL = "global"
    ATTRIBUTE = "attribute"
    CELL = "cell"
    IMPORT = "import"
    # An attribute whose name the code computes, such as getattr(self, name).
    COMPUTED = "computed"
    # A key that the code computes, in a whole namespace, such as vars(x)[key].
    NAMESPACE = "namespace"
    # Each value of an object of C, which an == or a text of the object reads.
    WHOLE = "whole"
    # A function of _HIDDEN_FUNCTIONS that the code does not call itself, such
    # as the one of map(torch.Tensor.tolist, rows).
    VALUE = "value"
    # A field of a tensor that no plan compares (TENSOR_FACTS), of an object
    # other than self.
    FACT = "fact"
    # A function of _READER_NAMES that the code does not call itself.
    READER = "reader"
    # An import that loads a module, which most imports find loaded.
    LOAD = "load"


class Read(NamedTuple):
    """One name that a code object reads or binds outside of its own locals.

    The name of a read of the kinds COMPUTED and NAMESPACE is empty, because
    the code does not hold it.
    """

    kind: ReadKind
    name: str


_COMPUTED_READ = Read(ReadKind.COMPUTED, "")
_NAMESPACE_READ = Read(ReadKind.NAMESPACE, "")
_WHOLE_READ = Read(ReadKind.WHOLE, "")
_ANNOTATIONS_READ = Read(ReadKind.ATTRIBUTE, "__annotations__")
# The read that reaches the class of each layer, which a forward always makes.
_LAYER_READ = Read(ReadKind.WHOLE, "a layer")
# Where each opcode with a name looks for it.
_NAME_KINDS = {opcode: ReadKind.GLOBAL if dis.opname[opcode] in _GLOBAL_OPERATIONS
               else ReadKind.IMPORT if dis.opname[opcode] == "IMPORT_NAME" else ReadKind.ATTRIBUTE for opcode in dis.hasname}
# The opcodes that can compare two objects or make a text of one: in, and an f-string.  The operators ==, != and the % of
# a text do it too.
_TEXT_OPCODES = frozenset(dis.opmap[name] for name in ("FORMAT_SIMPLE", "FORMAT_WITH_SPEC", "CONVERT_VALUE", "CONTAINS_OP"))
_OPERATORS_OF_OBJECTS = frozenset({"==", "!=", "%"})
# The opcodes that put a mapping into another one.
_MERGE_OPCODES = frozenset(dis.opmap[name] for name in ("DICT_MERGE", "DICT_UPDATE"))
_MATCH_CLASS, _PUSH_NULL = dis.opmap["MATCH_CLASS"], dis.opmap["PUSH_NULL"]
# The names that _computed_reads and _hidden_reads look for.  Most functions hold none of them.
_COMPUTING_NAMES = frozenset({*_ATTRIBUTE_READERS, *_MODULE_LOOKUPS, *_NAMESPACE_FUNCTIONS, "attrgetter", "__dict__"})
_TOLD_NAMES = frozenset({*TENSOR_FACTS, *FACT_CALLS, *_READER_NAMES, *itertools.chain(*_HIDDEN_FUNCTIONS.values())})


# The names that a function of C can read from a tensor with no event.
_HELD_READS = refused_names()


def _text_of_name(name: str) -> str:
    """What a forward does that asks a tensor for a name which is no known one, as the end of a sentence."""
    if name in TENSOR_FACTS:
        return f"reads {TENSOR_FACTS[name].text} of a tensor with .{name}, which no watch of a replay sees"
    if name in FACT_CALLS:
        return f"reads a fact of a tensor with {name}, which no watch of a replay sees"
    if name in AUTOGRAD_CALLS:
        return f"calls {name} of a tensor, a part of autograd that a replay does not run"
    return f"asks a tensor for {name}, which the adapter does not know"


class UnwatchedState(NamedTuple):
    """One value with no watcher that a forward can read.

    reader is the read that reaches it, or the code object of the function
    whose default it is.  text names the value for a person.
    """

    reader: Read | types.CodeType
    text: str


class HeldList(NamedTuple):
    """A list of plain values that a forward can read: itself and each list in it with the items before the forward, its
    place, and the reads that reach it.

    It also stands for a set (_is_fixed_set), and for an OrderedDict, whose items are
    its keys in their order.  move_to_end changes this order alone, and no watcher of
    a dict sees it.

    A plan holds the items.  So when the program clears the list, they live on up to
    the next call of the model, which ends the plan.
    """

    parts: tuple[tuple[list[Any] | set[Any] | collections.OrderedDict[Any, Any], tuple[Any, ...]], ...]
    place: str
    readers: set[Read | types.CodeType]

    def is_same(self) -> bool:
        """True when each list, each set and each OrderedDict still holds these items."""
        return all(len(items) == len(now) and all(map(operator.is_, now, items))
                   for now, items in ((_ordered_items(rows), items) for rows, items in self.parts))


class HeldSlots(NamedTuple):
    """An object with slots, whose writes give no event: itself, each slot with what it held before the forward, or _ABSENT
    for an empty one, its place, and the reads that reach it."""

    value: Any
    slots: tuple[tuple[types.MemberDescriptorType, Any], ...]
    place: str
    readers: set[Read | types.CodeType]

    def written(self) -> str | None:
        """The name of a slot that holds another object now, or None."""
        return next((slot.__name__ for slot, held in self.slots if _content_of(slot, self.value) is not held), None)

    def contents(self) -> dict[str, Any]:
        """The names of the slots that held an object, with it."""
        return {slot.__name__: held for slot, held in self.slots if held is not _ABSENT}

    def references(self) -> Iterator[Any]:
        """The descriptor, the object and the content of each slot, one after the other, as pinned_state gives them.  An
        empty slot has its descriptor as the content."""
        for slot, held in self.slots:
            yield from (slot, self.value, slot if held is _ABSENT else held)


class HeldMemo(NamedTuple):
    """A memo of functools.lru_cache that the walk reached, its place, and its counts of hits, misses and entries before
    the forward."""

    value: Any
    place: str
    counts: tuple[int, int, int]

    def has_calls(self) -> bool:
        """True when something called the memo since the walk, also code of C with no event."""
        return self.value.cache_info()[:2] != self.counts[:2]

    def is_full(self) -> bool:
        """True when the next new key pushes the oldest of some entries out.  A replay makes no hit, so it does not keep
        the entry of the forward fresh.  One entry alone goes with each forward, but not when the forward gives the memo
        two keys and pushes an entry out itself."""
        _, misses, bound, count = self.value.cache_info()
        has_pushed = misses - self.counts[1] > count - self.counts[2]
        return bool(bound) and count >= bound and (bound > 1 or has_pushed)


class Written(NamedTuple):
    """One value that a forward changed: its text for a person, and the name that the code of the write holds."""

    text: str
    name: str


class Seen(NamedTuple):
    """One call of a traced forward that a replay cannot keep: the function, and the line of the program that ran it,
    or None for a call with no line of the program."""

    function: str
    place: str | None


class RefusalReach(enum.Enum):
    """What a refusal proves, and thus which calls it stops.

    Each member stands for some reasons.  A reason that proves nothing about one
    input belongs to the model.

    INPUT: The ops of this forward or its result.  Another input can run other
        ops, such as a mask for a short batch.
        - An op that a replay refuses (REFUSED_OP_REASONS)
        - Three results in a row that no replay gives (OUTPUT)
    CODE: The code of this forward.  Another input can take another branch, and
        each plan has a trace of its own, which looks for the same again.  But
        most often each input runs this code, so no text promises a replay.
        - A read on the host, of a fact, of an identity, of a flag or of a state
        - A call that gives another value at each call
        - A write of a watched state
        - Code or a value that the walk of the pins did not reach
        - A function that the forward gives to code of C
    MODEL: Something that the pins and the trace missed, or that no input changes.
        - Three divergent follows in a row.  A state is hidden from the pins, and
          two follows can agree by chance, so no later follow is a proof
        - Another state of the generator after a follow.  The draw is hidden from
          the trace, or another thread draws
        - A class that gives no event for a change, which the walk of the model finds
        - No free tool id of sys.monitoring, no place for a plan or for a model
        - Some refused inputs, and no answer of a plan (MOST_REFUSED_INPUTS)
    """

    INPUT = "input"
    CODE = "code"
    MODEL = "model"


class Refusal(NamedTuple):
    """Why calls of a module run eagerly: a sentence with no period, the line of the program to change, or None when no
    line is known, and the calls that it stops."""

    reason: str
    place: str | None = None
    reach: RefusalReach = RefusalReach.CODE


class ProgramLine(NamedTuple):
    """One line of the program that a traced forward ran, with the count of the ops of the region before it."""

    ops_before: int
    code: types.CodeType
    line: int


class Binding(NamedTuple):
    """The values of some names of a namespace before a forward, for the search of a write of the forward.

    label names a name of the namespace for a person, with one place for the
    name.  is_whole is True when values holds each name of the namespace, so a
    name that the forward adds is a write too.
    """

    label: str
    namespace: Mapping[str, Any]
    values: dict[str, Any]
    is_whole: bool

    def written(self) -> Written | None:
        """The first name with another value than before, or None.  Linear in the names."""
        for name, value in self.values.items():
            if self.namespace.get(name, _ABSENT) is not value:
                return Written(self.label.format(name), name)
        if self.is_whole and len(self.namespace) != len(self.values):
            # CPython keeps caches of a class, such as its annotations, in
            # names with two underscores at each end.
            added = [name for name in self.namespace if name not in self.values and not name.startswith("__")]
            return Written(self.label.format(added[0]), added[0]) if added else None
        return None


class ObjectPin(NamedTuple):
    """One object whose class and whose __dict__ a forward reads, with both as they were before the forward.

    A new class or a new __dict__ fires no watcher of CPython, so each replay
    compares the two references (replay_module.cpp).  place names the object
    for a person.  namespace is None for an object with no __dict__, and
    _CLASS_ALONE for a class, whose names give events, and for an object whose
    class gives another __dict__ than CPython.
    """

    place: str
    holder: Any
    cls: type
    namespace: dict[str, Any] | None

    def written(self, classes: _ClassTable) -> Written | None:
        """What changed since the pin, with a text that is the object of a sentence, or None.  classes is the table of
        this pass over the pins."""
        if type(self.holder) is not self.cls:
            return Written(f"the class of {self.place}", "__class__")
        if self.namespace is not _CLASS_ALONE and classes.dict_for(self.holder) is not self.namespace:
            return Written(f"the __dict__ of {self.place} as a whole", "__dict__")
        return None


def _references_of(pins: Iterable[ObjectPin]) -> Iterator[Any]:
    """Each object, its class and its __dict__ in turn, as pinned_state gives them.  The class stands in the place of a
    __dict__ that does not count.  Linear in the objects."""
    return itertools.chain.from_iterable([(holder, cls, cls if namespace is _CLASS_ALONE else namespace)
                                          for _, holder, cls, namespace in pins])


def is_constant(value: Any) -> bool:
    """True when value is an immutable constant: None, a number, a text, an enum member, a dtype, a device, a range,
    a slice, a number or an element type of numpy, or a tuple or a frozenset of constants.  A row of a structured array of
    numpy is a view of the array, and a program can write the names of the fields of an element type, so the two are none.
    It runs no code of the value.  Linear in the items of a tuple, a frozenset and a slice."""
    if value is None or value is Ellipsis or value is NotImplemented:
        return True
    if _is_a(value, (bool, int, float, complex, str, bytes, enum.Enum, range, types.CodeType, torch.dtype, torch.device,
                     torch.layout, torch.memory_format)):
        return True
    if _is_a(value, slice):
        return is_constant((value.start, value.stop, value.step))
    if _is_a(value, (tuple, frozenset)):
        return all(map(is_constant, value))
    numpy = sys.modules.get("numpy")
    return numpy is not None and ((_is_a(value, numpy.generic) and not _is_a(value, numpy.void))
                                  or (_is_a(value, numpy.dtype) and value.names is None and value.subdtype is None))


def _call_of(instructions: list[Instruction], index: int) -> tuple[int, dict[int, Instruction]] | None:
    """The call of the global function that the instruction at index loads, or None when the code does another thing
    with the function or a jump runs inside the arguments.

    The result is the index of the call, and the instruction that made each
    argument, by its position from 1.  The walk counts the values of the
    arguments on the stack, so the arguments of an inner call do not count.
    Linear in the instructions of the arguments.
    """
    index += 1
    # LOAD_GLOBAL can push the empty slot of a call itself, with bit 0 of its argument.
    if not (instructions[index - 1].opname == "LOAD_GLOBAL" and instructions[index - 1].arg & 1):
        if index >= len(instructions) or instructions[index].opname != "PUSH_NULL":
            return None
        index += 1
    depth = 0
    makers: dict[int, Instruction] = {}
    for position in range(index, len(instructions)):
        instruction = instructions[position]
        if instruction.opcode in dis.hasjump:
            return None
        if instruction.opname == "CALL" and instruction.arg == depth:
            return position, makers
        depth += dis.stack_effect(instruction.opcode, instruction.arg, jump=False)
        if depth < 0:
            return None
        makers[depth] = instruction
    return None


def _is_text(instruction: Instruction | None) -> bool:
    """True when an instruction loads a text constant."""
    return instruction is not None and instruction.opname == "LOAD_CONST" and isinstance(instruction.argval, str)


def _has_constant_key(instructions: list[Instruction], index: int) -> bool:
    """True when the code reads the namespace that the instruction at index makes by one text constant: with a
    subscript, or with get().

    The text must be the whole key.  The code of get(f"rate_{stage}") starts with
    a text too, so the call must follow the text, or one loaded default.  A test
    such as "scale" in self.__dict__ loads its text before the object.
    """
    following = instructions[index + 1:index + 5]
    if len(following) < 2:
        return False
    if following[0].opname == "CONTAINS_OP":
        return index >= 2 and _is_text(instructions[index - 2]) and instructions[index - 1].opname.startswith("LOAD_FAST")
    if _is_text(following[0]):
        return following[1].opname in ("BINARY_OP", "STORE_SUBSCR", "DELETE_SUBSCR")
    if not (following[0].opname == "LOAD_ATTR" and following[0].argval == "get" and _is_text(following[1])):
        return False
    rest = following[2:]
    if len(rest) == 2 and rest[0].opname.startswith("LOAD_") and "ATTR" not in rest[0].opname:
        return rest[1].opname == "CALL" and rest[1].arg == 2
    return bool(rest) and rest[0].opname == "CALL" and rest[0].arg == 1


def _computed_reads(instructions: list[Instruction]) -> set[Read]:
    """The reads of a code object whose name or whose key the code computes.  Linear in the instructions."""
    found: set[Read] = set()
    for index, instruction in enumerate(instructions):
        if instruction.opcode not in dis.hasname:
            continue
        name = instruction.argval
        is_global = instruction.opname in ("LOAD_GLOBAL", "LOAD_NAME")
        call = _call_of(instructions, index) if is_global else None
        if name in _ATTRIBUTE_READERS:
            if call is None or not _is_text(call[1].get(2)):
                found.add(_COMPUTED_READ)
        elif name in _MODULE_LOOKUPS:
            found.add(_COMPUTED_READ)
        elif name == "attrgetter":
            if call is None or not all(_is_text(maker) for maker in call[1].values()):
                found.add(_NAMESPACE_READ)
        elif name in _NAMESPACE_FUNCTIONS and is_global:
            if call is None or not _has_constant_key(instructions, call[0]):
                found.add(_NAMESPACE_READ)
        elif name == "__dict__" and instruction.opname in ("LOAD_ATTR", "LOAD_SUPER_ATTR") and (
                not _has_constant_key(instructions, index)):
            found.add(_NAMESPACE_READ)
    return found


def _read_of(name: str) -> Read:
    """The read of an attribute by a name that no code holds.  Some names give each name of an object (WHOLE_NAMES)."""
    return _NAMESPACE_READ if name in WHOLE_NAMES else Read(ReadKind.ATTRIBUTE, name)


def _loads_self(code: types.CodeType, opcode: int, arg: int) -> bool:
    """True for an instruction that loads the local self in a method of a class of the program, so an attribute that the
    next instruction loads is one of its object and not one of a tensor."""
    owner = code.co_qualname.rpartition(".")[0]
    return (dis.opname[opcode].startswith("LOAD_FAST") and value_of(code, opcode, arg) == "self"
            and owner != "" and not owner.endswith("<locals>"))


def _hidden_reads(code: types.CodeType, opcodes: bytes, arguments: list[int] | bytes,
                  named: list[tuple[int, str]]) -> set[Read]:
    """The reads of a code object that give no event: a function of _HIDDEN_FUNCTIONS or of FACT_CALLS that the code
    loads and does not call at once, and a field of a tensor (TENSOR_FACTS).

    No event shows a call that C code makes, so the trace does not see the
    calls of map(torch.Tensor.tolist, rows), of sorted(rows, key=id) and of
    operator.methodcaller("tolist")(row).  A function that the code itself
    calls gives an event.  An attribute of another object with such a name
    counts too, but not one of self.  Linear in the names and in the constants.

    Args:
        code: The code object
        opcodes: The opcode of each instruction (units_of)
        arguments: The argument of each instruction
        named: The place and the name of each instruction with a name
    """
    functions: set[str] = set()
    facts: set[str] = set()
    readers: set[str] = set()
    for place, name in named:
        # The code goes on after each load, so an instruction with none after it loads nothing.
        if name not in _TOLD_NAMES or place + 1 == len(opcodes):
            continue
        before = None if place == 0 else (opcodes[place - 1], arguments[place - 1])
        if before is not None and _loads_self(code, *before):
            continue
        opname = dis.opname[opcodes[place]]
        if name in TENSOR_FACTS and opname.endswith("_ATTR"):
            facts.add(name)
        is_function = name in _HIDDEN_FUNCTIONS.get(opname, ()) or (
            name in FACT_CALLS and before is not None and value_of(code, *before) in _FACT_OWNERS)
        # Bit 0 of the argument, or the next instruction, pushes the empty slot of a call.
        is_value = not arguments[place] & 1 and opcodes[place + 1] != _PUSH_NULL
        if is_function and is_value:
            functions.add(name)
        if name in _READER_NAMES and is_value and opname == "LOAD_ATTR":
            readers.add(name)
    names = {name for _, name in named}
    texts = {text for text in code.co_consts if isinstance(text, str)}
    if names & _C_READERS:
        functions |= texts & (HOST_READS | FACT_CALLS)
    if names & _NAME_READERS:
        facts |= texts & TENSOR_FACTS.keys()
        readers |= texts & _READER_NAMES
    return {Read(kind, name) for kind, found in ((ReadKind.VALUE, functions), (ReadKind.FACT, facts),
                                                 (ReadKind.READER, readers)) for name in found}


@functools.lru_cache(maxsize=8192)
def reads_of(code: types.CodeType) -> frozenset[Read]:
    """Each name that a code object reads or binds outside of its own locals.  Linear in its instructions.

    The code of a nested function is another code object.  When the code reads
    names from texts, as getattr does, each text constant that is a name counts
    as an attribute, and as a global too when the code calls globals().  When
    it imports by a text, each text constant that is a name of a module counts
    as an import.  A name or a key that the code computes gives a read with no
    name (_computed_reads).  A function that C code can call and a field of a
    tensor give a read of the kinds VALUE and FACT too (_hidden_reads).
    """
    opcodes, arguments = units_of(code)
    named = [(place, value_of(code, opcode, arguments[place])) for place, opcode in enumerate(opcodes) if opcode in _NAME_KINDS]
    found = {Read(ReadKind.CELL, name) for name in code.co_freevars}
    found.update(new_record(Read, row) for row in {(_NAME_KINDS[opcodes[place]], name) for place, name in named})
    found |= _hidden_reads(code, opcodes, arguments, named)
    if not _COMPUTING_NAMES.isdisjoint(code.co_names):
        found |= _computed_reads(instructions_of(code))
    operators = operators_of(opcodes, arguments)
    if not _TEXT_OPCODES.isdisjoint(opcodes) or not _OPERATORS_OF_OBJECTS.isdisjoint(operators):
        found.add(_WHOLE_READ)
    if not _MERGE_OPCODES.isdisjoint(opcodes) or "|" in operators or "|=" in operators:
        # Code of C asks a mapping for its keys.
        found.add(Read(ReadKind.ATTRIBUTE, "keys"))
    names = {read.name for read in found}
    texts = [text for text in code.co_consts if isinstance(text, str)]
    has_place = False
    for place in (place for place, opcode in enumerate(opcodes) if opcode == _MATCH_CLASS):
        # A class pattern reads the names of a tuple.  A pattern by place reads the ones of __match_args__ too.
        found.update(Read(ReadKind.ATTRIBUTE, name) for name in value_of(code, opcodes[place - 1], arguments[place - 1]))
        has_place = has_place or arguments[place] != 0
    if has_place or not _NAMESPACE_METHODS.isdisjoint((*names, *texts)):
        found.add(_NAMESPACE_READ)
    if names & _NAME_READERS:
        # A name of a __dict__ can have any form, such as "encoder.rates", and attrgetter reads each part of a text.
        found.update(Read(ReadKind.ATTRIBUTE, part) for text in texts for part in (text, *text.split(".")))
        if "__dict__" in texts:
            found.add(_NAMESPACE_READ)
    if "globals" in names:
        found.update(Read(ReadKind.GLOBAL, text) for text in texts)
    if names & _MODULE_READERS:
        found.update(Read(ReadKind.IMPORT, text) for text in texts
                     if all(part.isidentifier() for part in text.split(".")))
    return frozenset(found)


@functools.lru_cache(maxsize=8192)
def nested_codes(code: types.CodeType) -> tuple[types.CodeType, ...]:
    """A code object and each code object nested in it, such as a lambda or a comprehension.  Linear in them."""
    found = [code]
    for constant in code.co_consts:
        if inspect.iscode(constant):
            found.extend(nested_codes(constant))
    return tuple(found)


class _CodeNames(NamedTuple):
    """The names of reads_of for one code object, by their kind."""

    attributes: frozenset[str]
    globals: frozenset[str]
    imports: tuple[str, ...]
    is_computed: bool
    reads_namespace: bool
    shows_objects: bool
    own_names: frozenset[str]
    reads_inside: bool
    checks_abc: bool


@functools.lru_cache(maxsize=8192)
def _names_of(code: types.CodeType) -> _CodeNames:
    """The names that a code object reads (reads_of), sorted by their kind.  A code object never changes, so the cache
    keeps them for each later prepare.  Linear in the reads."""
    reads = reads_of(code)
    kinds = {read.kind for read in reads}
    return _CodeNames(frozenset(read.name for read in reads if read.kind is ReadKind.ATTRIBUTE),
                      frozenset(read.name for read in reads if read.kind is ReadKind.GLOBAL),
                      tuple(sorted(read.name for read in reads if read.kind is ReadKind.IMPORT)),
                      ReadKind.COMPUTED in kinds, ReadKind.NAMESPACE in kinds, ReadKind.WHOLE in kinds,
                      frozenset(name for name in (*code.co_names, *code.co_consts) if type(name) is str and name in _OWN_NAMES),
                      not _INSIDE_NAMES.isdisjoint(code.co_names), not _ABC_CHECKS.isdisjoint(code.co_names))


def _module_names(name: str, namespace: dict[str, Any]) -> list[str]:
    """The keys of sys.modules that an import of a name in code with the globals namespace can read.

    The instruction of a relative import does not hold the package, so the
    name counts in each parent package of the code.  Linear in the parts of
    the name of the package.
    """
    package = namespace.get("__package__")
    parts = package.split(".") if type(package) is str and package != "" else []
    parents = [".".join(parts[:count]) for count in range(1, len(parts) + 1)]
    names = [name, name.partition(".")[0], *(f"{parent}.{name}" if name else parent for parent in parents)]
    return [candidate for candidate in dict.fromkeys(names) if candidate]


def _imported_modules(name: str, namespace: dict[str, Any]) -> list[types.ModuleType]:
    """The loaded modules that an import of a name in code with the globals namespace can give."""
    found = (sys.modules.get(candidate) for candidate in _module_names(name, namespace))
    return [module for module in found if module is not None]


def _is_library_name(name: Any) -> bool:
    """True for the name of a module of torch, of numpy, of the builtins or of the standard library."""
    return isinstance(name, str) and name.partition(".")[0] in _LIBRARY_ROOTS


def _is_library(value: Any) -> bool:
    """True when value is a module, a class or a function of torch, of numpy, of the builtins or of the standard
    library.  An object is none of them, also when its class is."""
    if _is_a(value, types.ModuleType):
        return _is_library_name(_dict_of_module(value).get("__name__"))
    return _is_library_name(_read_attribute(value, "__module__"))


def _is_library_namespace(value: Any) -> bool:
    """True when value is a module or a class of a library, whose names a program can change."""
    return _is_a(value, (types.ModuleType, type)) and _is_library(value)


def _name_of_namespace(holder: types.ModuleType | type) -> str:
    """The name of a module, or the one of a class with its module, for a person."""
    if _is_a(holder, type):
        return f"{_module_of(holder)}.{_class_field(holder, '__qualname__')}"
    return str(_dict_of_module(holder).get("__name__"))


# The classes of the values that hold names for a reader.
_NAMESPACES = (types.ModuleType, type)


def _read_namespaces(attributes: AbstractSet[str], holders: Iterable[Any], libraries: dict[int, bool] | None = None,
                     hear: Callable[[Any], Any] | None = None) -> Iterator[tuple[Any, set[str]]]:
    """Each module and each class of a library among the holders, and each one that a name of attributes gives there,
    with the names of attributes that it holds.

    A class holds the names of the classes that it derives from too.  libraries
    keeps what is one, by the id, for more calls over the same holders, which live
    that long.  hear gets each one before the read of its names (_Door).  Linear in
    the names for each module and each class.
    """
    libraries = {} if libraries is None else libraries
    # Most values of a namespace are functions, which hold no names.
    pending = [holder for holder in holders if issubclass(type(holder), _NAMESPACES)]
    seen: set[int] = set()
    while pending:
        holder = pending.pop()
        if id(holder) in seen:
            continue
        seen.add(id(holder))
        is_library = libraries.get(id(holder))
        if is_library is None:
            is_library = libraries[id(holder)] = _is_library_namespace(holder)
        if not is_library:
            continue
        if hear is not None:
            hear(holder)
        held: set[str] = set()
        for owner in holder.__mro__ if _is_a(holder, type) else (holder,):
            namespace = vars(owner)
            names = attributes & namespace.keys()
            held |= names
            pending.extend(value for value in map(namespace.__getitem__, names) if issubclass(type(value), _NAMESPACES))
        yield holder, held


def _is_a(value: Any, kinds: type | tuple[type, ...]) -> bool:
    """True when the class of a value is one of the kinds or derives from one.

    isinstance() asks the value for __class__ too, and that can run code of a
    program.  The trace runs inside the forward of a program, so it runs none.
    """
    kind = type(value)
    return kind is kinds or issubclass(kind, kinds)


def _is_exactly(value: Any, kinds: Iterable[type]) -> bool:
    """True when the class of a value is one of the kinds.  The operator in would ask a metaclass of the program for ==."""
    return any(type(value) is kind for kind in kinds)


def _is_parameter(tensor: torch.Tensor) -> bool:
    """True for a parameter, also for one of a subclass, which torch marks with an attribute of the object."""
    return _is_a(tensor, torch.nn.Parameter) or (
        object.__getattribute__(tensor, "__dict__").get("_is_param") is True)


def _class_field(cls: type, name: str) -> Any:
    """A field of a class (_CLASS_FIELDS), read with no code of its metaclass."""
    return _CLASS_FIELDS[name].__get__(cls)


def _find_in_class(cls: type, name: str) -> Any:
    """What the dicts of a class and of its bases hold for a name, or _ABSENT.  Linear in the bases."""
    for base in _class_field(cls, "__mro__"):
        found = _class_field(base, "__dict__").get(name, _ABSENT)
        if found is not _ABSENT:
            return found
    return _ABSENT


def _read_attribute(value: Any, name: str, default: Any = None) -> Any:
    """An attribute of an object, read with no code of a program, or the default.

    The object gives its attribute itself when only code of C answers, as for a
    function of C also of an extension with a class of its own.  It does not
    when its class has a __getattr__, a __getattribute__ or a property in Python
    code, or when it passes the question on to another object (_FORWARDING).
    Then the class decides: a text there, or a field of C.
    """
    kind = type(value)
    if kind is types.FunctionType or kind is types.BuiltinFunctionType or kind is types.MethodDescriptorType:
        return _ATTRIBUTE_READERS["getattr"](value, name, default)
    if issubclass(kind, type):
        return _class_field(value, name) if name in _CLASS_FIELDS else default
    found = _find_in_class(kind, name)
    is_field = _is_a(found, (types.GetSetDescriptorType, types.MemberDescriptorType))
    has_code = any(hook is not _ABSENT and not _is_a(hook, types.WrapperDescriptorType)
                   for hook in (_find_in_class(kind, "__getattribute__"), _find_in_class(kind, "__getattr__")))
    if not has_code and not _is_a(value, _FORWARDING) and (is_field or found is _ABSENT or type(found) is str):
        return _ATTRIBUTE_READERS["getattr"](value, name, default)
    return found.__get__(value) if is_field else found if type(found) is str else default


def _dict_of(value: Any) -> dict[str, Any] | None:
    """The __dict__ of an object, read with no code of a program, or None for an object that has none and for a class of
    the program that gives another one."""
    return _read_attribute(value, "__dict__")


def _dict_of_module(module: Any) -> dict[str, Any]:
    """The __dict__ of a module, read with no code of it, or an empty dict for another object."""
    return _MODULE_DICT.__get__(module) if _is_a(module, types.ModuleType) else {}


def _module_of(function: Any) -> str:
    """The name of the module of a function, of a method or of a class, or an empty text when it names none.  Another
    object has the module of its class."""
    while _is_a(function, types.MethodType):
        function = function.__func__
    module = _read_attribute(function, "__module__")
    if module is None:
        # A method of C names the class that defines it, or the object or the
        # module that it is bound to.
        owner = _read_attribute(function, "__objclass__")
        owner = _read_attribute(function, "__self__") if owner is None else owner
        if _is_a(owner, types.ModuleType):
            module = _dict_of_module(owner).get("__name__")
        elif owner is not None:
            module = _class_field(owner if _is_a(owner, type) else type(owner), "__module__")
    return module if type(module) is str else ""


def _gives_address(function: Any, first: Any) -> bool:
    """True for a call that gives the address of an object that is no tensor: id(), and the default hash and text of an
    object.  Linear in the bases of its class."""
    if first is sys.monitoring.MISSING or _is_a(first, torch.Tensor):
        return False
    if function is hash:
        return _find_in_class(type(first), "__hash__") is object.__hash__
    if function is repr or function is str:
        return (_find_in_class(type(first), "__repr__") is object.__repr__
                and (function is repr or _find_in_class(type(first), "__str__") is object.__str__))
    return any(function is known for known in _IDENTITY_FUNCTIONS)


def _variable_of(function: Any, first: Any) -> contextvars.ContextVar | None:
    """The ContextVar whose get, set or reset a call runs, or None for a call of another function.  No class derives from
    ContextVar."""
    if type(function) is types.BuiltinFunctionType:
        first = function.__self__
    elif type(function) is not types.MethodDescriptorType or function.__objclass__ is not contextvars.ContextVar:
        return None
    return first if type(first) is contextvars.ContextVar else None


def _unseen_state_of(function: Any) -> str | None:
    """What a call of a program to a function or a class can read that no watch of a replay sees, as the end of a
    sentence, or None for a call whose result the pins hold.

    The walk follows the Python code of a program and of its packages, and the
    trace has its own rules for torch.  So three kinds stay: a function of the
    standard library outside of _PURE_MODULES, a setting of numpy, and a
    function of a C extension that the pins do not know.  Such an extension can
    keep a state, and it can run ops that do not reach the Vigil.
    """
    module = _module_of(function)
    # The C half of a module of the standard library has a name with an
    # underscore, such as _functools.
    package = module.partition(".")[0]
    if package.lstrip("_") in _PURE_MODULES or package in ("", "torch"):
        return None
    name = _read_attribute(function, "__name__")
    if package == "numpy":
        return "which reads or changes a setting of numpy" if name in _NUMPY_SETTINGS else None
    if package in ("threading", "_thread") and name in _THREAD_CALLS:
        return None
    if package in sys.stdlib_module_names:
        return "which can read a state of the process"
    loader = _dict_of_module(sys.modules.get(module)).get("__loader__")
    if _is_a(loader, importlib.machinery.ExtensionFileLoader) or _is_a(function, _C_CALLABLES):
        return "which is code of a C extension that no watch of a replay sees"
    return None


def _classes_of_tensors() -> Iterator[type]:
    """torch.Tensor and each class that derives from it.  Linear in them."""
    classes = [torch.Tensor]
    while classes:
        cls = classes.pop()
        classes += type.__subclasses__(cls)
        yield cls


def _inner_function(function: Any) -> Any:
    """The function that a partial and the __call__ of a function of C call in the end."""
    while True:
        if _is_a(function, functools.partial):
            function = _read_attribute(function, "func")
        elif type(function) is types.MethodWrapperType and function.__name__ == "__call__":
            function = function.__self__
        else:
            return function


def _entry_of(function: Any) -> Any:
    """What stands for a callable object in the table of calls_of_c.py: the descriptor in its class for a method of C
    that is bound to an object, the __call__ of its class for an object, and the function or the class itself."""
    kind = type(function)
    if _is_a(function, (type, types.FunctionType, types.MethodDescriptorType, types.WrapperDescriptorType,
                        types.ClassMethodDescriptorType)):
        return function
    if kind is not types.BuiltinFunctionType and kind is not types.MethodWrapperType:
        return _find_in_class(kind, "__call__")
    owner = function.__self__
    if owner is None or _is_a(owner, types.ModuleType):
        return function
    # super() gives a method of C also when a class of the program has its own one with that name.
    classes = (*(_class_field(owner, "__mro__") if _is_a(owner, type) else ()), *_class_field(type(owner), "__mro__"))
    found = (_class_field(cls, "__dict__").get(function.__name__) for cls in classes)
    return next((value for value in found if _is_a(value, _C_CALLABLES)), function)


def _is_of_numpy(function: types.FunctionType) -> bool:
    """True for a Python function of numpy."""
    module = function.__module__
    return type(module) is str and module.partition(".")[0] == "numpy"


def _kind_of_class(cls: type) -> CallKind | None:
    """The kind of a call that makes an object of a class: the one of each function of C and of numpy that it runs, or
    None when the table does not hold one of them.  np.memmap reads a file, and the calls of numpy itself have no judge."""
    kinds = {CallKind.QUIET}
    for owner, name in ((type(cls), "__call__"), (cls, "__new__"), (cls, "__init__")):
        maker = _find_in_class(owner, name)
        maker = maker.__func__ if _is_a(maker, staticmethod) else maker
        if not _is_a(maker, types.FunctionType) or _is_of_numpy(maker):
            kinds.add(kind_of(maker))
    return CallKind.QUIET if kinds == {CallKind.QUIET} else None


def _kind_of_call(function: Any) -> CallKind | None:
    """The kind of a call of an object, QUIET for code of Python, which gives events, or None for a function of C that
    the table does not hold.  The calls of numpy itself have no judge (_is_quiet_file), so the table holds its Python
    functions too, and each of its functions by itself and not by its class."""
    entry = _entry_of(function)
    if _is_a(entry, types.FunctionType) and not _is_of_numpy(entry):
        return CallKind.QUIET
    kind = kind_of(function) or kind_of(entry)
    if kind is not None:
        return kind
    if _is_a(function, type) and _kind_of_class(function) is not None:
        return CallKind.QUIET
    # An object that a program can call has the name and the module of its class.
    named = function if _is_a(function, (type, *_C_CALLABLES)) else type(function)
    package, _, module = _module_of(named).partition(".")
    if package == "torch":
        # An operator of torch.ops has a module of its own.
        return CallKind.QUIET if module.startswith("_ops.") else kind_in_torch(_read_attribute(named, "__name__", ""))
    return None


def _is_function_of_c(value: Any) -> bool:
    """True for a function, a static class or a callable object of C, which holds no name of a program."""
    if _is_a(value, type):
        return not _class_field(value, "__flags__") & _HEAP_CLASS
    return callable(value) and not _is_a(_entry_of(value), types.FunctionType)


@functools.lru_cache(maxsize=4096)
def _instruction_at(code: types.CodeType, offset: int) -> tuple[str, int]:
    """The name of an instruction and its argument.  Python copies the whole code for each look at it."""
    return dis.opname[code.co_code[offset]], code.co_code[offset + 1]


def _is_bound(function: Any) -> bool:
    """True for a method of C that is bound to an object.  A function of a module names it, also one of pybind11, whose
    owner is a record of its own."""
    return _is_a(function, types.MethodWrapperType) or (
        _is_a(function, types.BuiltinFunctionType) and function.__module__ is None and function.__self__ is not None)


def _unwrap_call(function: Any, first: Any) -> tuple[Any, Any]:
    """The function that a call runs in the end behind a method, a partial, a memo and the __call__ of a function, with
    its first argument as far as it is known.  A program can make a ring of memos, and no table holds a memo itself."""
    seen: set[int] = set()
    while id(function) not in seen:
        seen.add(id(function))
        if _is_a(function, types.MethodType):
            function, first = function.__func__, function.__self__
        elif _is_a(function, (staticmethod, classmethod)):
            function = function.__func__
        elif _is_a(function, functools.partial):
            given = _read_attribute(function, "args")
            function, first = _read_attribute(function, "func"), given[0] if given else first
        elif _is_a(function, functools._lru_cache_wrapper):
            function = vars(function).get("__wrapped__", function)
        elif type(function) is types.MethodWrapperType and function.__name__ == "__call__":
            function = function.__self__
        else:
            break
    return function, first


class _Load(NamedTuple):
    """One instruction before a call, with the count of the values that it adds to the stack, or None for a jump."""

    opname: str
    arg: int | None
    argval: Any
    symbol: str
    offset: int
    effect: int | None


@functools.lru_cache(maxsize=256)
def _loads_in(code: types.CodeType) -> tuple[_Load, ...]:
    """The instructions of a code object.  One that loads two locals counts as two.  Linear in them."""
    found = []
    for instruction in instructions_of(code):
        opname, arg, argval = instruction.opname, instruction.arg, instruction.argval
        if opname.startswith("LOAD_FAST") and type(argval) is tuple:
            found += [_Load("LOAD_FAST", None, name, "", instruction.offset, 1) for name in argval]
        else:
            effect = None if instruction.opcode in dis.hasjump else dis.stack_effect(instruction.opcode, arg)
            found.append(_Load(opname, arg, argval, instruction.symbol, instruction.offset, effect))
    return tuple(found)


def _parts_before(loads: tuple[_Load, ...], count: int) -> list[tuple[_Load, ...]]:
    """The instructions that make each of the last count values on the stack.  A value with a jump, such as one with an
    if, and each value before it are left out.  Linear in the instructions."""
    parts: list[tuple[_Load, ...]] = []
    end = len(loads)
    while len(parts) < count:
        start, depth = end, 0
        while depth < 1:
            start -= 1
            if start < 0 or loads[start].effect is None:
                return parts[::-1]
            depth += loads[start].effect
        parts.append(loads[start:end])
        end = start
    return parts[::-1]


def _arguments_of(code: types.CodeType, offset: int) -> tuple[list[tuple[_Load, ...]], int, tuple[str, ...]] | None:
    """The instructions of the last arguments of a call, the count of all its arguments, and the names of its keywords,
    which stand at the end, or None for a call with a star."""
    loads = _loads_in(code)
    index = next(index for index, load in enumerate(loads) if load.offset == offset)
    call = loads[index]
    if call.opname not in ("CALL", "CALL_KW") or call.arg is None:
        return None
    names = loads[index - 1].argval if call.opname == "CALL_KW" else ()
    parts = _parts_before(loads[:index - (call.opname == "CALL_KW")], call.arg)
    # A := in an argument can give another value to a name that the call loaded before it.
    has_store = any(load.opname.startswith("STORE_") for part in parts for load in part)
    return None if has_store else (parts, call.arg, names)


def _runs_after(parts: list[tuple[_Load, ...]], part: tuple[_Load, ...]) -> bool:
    """True when an argument after a part of a call runs a function, which can give the name in that part another value
    before the call.  A constant, a local with no cell and a function that the code makes on the spot keep theirs."""
    if part[-1].opname in _MAKE_FUNCTION or part[-1].opname.startswith(("LOAD_CONST", "LOAD_SMALL_INT", "LOAD_FAST")):
        return False
    return any(load.opname.startswith("CALL") for later in parts[parts.index(part) + 1:] for load in later)


def _loaded_value(loads: tuple[_Load, ...], frame: types.FrameType) -> Any:
    """What some instructions push, or _ABSENT when the names of the frame do not tell it.  It runs no code of the
    program.

    It knows a constant, a global, a local, an attribute of either, an item of a
    list, a tuple or a dict, a function that the code makes on the spot, and a getter
    of the module operator.
    """
    last = loads[-1]
    if last.opname in _MAKE_FUNCTION:
        # Its code gives events, so any function of Python stands for it.
        return _loaded_value
    if last.opname in ("LOAD_CONST", "LOAD_SMALL_INT"):
        return last.argval
    if last.opname == "LOAD_GLOBAL":
        return frame.f_globals.get(last.argval, frame.f_builtins.get(last.argval, _ABSENT))
    if last.opname.startswith("LOAD_FAST") or last.opname == "LOAD_DEREF":
        return frame.f_locals.get(last.argval, _ABSENT)
    if last.opname == "CALL":
        maker, given = _loaded_call(loads, frame)
        if any(value is _ABSENT for value in given):
            return _ABSENT
        if maker is functools.cmp_to_key and len(given) == 1:
            # The code of C calls the function for two items.
            return given[0]
        if maker is operator.itemgetter or (maker is operator.attrgetter and all(type(name) is str for name in given)):
            return maker(*given)
        return _ABSENT
    if last.opname == "BINARY_OP" and last.symbol == "[]" and len(parts := _parts_before(loads[:-1], 2)) == 2:
        owner, key = (_loaded_value(part, frame) for part in parts)
        if _is_exactly(owner, (list, tuple, dict)) and _is_exactly(key, (int, str)):
            with contextlib.suppress(LookupError, TypeError):
                return owner[key]
        return _ABSENT
    if last.opname != "LOAD_ATTR" or last.arg & 1:
        return _ABSENT
    return _attribute_of(_loaded_value(loads[:-1], frame), last.argval)


def _attribute_of(owner: Any, name: str) -> Any:
    """What an object gives for a name with no code of the program, a method with no object, or _ABSENT when the object
    does not tell it."""
    if owner is _ABSENT or _is_a(owner, types.ModuleType):
        return _dict_of_module(owner).get(name, _ABSENT)
    # A class can give the attribute in Python code, or in another class of C.
    if not _is_a(_find_in_class(type(owner), "__getattribute__"), types.WrapperDescriptorType) or _is_a(owner, _FORWARDING):
        return _ABSENT
    if _is_a(owner, type):
        # A class gives a function itself, such as str.lower, when its metaclass has nothing with that name.
        found = _find_in_class(owner, name) if _find_in_class(type(owner), name) is _ABSENT else _ABSENT
        return found if _is_a(found, _METHODS) or _find_in_class(type(found), "__get__") is _ABSENT else _ABSENT
    found, own = _find_in_class(type(owner), name), _read_attribute(owner, "__dict__")
    if _is_a(found, _METHODS) or _find_in_class(type(found), "__get__") is _ABSENT:
        return own.get(name, found) if type(own) is dict else found
    return _ABSENT


def _loaded_call(loads: tuple[_Load, ...], frame: types.FrameType) -> tuple[Any, list[Any]]:
    """The function and the arguments of an inner call with no keyword, each one _ABSENT when the frame does not tell it.
    An argument can be an object whose == raises an error, so only "is" compares one."""
    parts = _parts_before(loads[:-1], loads[-1].arg)
    head = loads[:len(loads) - 1 - sum(map(len, parts))]
    # The empty slot of the call stands after the function, or LOAD_GLOBAL pushes it too.
    head = head[:-1] if head and head[-1].opname == "PUSH_NULL" else head
    given = [_loaded_value(part, frame) for part in parts]
    return (_loaded_value(head, frame) if head and len(parts) == loads[-1].arg else _ABSENT), given


def _told_values(loads: tuple[_Load, ...], frame: types.FrameType) -> list[Any] | None:
    """The objects that one argument of a call is made of, or None when its instructions do not tell them.

    A container that the code makes for the call is made of its items.  An item that
    the frame does not tell counts as its container or its array.  The shape and the
    device of a tensor are constants that the plan compares.  A function of numpy got
    plain values alone, so it gives one (_is_plain).  Linear in the instructions.
    """
    last = loads[-1]
    if last.opname == "LOAD_ATTR" and last.argval in ("shape", "ndim", "dtype", "device") and _is_a(
            _loaded_value(loads[:-1], frame), torch.Tensor):
        return []
    maker = _loaded_call(loads, frame)[0] if last.opname == "CALL" else _ABSENT
    if any(maker is known for known in _GIVE_NUMBERS) or kind_of(maker) is CallKind.PLAIN:
        return []
    value = _loaded_value(loads, frame)
    if value is not _ABSENT or not (last.opname.startswith("BUILD_") or last.opname in _TAKE_VALUES):
        return None if value is _ABSENT else [value]
    count = 1 - last.effect
    parts = _parts_before(loads[:-1], count)
    told = [_told_values(part, frame) for part in parts]
    if len(parts) != count or None in told:
        return None
    values = list(itertools.chain.from_iterable(told))
    is_item = last.symbol == "[]" and len(values) > 0 and (
        _is_exactly(values[0], (list, tuple, dict)) or is_array(values[0]))
    is_known = last.opname not in ("BINARY_OP", "COMPARE_OP", "UNARY_NEGATIVE") or is_item or all(
        id(type(value)) in _PLAIN_CONSTANTS or is_array(value) for value in values)
    return values if is_known else None


def _reached_from(values: list[Any]) -> list[Any]:
    """Some values, the items of each list, tuple and dict in them, and the object of each method of C.  Linear in them."""
    reached, pending, seen = [], list(values), set()
    while pending:
        value = pending.pop()
        if id(value) in seen:
            continue
        seen.add(id(value))
        reached.append(value)
        if type(value) is list or type(value) is tuple:
            pending.extend(value)
        elif type(value) is dict:
            pending.extend((*value, *value.values()))
        elif _is_a(value, (types.BuiltinFunctionType, types.MethodWrapperType)) and not _is_a(value.__self__, types.ModuleType):
            pending.append(value.__self__)
    return reached


def _is_plain(value: Any) -> bool:
    """True when a function of numpy asks a value for nothing that a program can write: a constant, a tensor, whose class
    tells each question, an array, a class of numbers of C, or a list or a tuple of them.  The walk refuses a forward that
    reads an array of the program, so the forward made this one.  Linear in the items."""
    return all(is_constant(item) or _is_exactly(item, (list, tuple)) or _is_a(item, torch.Tensor) or is_array(item)
               or (_is_a(item, type) and is_class_of_numbers(item) and _is_function_of_c(item))
               for item in _reached_from([value]))


def _is_data(value: Any) -> bool:
    """True for a plain value that is no array and has no tensor inside.  A maker of tensors reads a tensor in a list on the
    host, and no op of the record shows it.  It copies an array with an op, which reads a tensor on the memory of the array
    that no plan holds.  Linear in the items."""
    return not is_array(value) and _is_plain(value) and not any(_is_a(item, torch.Tensor) for item in _reached_from([value]))


@functools.lru_cache(maxsize=1024)
def _is_quiet_file(name: str) -> bool:
    """True for a file whose calls give a forward no value of an object: the log and the warnings, and the code of numpy,
    whose functions got plain values alone (_is_plain)."""
    path, numpy = _real_path(name), sys.modules.get("numpy")
    warners = (_STANDARD_DIRECTORY + "warnings.py", _STANDARD_DIRECTORY + "_py_warnings.py")
    return path in warners or path.startswith(_directory_of(logging)) or (
        numpy is not None and path.startswith(_directory_of(numpy)))


def _name_of_field(descriptor: Any) -> str | None:
    """The name of a field of a tensor that a descriptor of C reads, or None for another object."""
    if not _is_a(descriptor, _DESCRIPTORS):
        return None
    return descriptor.__name__ if issubclass(descriptor.__objclass__, torch._C.TensorBase) else None


def _name_of_descriptor(function: Any) -> str | None:
    """The name that the function __get__ of a descriptor reads from a tensor, or None for another function."""
    is_get = type(function) is types.MethodWrapperType and function.__name__ == "__get__"
    return _name_of_field(function.__self__) if is_get else None


class _CallFacts(NamedTuple):
    """What the judges of a call know of a function of C from what never changes on it (_facts_of).

    CPython gives no way to write the name of such a function, the object that it
    is bound to and the class that defines it, and the tables of this module hold
    for the process.  So these facts hold as long as the object lives, and it
    stands here too, so no other object gets its id.  A program can write its
    __module__, so that is none of them, and each call reads it again.  Whether
    PyTorch knows the name is none of them, because most functions need no answer
    and the first question for a name takes some time (tensor_names.py).

    Attributes:
        function: The function itself
        name: Its name
        is_listed: True when a table holds it or its name, so that some judge can find something in each call of it
        is_held_flag: True for a flag of torch that each plan compares (_HELD_FLAGS)
        is_in_table: True when the table of calls_of_c.py holds the function itself, and not only a name of torch
        is_quiet: True when the table knows it as a quiet one that asks no mapping for its names
    """

    function: Any
    name: str
    is_listed: bool
    is_held_flag: bool
    is_in_table: bool
    is_quiet: bool


# The facts of the functions of C that the traces of the process met, by the id of the function.  A process has a few
# thousand of them, and a function past the bound takes the way of the whole judge.
_CALL_FACTS: dict[int, _CallFacts] = {}
_MOST_CALL_FACTS = 8192


def _is_lasting(function: types.BuiltinFunctionType) -> bool:
    """True for a function of C that stays the same object: one of a module, or one that stands in the dict of its class
    of C, such as object.__new__ and torch.relu, or in the one of torch._C, whose functions of pybind11 have a record of
    their own as the owner.

    Another function of a class, such as dict.fromkeys, is a new object at each
    access, and it keeps its class alive.  The class can be one of the program.
    """
    owner, name = function.__self__, function.__name__
    if _is_a(owner, (types.NoneType, types.ModuleType)) or vars(torch._C).get(name) is function:
        return True
    return (_is_a(owner, type) and not _class_field(owner, "__flags__") & _HEAP_CLASS
            and _class_field(owner, "__dict__").get(name) is function)


def _facts_of(function: Any) -> _CallFacts | None:
    """The facts of a function of C that stays the same object, or None for each other object, whose life and whose
    place the facts must not take."""
    facts = _CALL_FACTS.get(id(function))
    if facts is not None:
        return facts
    kind = type(function)
    if kind is not types.MethodDescriptorType and not (kind is types.BuiltinFunctionType and _is_lasting(function)):
        return None
    if len(_CALL_FACTS) >= _MOST_CALL_FACTS:
        return None
    name = function.__name__
    is_held_flag = name in _HELD_FLAGS
    listed = (*_THREAD_STARTS, *_IMPORTS, *_WEAK_READERS, *_IDENTITY_FUNCTIONS, _TO_OF_CLASS)
    names = (_KEYED_FUNCTIONS, HOST_READS, compared_names(), _HANDED_READERS)
    in_table = kind_of(function)
    is_quiet = (kind_in_torch(name) if in_table is None else in_table) is CallKind.QUIET and not names_asked(function)
    is_listed = not is_quiet or any(function is one for one in listed) or any(name in table for table in names) or (
        name.startswith(_FLAG_NAMES) and not is_held_flag)
    facts = _CallFacts(function, name, is_listed, is_held_flag, in_table is not None, is_quiet)
    _CALL_FACTS[id(function)] = facts
    return facts


def _is_handing_call(code: types.CodeType, offset: int, function: Any) -> bool:
    """True for a call of a function of C that can call another one than its first argument, such as sorted() with a
    key."""
    if _is_a(function, type):
        return issubclass(function, _HANDING_CLASSES)
    is_keyed = _is_a(function, (types.BuiltinFunctionType, types.MethodDescriptorType)) and (
        function.__name__ in _KEYED_FUNCTIONS)
    return is_keyed and dis.opname[code.co_code[offset]] != "CALL"


def _is_reader(function: Any) -> bool:
    """True for a function of _READER_NAMES that takes the object to read as an argument."""
    return type(function) is types.WrapperDescriptorType and function.__name__ in _READER_NAMES


@functools.lru_cache(maxsize=1024)
def _names_only_classes(code: types.CodeType) -> bool:
    """True when each read of a name of _OWN_NAMES in a code object is one of a class: type(x).__name__ or
    x.__class__.__name__.  Linear in the instructions."""
    instructions = instructions_of(code)
    of_class = {index + 1 for index, instruction in enumerate(instructions) if instruction.argval == "__class__"}
    for index, instruction in enumerate(instructions):
        if instruction.opname == "LOAD_GLOBAL" and instruction.argval == "type":
            call = _call_of(instructions, index)
            of_class |= set() if call is None else {call[0] + 1}
    reads = {index for index, instruction in enumerate(instructions)
             if instruction.opcode in dis.hasname and instruction.argval in _OWN_NAMES}
    return reads <= of_class and frozenset(_OWN_NAMES).isdisjoint(
        text for text in code.co_consts if isinstance(text, str))


@functools.lru_cache(maxsize=1024)
def _can_take_a_tensor(name: str, text: str) -> bool:
    """True when the signature of a function of C with this name and this text names a tensor among the arguments, or
    when the text has no signature.  pybind11 writes the signature of each of its functions into the text of the
    function.  The cache holds texts and no function, because a function can hold the object that it is bound to.
    Linear in the text."""
    signatures = re.findall(re.escape(name) + r"\((.*)\) ->", text)
    return not signatures or any("Tensor" in arguments for arguments in signatures)


@functools.lru_cache(maxsize=1024)
def _names_of_super(code: types.CodeType) -> dict[int, str]:
    """The name of each attribute of super() that a code object reads, by the offset of the instruction.  Linear in the
    instructions."""
    return {instruction.offset: instruction.argval for instruction in instructions_of(code)
            if instruction.opname == "LOAD_SUPER_ATTR"}


def _find_lists(value: Any) -> tuple[tuple[tuple[list[Any], tuple[Any, ...] | None], ...], bool]:
    """Each list that a look for a plain value reads, with its items or with None for more than _MOST_KEPT_ITEMS of them, and
    True for a plain value.

    A plain value is an object of exactly one of the classes of _PLAIN_CONSTANTS,
    or an exact list or tuple of plain values with at most _MOST_ITEMS items in all.
    The look ends at the first value that is none.  Each copy is one call of C, so
    another thread can write the list meanwhile.  Linear in the items.
    """
    parts, pending, count = [], [value], 0
    while pending:
        found = pending.pop()
        if type(found) is not list and type(found) is not tuple:
            if id(type(found)) not in _PLAIN_CONSTANTS:
                return tuple(parts), False
            continue
        count += len(found)
        items = None if len(found) > _MOST_KEPT_ITEMS else tuple(found)
        if type(found) is list:
            parts.append((found, items))
        if count > _MOST_ITEMS or items is None:
            return tuple(parts), False
        if not _PLAIN_CONSTANTS.issuperset(map(id, map(type, items))):
            pending.extend(items)
    return tuple(parts), True


def _lists_in(value: Any) -> tuple[tuple[list[Any], tuple[Any, ...]], ...] | None:
    """Each list in a plain value with its items, or None for a value that is not plain (_find_lists)."""
    parts, is_plain = _find_lists(value)
    return parts if is_plain else None


def _ordered_items(rows: list[Any] | set[Any] | collections.OrderedDict[Any, Any]) -> tuple[Any, ...]:
    """The items of a list or of a set, or the keys of an OrderedDict, in their order, read with no code of a subclass."""
    return tuple(rows) if type(rows) in (list, set) else tuple(collections.OrderedDict.__iter__(rows))


def _hashes_in_c(key: Any) -> bool:
    """True when the hash and the compare of a key run no code of Python, so a replay can walk an OrderedDict with it.

    The iterator of an OrderedDict looks each key up.  Linear in the items of a tuple.
    """
    if _is_a(key, tuple) and not all(map(_hashes_in_c, tuple.__iter__(key))):
        return False
    return id(type(key)) in _PLAIN_CONSTANTS or all(
        _is_a(_find_in_class(type(key), name), types.WrapperDescriptorType) for name in ("__hash__", "__eq__"))


def _is_fixed_set(items: tuple[Any, ...]) -> bool:
    """True when the items of a set are constants and classes, and a question for an item runs no code of Python.  Linear in
    the items."""
    return all((is_constant(item) or _is_a(item, type)) and _hashes_in_c(item) for item in items)


def _counts_of(memo: Any) -> tuple[int, int, int]:
    """The hits, the misses and the entries of a memo."""
    hits, misses, _, count = memo.cache_info()
    return hits, misses, count


def _results_of(memo: Any) -> tuple[dict[Any, Any], list[Any]] | None:
    """The dict of a memo of functools.lru_cache and its results, or None for a memo with more than _MOST_ITEMS results or
    with other parts than CPython 3.14 gives it.

    The collector shows the parts in one call of C, so another thread can use the
    memo meanwhile: the class, the key, the result and the class of each entry of
    a memo with a bound, the dict, the function, a marker, two classes and the
    __dict__.
    """
    if memo.cache_info().currsize > _MOST_ITEMS:
        return None
    parts = gc.get_referents(memo)
    if len(parts) < 7 or type(parts[-6]) is not dict or parts[-5] is not vars(memo).get("__wrapped__"):
        return None
    return parts[-6], list(parts[-6].values()) if memo.cache_parameters()["maxsize"] is None else parts[2:-6:3]


def _names_of_getter(getter: operator.attrgetter | operator.methodcaller) -> frozenset[str]:
    """Each name that an object of the module operator reads: the parts of each name of an attrgetter, such as
    "config.scale", or the method of a methodcaller.  Each one is an exact str, so a compare runs no code of a program.
    """
    if _is_a(getter, operator.attrgetter):
        return frozenset(part for name in getter.__reduce__()[1] for part in str.split(name, "."))
    return frozenset({_parts_of_caller(getter)[0]})


def _parts_of_caller(caller: operator.methodcaller) -> tuple[str, tuple[Any, ...]]:
    """The name of the method that a methodcaller calls, and the arguments that it gives to the method."""
    constructor, values = caller.__reduce__()
    # A methodcaller with keywords gives a partial of its class in the place of the class.
    options = constructor.keywords if _is_a(constructor, functools.partial) else {}
    name, *given = (*_read_attribute(constructor, "args", ()), *values)
    return str.__str__(name), (*given, *options.values())


def _names_of_template(text: str) -> frozenset[str] | None:
    """The names of the attributes that the fields of a text for str.format read, such as "{0.scale}", also in a field
    inside of another one, or None for a text that str.format refuses.  Linear in the text."""
    names: set[str] = set()
    pending = [text]
    try:
        while pending:
            for _, field, inner, _ in _string.formatter_parser(pending.pop()):
                if field is not None:
                    names.update(part for is_name, part in _string.formatter_field_name_split(field)[1] if is_name)
                    pending.append(inner)
    except ValueError:
        return None
    return frozenset(names)


def _is_hidden_read(function: Any) -> bool:
    """True for a function of C that reads a tensor on the host (HOST_READS), a fact of it (FACT_CALLS, TENSOR_FACTS) or
    the identity of an object, and for an object of the module operator that calls or reads such a name.

    A program can hold such a function and give it to C code, whose call gives
    no event (_hidden_reads).  The __get__ of a descriptor of a tensor is one too.
    """
    function = _inner_function(function)
    if _name_of_descriptor(function) in _HELD_READS:
        return True
    if _is_a(function, (operator.attrgetter, operator.methodcaller)):
        names = _names_of_getter(function)
        is_caller = _is_a(function, operator.methodcaller)
        return not _HELD_READS.isdisjoint(names) or (is_caller and not _READER_NAMES.isdisjoint(names))
    return function is id or (_is_a(function, _C_CALLABLES) and function.__name__ in _HELD_READS
                              and _module_of(function).partition(".")[0] == "torch")


def _real_path(name: str) -> str:
    """The real path of a file name, or the name itself when it has none: the name of a code object can be no path, and
    the current folder of the program can be gone."""
    try:
        return os.path.realpath(name)
    except (OSError, ValueError):
        return name


@functools.cache
def _directory_of_file(name: str) -> str:
    """The real directory of a file, with a separator at its end.  The cache holds one entry for each of a few modules,
    because a real path takes one call of the system for each part of the path."""
    return os.path.join(os.path.dirname(os.path.realpath(name)), "")


def _directory_of(module: Any) -> str:
    """The directory of a loaded module, with a separator at its end."""
    return _directory_of_file(module.__file__)


_STANDARD_DIRECTORY = _directory_of(os)
_VESSEL_DIRECTORY = os.path.join(os.path.dirname(os.path.realpath(__file__)), "")
# The files of the session that run beside a forward: its scope hooks and the
# wrap of the forward.
_VESSEL_FILES = frozenset(_VESSEL_DIRECTORY + name
                          for name in ("call_form.py", "calls_of_c.py", "code_reader.py", "crucible_native.py",
                                       "replay_pins.py", "tensor_names.py"))


@functools.cache
def _is_library_file(name: str) -> bool:
    """True when the file name of a code object names a file of torch, of numpy, of the standard library or of the
    session.  The cache holds one entry for each file that ran."""
    if name.startswith("<frozen "):
        return True
    path = _real_path(name)
    numpy = sys.modules.get("numpy")
    packages = (_directory_of(torch), *(() if numpy is None else (_directory_of(numpy),)))
    if path.startswith(packages) or path in _VESSEL_FILES:
        return True
    return path.startswith(_STANDARD_DIRECTORY) and "-packages" + os.sep not in path


def is_error_of_session(error: BaseException) -> bool:
    """True when a step of the session raised an error, and not the program.

    The program can raise an error at each line of a step: a handler of a signal does
    it, and another thread can put an error into this one.  So the class must be one
    that a step raises itself (_STEP_ERRORS), and no frame can run code of the
    program or a handler of a signal, such as the one of torch.utils.data for a dead
    worker.  Linear in the frames and the signals.

    Three errors of the program look like one of a step, and stay inside when their
    class is one of _STEP_ERRORS: one that another thread puts here with
    PyThreadState_SetAsyncExc, one of a handler that is a function of C, and one of a
    handler of a library that fails before its frame starts.
    """
    if not _is_exactly(error, _STEP_ERRORS):
        return False
    codes = {frame.f_code for frame, _ in traceback.walk_tb(error.__traceback__)}
    for number in signal.valid_signals():
        handler = signal.getsignal(number)
        while type(handler) is functools.partial:
            handler = handler.func
        # A method can stand around an object with no code, such as a partial.
        if _is_exactly(handler, (types.FunctionType, types.MethodType)) and getattr(handler, "__code__", None) in codes:
            return False
    return all(map(is_library_code, codes))


@functools.lru_cache(maxsize=1024)
def _is_vessel_file(name: str) -> bool:
    """True for a file of the session.  The real path asks the file system, so the cache keeps each answer."""
    return _real_path(name) in _VESSEL_FILES


def is_library_code(code: types.CodeType) -> bool:
    """True when a code object is code of torch, of numpy, of the standard library or of the session.  The file of the
    code decides, because a code object holds no module."""
    return _is_library_file(code.co_filename)


def _reads_a_state(function: Any) -> bool:
    """True for a function of C that reads a state of the process, such as sys.getrecursionlimit."""
    return _is_a(function, _C_CALLABLES) and _unseen_state_of(function) is not None


def _is_unseen_read(code: types.CodeType, function: Any) -> bool:
    """True for a function that code gives to code of C and that reads a tensor (_is_hidden_read), or a state of the
    process for a program.  No event tells its call."""
    return _is_hidden_read(function) or (not is_library_code(code) and _reads_a_state(function))


def _is_generated(code: types.CodeType, namespace: dict[str, Any]) -> bool:
    """True when the standard library made a code object from a text, and the code reads no state of the program.

    Such code names no file.  The constructor of a dataclass and the one of a
    named tuple only store their arguments.  Another method of a dataclass, such
    as __eq__, reads each field, so it counts for a class of the program.
    """
    is_method = code.co_qualname.startswith("__create_fn__.<locals>.")
    is_quiet = code.co_name == "__init__" or _is_library_name(namespace.get("__name__"))
    return code.co_filename == "<string>" and ("_tuple_new" in code.co_names or (is_method and is_quiet))


def place_of(code: types.CodeType, line: int) -> str:
    """A line of a function for a person: the name of the function, the file and the line."""
    return f"{code.co_qualname} ({os.path.basename(code.co_filename)}:{line})"


def place_of_name(codes: list[types.CodeType], name: str, is_write: bool = False) -> str | None:
    """The first line of the code objects whose instruction holds a name, or None, as for a name that the code computes.

    For a write, a line that stores or deletes the name comes before a line
    that only holds it, such as the constant key of a dict.  Linear in the
    instructions.
    """
    found: str | None = None
    for code in codes:
        for instruction in dis.get_instructions(code):
            if instruction.argval.__class__ is not str or instruction.argval != name:
                continue
            place = place_of(code, instruction.line_number or code.co_firstlineno)
            if not is_write or instruction.opname.startswith(("STORE_", "DELETE_")):
                return place
            found = found or place
    return found


def _functions_of_class(cls: type) -> list[Any]:
    """The Python functions that a class defines: its methods, the functions of its static and class methods, and the
    accessors of its properties.  The function that makes the annotations of the class is none of them, because no
    forward reads it.  Linear in the entries of the class dict."""
    found: list[Any] = []
    for name, value in vars(cls).items():
        if name in ("__annotate__", "__annotate_func__"):
            continue
        if _is_a(value, (staticmethod, classmethod)):
            found.append(value.__func__)
        elif _is_a(value, property):
            found.extend(accessor for accessor in (value.fget, value.fset, value.fdel) if accessor is not None)
        elif _is_a(value, functools.cached_property):
            found.append(value.func)
        elif _is_a(value, types.FunctionType):
            found.append(value)
    return found


@functools.lru_cache(maxsize=1024)
def _readers_in_library_class(cls: type) -> dict[str, tuple[types.CodeType, ...]]:
    """Each attribute name that the Python functions of a class of a library read, such as data for
    collections.UserDict, with the code objects that read it.  Linear in the instructions of the functions."""
    readers: dict[str, tuple[types.CodeType, ...]] = {}
    for function in filter(inspect.isfunction, _functions_of_class(cls)):
        for code in nested_codes(function.__code__):
            for name in _names_of(code).attributes:
                readers[name] = (*readers.get(name, ()), code)
    return readers


def _find_readers_in_bases(cls: type) -> dict[str, tuple[types.CodeType, ...]]:
    """The code objects of the library classes among the bases of a class, by the attribute name that they read.  The
    pins hold what torch.nn.Module reads, and a name with two underscores at its start belongs to the interpreter or to
    the library itself.  Linear in the names."""
    readers: dict[str, tuple[types.CodeType, ...]] = {}
    for base in cls.__mro__:
        if base is not torch.nn.Module and base.__flags__ & _HEAP_CLASS and _is_library(base):
            for name, codes in _readers_in_library_class(base).items():
                if name not in _MODULE_FIELDS and not name.startswith("__"):
                    readers[name] = (*readers.get(name, ()), *codes)
    return readers


# The same for a class of a library, which lives as long as the process.
_find_readers_in_library = functools.lru_cache(maxsize=1024)(_find_readers_in_bases)


def _annotations_of(value: Any) -> dict[str, Any] | None:
    """The annotations of a function or of a class that something asked for before, or None.  The first question runs
    the code of the annotations, so only the forward may ask it."""
    if _is_a(value, type):
        space = _class_field(value, "__dict__")
        return space.get("__annotations_cache__", space.get("__annotations__"))
    # The collector shows the dict, which the function holds after the first question.
    fields = (value.__globals__, value.__kwdefaults__, vars(value), value.__builtins__)
    return next((held for held in gc.get_referents(value)
                 if type(held) is dict and not any(held is field for field in fields)), None)


def _names_in_library(cls: type) -> set[str]:
    """Each attribute name that the functions of the library classes among a class and its bases read.  Linear in the
    bases."""
    return {name for base in _class_field(cls, "__mro__") if base.__flags__ & _HEAP_CLASS and _is_library(base)
            for name in _readers_in_library_class(base)}


def _slots_of(cls: type) -> tuple[types.MemberDescriptorType, ...]:
    """The slots that a class has from code of Python.  No event tells a write of one.  A class can also hold the slot of
    another class under some name, which is none of its own.  Linear in the names of its bases."""
    spaces = [(base, _class_field(base, "__dict__")) for base in _class_field(cls, "__mro__")]
    return tuple(value for base, space in spaces if "__slots__" in space for value in space.values()
                 if _is_a(value, types.MemberDescriptorType) and value.__objclass__ is base)


def _content_of(slot: types.MemberDescriptorType, value: Any) -> Any:
    """What a slot of an object holds, or _ABSENT for an empty one."""
    try:
        return slot.__get__(value)
    except AttributeError:
        return _ABSENT


def _is_of_extension(cls: type, value: Any) -> bool:
    """True for a special method that a class of an extension has from C itself, such as one of pybind11.  It reads an
    object of that class, and no plan has one: the walk refuses a stored object, and the judge of the calls a new one."""
    return type(value) is _EXTENSION_METHOD or any(_read_attribute(value, name) is cls for name in ("__objclass__", "__self__"))


class _ClassFacts(NamedTuple):
    """What a pass over many objects asks the class of each of them (_ClassTable).

    Attributes:
        slots: Its slots (_slots_of)
        is_code: True when _follow_code can take its objects
        has_dict: True when its objects have a __dict__
        is_usual: True when CPython alone gives that __dict__, so vars() runs no code of the program
        can_change: True when a program can give its objects another class (_can_change)
        fields: The fields of C of its objects that a program can write with no event (_WRITTEN_FIELDS)
    """

    slots: tuple[types.MemberDescriptorType, ...]
    is_code: bool
    has_dict: bool
    is_usual: bool
    can_change: bool
    fields: tuple[types.MemberDescriptorType, ...]

    def dict_of(self, value: Any) -> dict[str, Any] | None:
        """The __dict__ of an object of the class as _dict_of gives it, or None."""
        return None if not self.has_dict else vars(value) if self.is_usual else _dict_of(value)


def _can_change(cls: type) -> bool:
    """True when a program can give an object of a class another one.  CPython permits it for the classes of Python and for a
    module."""
    return _class_field(cls, "__flags__") & (_HEAP_CLASS | _FIXED_CLASS) == _HEAP_CLASS or issubclass(cls, types.ModuleType)


def _facts_of_class(cls: type) -> _ClassFacts:
    """The facts of a class.  Linear in the names of its bases."""
    is_usual = (_is_a(_find_in_class(cls, "__getattribute__"), types.WrapperDescriptorType)
                and _is_a(_find_in_class(cls, "__dict__"), types.GetSetDescriptorType))
    fields = tuple(field for base in _class_field(cls, "__mro__") for field in _WRITTEN_FIELDS.get(id(base), ()))
    return _ClassFacts(_slots_of(cls), issubclass(cls, _CODE_KINDS), _class_field(cls, "__dictoffset__") != 0, is_usual,
                       _can_change(cls), fields)


class _ClassTable:
    """The facts of each class that one pass over many objects meets, such as a walk.  A program can change a class, so
    each pass has a table of its own.  A table with the class as the key would ask a metaclass of the program for a hash."""

    __slots__ = ("_facts",)

    def __init__(self) -> None:
        """Start with no class."""
        self._facts: dict[int, _ClassFacts] = {}

    def facts_for(self, cls: type) -> _ClassFacts:
        """The facts of a class, which the table asks one time.  The caller holds the class for the pass."""
        facts = self._facts.get(id(cls))
        if facts is None:
            facts = self._facts[id(cls)] = _facts_of_class(cls)
        return facts

    def dict_for(self, value: Any) -> dict[str, Any] | None:
        """The __dict__ of an object as _dict_of gives it, with one question for each class."""
        return self.facts_for(type(value)).dict_of(value)


def _has_known_state(cls: type, slots: int) -> bool:
    """True when the __dict__ and the slots of an object of a class hold its whole state.

    A class of C with fields has a larger basic size than object and its slots, and
    nothing tells a write of a field.
    """
    size = object.__basicsize__ + slots * ctypes.sizeof(ctypes.c_void_p)
    return cls is types.SimpleNamespace or (cls.__basicsize__ == size and cls.__itemsize__ == 0)


class OwnVariable:
    """A ContextVar that a forward set: what it gave before the forward, or _ABSENT for one with no value, and the count of
    the sets that wait for their reset."""

    __slots__ = ("variable", "before", "open_sets")

    def __init__(self, variable: contextvars.ContextVar, before: Any) -> None:
        """Keep the variable at its first set."""
        self.variable, self.before, self.open_sets = variable, before, 0


class ForwardTrace:
    """What one forward ran, for the check of the pins (ReplayPins.refusal_of).

    The trace is a context manager around the forward.  It takes a free tool
    id of sys.monitoring, and it counts the events of its own thread only.

    A refusal names the line of the program to change.  The program is each
    code object that is no code of a library (is_library_code).  The trace
    knows the line of a call that it keeps.  For an op, it keeps each line
    that the program starts, or comes back to after a call, with the count of
    the ops that the Vigil passed before it.  So the index of an op in the
    region gives the line that ran it (place_of_op).

    Attributes:
        is_active: True when a tool id was free, so the trace saw the forward
        codes: Each code object that ran
        host_read: The first read of a tensor on the host with no op
            (HOST_READS), or None
        refused_name: The first name that code asked of a tensor, or the first
            function of torch that took one, that is no known one
            (tensor_names.py), or None
        attribute_names: The names that code asked of a tensor and that its class
            does not have, or that the program gave the tensor
        asked_tensors: Each held tensor that code asked for a fact which the plan
            compares, by its id
        unheld_read: The first name that code asked of a tensor which lived
            before the forward and which neither the pins nor the call hold, such
            as one in the memo of functools.lru_cache, or None
        reads_names: True when the reader of names saw the forward
        hands_functions: True when the forward called a function of C that can
            call another one than its first argument, which no event tells
        missed_names: True when a class of tensors had no reader for a part of the
            forward, because code of a thread made the class or wrote its
            __getattribute__.  Another forward can see each name
        identity: The first call that gives the identity of a tensor, or
            None.  A Parameter does not count, because the pins hold its object
        identified: Each other object whose address the program asked for
            (_gives_address), by its id, with the first call that gave it.  The
            pins tell whether the program holds the object
        impure_call: The first call of a program to a function that gives
            another value at each call, or None
        flag_read: The first call to a function of torch that reads a flag
            which no part of a plan holds (_HELD_FLAGS), or None.  A function
            that takes an argument counts when the program calls it
            (_FLAG_NAMES)
        state_call: The first call of a program to a function outside of the
            program and of torch that can read a state which no watch sees
            (_unseen_state_of), or to an import of a module by a name that the
            code does not hold, or None.  Its text ends a sentence
        hidden_ops: The first guard of a dispatch key (_KEY_GUARDS) or
            CrucibleNative.unrecorded, whose body can run ops that do not
            reach the Vigil, or None
        unknown_call: The first call of a function of C that the table of
            calls_of_c.py does not hold, or whose arguments no event tells, or
            None.  Its text ends a sentence
        whole_call: The first call whose arguments only the pins can judge,
            because its function can read each name of them, or None
        whole_values: The objects among the arguments of such calls
        asked_names: The names that a function of C asked of an object
        reads_whole: True when a function of C read a name that no event tells,
            or a whole namespace, and when code of a library read one
        shows: True when a function of C or some code could make a text of an
            object or compare two of them
        reads_inside: True when some code reads the defaults or the closure of
            a function (_INSIDE_NAMES)
        checks_abc: True when some code asks for a class of abc (_ABC_CHECKS)
        name_readers: The code that reads a name of a class or of a function
            (_OWN_NAMES)
        error_readers: The code that raised an error whose text names a class
            (_ERROR_CODES)
        own_error: The last error of a judge of the calls, or None
        namespaces: The globals of each function that ran, by its code object
        context_values: Each ContextVar that the program set in the forward, by its
            id (OwnVariable)
    """

    __slots__ = ("is_active", "codes", "host_read", "refused_name", "attribute_names", "asked_tensors", "unheld_read",
                 "reads_names", "hands_functions", "missed_names", "identity", "identified", "impure_call", "flag_read",
                 "state_call", "hidden_ops", "unknown_call", "whole_call", "whole_values", "reads_inside",
                 "checks_abc", "name_readers", "error_readers", "asked_names", "reads_whole", "shows", "own_error",
                 "namespaces", "context_values",
                 "_module", "_held", "_given", "_generation_at", "_first_new", "_storages", "_is_open", "_tool",
                 "_codes_with_lines", "_tool_name", "_thread", "_read_ops", "_lines", "_last_op", "_keeps_code_alone",
                 "_started")

    # The traces that run.
    _running: set[Self] = set()

    def __init__(self, read_ops: Callable[[], int], module: Any = None,
                 held: Mapping[int, torch.Tensor] = types.MappingProxyType({}), given: tuple[Any, ...] = (),
                 generation_at: Callable[[int], int] | None = None, last_op: int | None = None,
                 keeps_code_alone: bool = False) -> None:
        """Make a trace of no forward.  read_ops gives the count of the ops of the region that the Vigil passed, module
        is the replay module, which holds the reader of names, or None for a trace with no reader, held gives the
        tensors that the program holds, by their id, and given the arguments of the forward.  generation_at gives the
        generation of the storage at an address (the method of the dispatch library), or None for a trace that finds
        no unheld tensor.  last_op is the index of an op for a trace that only gives the place of this op (place_of_op).
        Such a trace judges no call, and its events stop at the first line after the op.  With keeps_code_alone, the trace
        judges no call and no name too, and it keeps no line.  It tells the walk of the next try which code ran, and no plan
        can come of it."""
        self._last_op = last_op
        self._keeps_code_alone = keeps_code_alone
        # The code objects that gave an event, by their ids.  The hash of a code object reads all its bytes and constants.
        self._started: dict[int, types.CodeType] = {}
        self._module = module
        self._held = held
        self._given = given
        self._generation_at = generation_at
        # The generation of a storage that the start of the trace makes, and the addresses of the known storages.
        self._first_new = 0
        self._storages: frozenset[int] | None = None
        self.asked_tensors: dict[int, torch.Tensor] = {}
        self.unheld_read: Seen | None = None
        self.is_active = False
        self.codes: set[types.CodeType] = set()
        self.host_read: Seen | None = None
        self.refused_name: Seen | None = None
        self.attribute_names: set[str] = set()
        self.reads_names = False
        self.missed_names = False
        self.hands_functions = False
        self.identity: Seen | None = None
        self.identified: dict[int, tuple[Any, Seen]] = {}
        self.impure_call: Seen | None = None
        self.flag_read: Seen | None = None
        self.state_call: Seen | None = None
        self.hidden_ops: Seen | None = None
        self.unknown_call: Seen | None = None
        self.whole_call: Seen | None = None
        self.whole_values: list[Any] = []
        self.asked_names: set[str] = set()
        self.reads_whole = False
        self.shows = False
        self.reads_inside = False
        self.checks_abc = False
        self.name_readers: list[types.CodeType] = []
        self.error_readers: list[types.CodeType] = []
        self.own_error: Exception | None = None
        self.namespaces: dict[types.CodeType, dict[str, Any]] = {}
        self.context_values: dict[int, OwnVariable] = {}
        self._is_open = False
        self._tool = 0
        # The code objects of the program that ran, which have events of their own.
        self._codes_with_lines: list[types.CodeType] = []
        # No other trace that runs has a tool with this name.
        self._tool_name = f"crucible replay {id(self)}"
        self._thread = 0
        self._read_ops = read_ops
        self._lines: list[ProgramLine] = []

    def __enter__(self) -> Self:
        """Take a tool id and start the events, or stay inactive when each id is in use."""
        monitoring = sys.monitoring
        self._thread = threading.get_ident()
        if self._generation_at is not None:
            storage = torch.UntypedStorage(0)
            self._first_new = self._generation_at(storage._cdata)
        self._is_open = True
        self._running.add(self)
        for tool in _TOOL_IDS:
            try:
                monitoring.use_tool_id(tool, self._tool_name)
            except ValueError:
                # Another tool, or the trace of another thread, holds the id.
                continue
            break
        else:
            self.end()
            return self
        self.is_active = True
        self._tool = tool
        for event, callback in self._callbacks().items():
            monitoring.register_callback(tool, event, callback)
        # The start of a function of the program turns on the events of its lines (_on_start).
        events = monitoring.events
        starts = events.PY_START | events.PY_RESUME | events.PY_THROW
        judges = self._last_op is None and not self._keeps_code_alone
        monitoring.set_events(tool, starts | events.CALL | events.RAISE if judges else starts)
        try:
            if judges and self._module is not None and self._module.reads_names:
                gc.callbacks.append(self._on_collect)
                self.reads_names = self._module.read_names(id(self), silent_names(), self._on_name)
        except BaseException:
            self.end()
            raise
        return self

    def _on_collect(self, phase: str, _info: dict[str, int]) -> None:
        """Look for a class with no reader before a garbage collection, which can free a class that the forward made."""
        if phase == "start":
            self._module.see_classes()

    @classmethod
    def end_in_child(cls) -> None:
        """End the traces of the parent in the child of a fork, whose only thread is the one that forked.  A trace of
        this thread goes on with no reader of names."""
        for trace in list(cls._running):
            if trace.reads_names:
                trace._module.end_all_names()
            if trace._thread != threading.get_ident():
                trace.end()

    def __exit__(self, *_: object) -> None:
        """End the trace."""
        self.end()

    def end(self) -> None:
        """Take the reader of names out of the classes, stop the events and give the tool id back.

        An error of a signal handler can come between two lines, also at the
        start of __exit__.  So the reader, which slows each read of a tensor, ends
        first, and the owner of a trace calls this again after the block of the
        trace.  A second call does what the first one did not.
        """
        if not self._is_open:
            return
        if self._module is not None and self._module.reads_names:
            has_seen_each = self._module.end_names(id(self))
            if self._on_collect in gc.callbacks:
                gc.callbacks.remove(self._on_collect)
            else:
                # The forward took it away, so a collection can have freed a class.
                has_seen_each = False
            self.missed_names |= self.reads_names and not has_seen_each
        monitoring = sys.monitoring
        for tool in _TOOL_IDS:
            if monitoring.get_tool(tool) != self._tool_name:
                continue
            self._stop_events(tool)
            for event in self._callbacks():
                monitoring.register_callback(tool, event, None)
            monitoring.free_tool_id(tool)
        self._running.discard(self)
        self._is_open = False
        if self._last_op is None:
            self._look_at_codes()

    def _stop_events(self, tool: int) -> None:
        """Turn the events of a tool off.  Linear in the code objects of the program that ran."""
        sys.monitoring.set_events(tool, 0)
        # CPython keeps the events of a code object after the tool gives its id back, up to the next run of it.
        for code in self._codes_with_lines:
            sys.monitoring.set_local_events(tool, code, 0)

    def _callbacks(self) -> dict[int, Callable[..., Any]]:
        """The method for each event of the trace."""
        events = sys.monitoring.events
        on_start = self._on_start if self._last_op is None else self._on_start_of_lines
        return {events.PY_START: on_start, events.PY_RESUME: on_start, events.PY_THROW: on_start,
                events.CALL: self._on_call, events.LINE: self._on_line, events.PY_RETURN: self._on_return,
                events.RAISE: self._on_raise}

    def _on_start_of_lines(self, code: types.CodeType, _offset: int, *_: Any) -> None:
        """Turn on the events of the lines and of the returns of a function of the program that starts or goes on, in a
        trace of the lines alone."""
        if threading.get_ident() != self._thread or id(code) in self._started:
            return
        self._started[id(code)] = code
        if not is_library_code(code):
            events = sys.monitoring.events
            self.codes.add(code)
            self._codes_with_lines.append(code)
            sys.monitoring.set_local_events(self._tool, code, events.LINE | events.PY_RETURN)

    def _on_start(self, code: types.CodeType, _offset: int, *_: Any) -> Any:
        """Keep the code object of a function that starts or goes on, such as a generator that the program made before,
        and its globals, and the first hash of a tensor that a line of the program asks for.  The code of the trace, such
        as the recorder of the names, gives no event again (_FILES_OF_TRACE).

        Only the lines and the returns of the program count, so only its code
        objects get these two events.  CPython then puts no line event into the
        code of a library, which most of the code of a forward is.
        """
        if code.co_filename in _FILES_OF_TRACE:
            # CPython takes no DISABLE for the event of a throw.
            return None if _ else sys.monitoring.DISABLE
        if threading.get_ident() != self._thread or (id(code) in self._started and code is not _TENSOR_HASH):
            return None
        self._started[id(code)] = code
        if code is _TENSOR_HASH and self.identity is None:
            started = sys._getframe(1)
            is_asked = started.f_back is not None and not is_library_code(started.f_back.f_code)
            if is_asked and not _is_parameter(started.f_locals["self"]):
                self.identity = self._seen("hash")
        if code in self.codes:
            return None
        self.codes.add(code)
        if not is_library_code(code):
            events = sys.monitoring.events
            self._codes_with_lines.append(code)
            if not self._keeps_code_alone:
                sys.monitoring.set_local_events(self._tool, code, events.LINE | events.PY_RETURN)
        if code.co_qualname == "CrucibleNative.unrecorded" and is_library_code(code):
            self.hidden_ops = self.hidden_ops or self._seen(code.co_qualname)
        # The caller of this function is the frame that starts.
        self.namespaces[code] = sys._getframe(1).f_globals
        return None

    def _on_line(self, code: types.CodeType, line: int) -> None:
        """Keep a line of the program that starts."""
        self._keep_line(code, line)

    def _on_return(self, _code: types.CodeType, _offset: int, _value: Any) -> None:
        """Keep the line that a function of the program returns to, because the rest of that line gives no event."""
        frame = self._program_frame(sys._getframe(1).f_back)
        if frame is not None:
            self._keep_line(frame.f_code, frame.f_lineno)

    def _on_raise(self, code: types.CodeType, offset: int, _error: BaseException) -> None:
        """Keep each held tensor when an instruction raises an error (_ERRORS_OF_NAMES).

        An index past the end of a tensor, or an operand of another size, raises
        one before an op runs.  A forward that catches it knows a size, and the
        event does not tell the tensor.  An error whose text names a class tells the
        name of it (_ERROR_CODES).
        """
        if code in _ERROR_CODES and threading.get_ident() == self._thread:
            self.error_readers.append(code)
        if threading.get_ident() == self._thread and dis.opname[code.co_code[offset]] not in _ERRORS_OF_NAMES:
            self.asked_tensors.update(self._held)

    def _look_at_codes(self) -> None:
        """Add what the code that ran can do to what the calls did.  Linear in the code that ran."""
        for code, namespace in self.namespaces.items():
            names = _names_of(code)
            self.reads_inside |= names.reads_inside
            self.checks_abc |= names.checks_abc
            if code in _READS_FRAME:
                self.unknown_call = self.unknown_call or Seen(
                    f"numpy.{code.co_name}, which reads the names in a text from a frame, so use np.concatenate", None)
            if names.own_names and code not in _ERROR_CODES | _COPYING_CODES and not _is_vessel_file(code.co_filename):
                self.name_readers.append(code)
            if names.shows_objects and not self.shows:
                # The code of torch makes texts of its own values alone, and compares only these.
                self.shows = not str(namespace.get("__name__")).startswith("torch")
            if "__annotations__" in names.attributes:
                self.asked_names.add("__annotations__")
            if names.reads_namespace and not self.reads_whole:
                # The walk finds such code of the program.
                self.reads_whole = is_library_code(code) and not _is_vessel_file(code.co_filename)
        if self.shows or any("args" in _names_of(code).attributes for code in self._codes_with_lines):
            # The program can read the text of an error that names a class.
            self.name_readers += self.error_readers

    def _keep_line(self, code: types.CodeType, line: int) -> None:
        """Keep a line with the count of the ops before it.

        Of the lines with one count, the last one ran the next op.  A smaller
        count than before tells that the region ended.
        """
        if threading.get_ident() != self._thread:
            return
        reached = ProgramLine(self._read_ops(), code, line)
        if self._last_op is not None and reached.ops_before > self._last_op:
            self._stop_events(self._tool)
            return
        if self._lines and reached.ops_before < self._lines[-1].ops_before:
            return
        if self._lines and reached.ops_before == self._lines[-1].ops_before:
            self._lines.pop()
        self._lines.append(reached)

    def _program_frame(self, frame: types.FrameType | None) -> types.FrameType | None:
        """The innermost frame of the program from a frame on, among the code that ran in the trace, or None."""
        while frame is not None and (is_library_code(frame.f_code) or frame.f_code not in self.codes):
            frame = frame.f_back
        return frame

    def _seen(self, function: str, depth: int = 2) -> Seen:
        """A call of a function in the frame that gave the event, with the line of the program that ran it.

        depth is the count of the frames from here to that frame.
        """
        frame = self._program_frame(sys._getframe(depth))
        return Seen(function, None if frame is None else place_of(frame.f_code, frame.f_lineno))

    def place_of_op(self, index: int) -> str | None:
        """The line of the program that ran the op at an index of the region, or None when a library ran it with no
        line of the program before it.  O(log n) in the lines."""
        at = bisect.bisect_right(self._lines, index, key=operator.attrgetter("ops_before")) - 1
        return None if at < 0 else place_of(self._lines[at].code, self._lines[at].line)

    def program_codes(self) -> list[types.CodeType]:
        """Each code object of the program that ran, in the order of the files and the lines."""
        return sorted((code for code in self.codes
                       if not is_library_code(code) and not _is_generated(code, self.namespaces.get(code, {}))),
                      key=lambda code: (code.co_filename, code.co_firstlineno, code.co_qualname))

    def own_codes(self) -> list[types.CodeType]:
        """Each code object that ran and that is no code of a library, also the ones that a library made from a text."""
        return self._codes_with_lines

    def _is_own_value(self, variable: contextvars.ContextVar, name: str) -> bool:
        """True for a get, a set or a reset of a ContextVar that uses only values of this forward.

        A get is known while a set of the forward waits for its reset and the variable
        gives another object than before the forward, because then the forward itself
        set it.  At the end each set must have its reset, and the variable must give
        the object from before again (left_variable).  So no op depends on a value
        from outside, and code after a replay finds the variable as an eager forward
        leaves it.  A forward that sets the value that stands there already, with no
        reset, changes nothing now, but it changes the variable in a later call.
        """
        value = variable.get(_ABSENT)
        if name == "set":
            self.context_values.setdefault(id(variable), OwnVariable(variable, value)).open_sets += 1
            return True
        own = self.context_values.get(id(variable))
        if own is None or own.open_sets == 0:
            return False
        if name == "reset":
            own.open_sets -= 1
            return True
        return value is not own.before

    def left_variable(self) -> str | None:
        """The name of a ContextVar that the forward set with no reset, or left with another value than before, or None."""
        return next((own.variable.name for own in self.context_values.values()
                     if own.open_sets != 0 or own.variable.get(_ABSENT) is not own.before), None)

    def _keep_state_call(self, code: types.CodeType, function: Any, first: Any) -> None:
        """Keep a call of the program to a function that can read a state which no watch sees.

        A function of an extension can have a type of its own, such as one of
        Cython.  So the module of the callable decides, and not its type.  The
        module of an object of a class of the program is the one of the class.
        """
        if _is_a(function, types.MethodType):
            function = function.__func__
        if any(function is known for known in _IMPORTS):
            # The walk follows a module whose name is a text of the code.
            is_known = type(first) is str and Read(ReadKind.IMPORT, first) in reads_of(code)
            text = None if is_known else "which imports a module by a name that the code does not hold"
        else:
            text = _unseen_state_of(function)
        if text is not None:
            name = _read_attribute(function, "__qualname__", _class_field(type(function), "__qualname__"))
            self.state_call = self._seen(f"{_module_of(function)}.{name}, {text}", 3)

    def _on_name(self, tensor: torch.Tensor, name: str) -> None:
        """Judge a name that code asks of a tensor: one that is no known one, or one whose answer the plan compares
        (read_names of replay_module.cpp).

        The answer for a name that the class does not have, and for one that the
        program gave the tensor, can change later.  The pins watch the tensors of
        the model for these names.  A name of the session itself is none.  The
        reader also tells the first silent names of the process (silent_names).
        """
        if is_silent_name(name):
            return
        is_known = is_known_tensor_name(name)
        if is_known and id(tensor) not in self._held and not self._is_unheld(tensor):
            return
        asker = sys._getframe(1)
        if asker.f_code.co_qualname == "NameRecorder._recording.<locals>.read":
            asker = asker.f_back
        if asker is None or _is_vessel_file(asker.f_code.co_filename):
            return
        self._note_held(tensor, name)
        if is_known:
            return
        # A name of the metaclass, such as __name__, is none of the tensor.
        if name in object.__getattribute__(tensor, "__dict__") or not any(
                name in _class_field(base, "__dict__") for base in _class_field(type(tensor), "__mro__")):
            self.attribute_names.add(name)
        elif name not in TENSOR_FACTS or TENSOR_FACTS[name].has_fact(tensor):
            self._refuse_name(name)

    def _note_held(self, tensor: torch.Tensor, name: str) -> None:
        """Keep a held tensor that code asks for a fact by a name, whose place each replay then compares, or the first
        read of an unheld one."""
        if id(tensor) in self._held:
            self.asked_tensors[id(tensor)] = tensor
        elif self.unheld_read is None and self._is_unheld(tensor):
            self.unheld_read = self._seen(name, 3)

    def _is_unheld(self, tensor: torch.Tensor) -> bool:
        """True for a tensor that no pin holds, whose storage is older than the forward and is none of an argument or
        of a held tensor.

        An object that the walk does not follow holds such a tensor.  A change of
        it, or another tensor in its place, would give no sign.  A tensor that the
        forward made has a new storage, and a view of a known tensor has the
        storage of that one.  A tensor with no storage, such as a sparse one, is
        an unheld one too, because nothing tells its age.
        """
        if self._generation_at is None or any(tensor is argument for argument in self._given):
            return False
        found = self._storage_key(tensor)
        if found is None:
            return True
        address, generation = found
        if (generation - self._first_new) % _GENERATION_COUNT < _MOST_NEW_STORAGES:
            return False
        if self._storages is None:
            known = (self._storage_key(value) for value in (*self._given, *self._held.values())
                     if _is_a(value, torch.Tensor))
            self._storages = frozenset(key[0] for key in known if key is not None)
        return address not in self._storages

    def _storage_key(self, tensor: torch.Tensor) -> tuple[int, int] | None:
        """The address and the generation of the storage of a tensor, or None for a tensor with no storage.  The read
        runs no __torch_function__ of the class of the tensor and of a mode that the forward entered."""
        try:
            with torch._C.DisableTorchFunction():
                address = _ADDRESS_OF_STORAGE.__get__(_STORAGE_OF_CLASS(tensor))
        except (RuntimeError, NotImplementedError):
            return None
        return address, self._generation_at(address)

    def _note_hidden_reads(self, function: Any, first: Any) -> None:
        """Keep each held tensor when a call can read a fact of one that no event tells: a function of C gets a reader
        of facts as its first argument, as map(torch.numel, tables) does, a partial calls one, or a reader of facts
        takes a tensor after its first argument."""
        inner = _inner_function(function)
        given = first if inner is function else inner
        is_reader = _is_a(given, _READER_KINDS) and (
            given.__name__ in compared_names() or given.__name__ in _HANDED_READERS)
        if is_reader or inner is _TO_OF_CLASS or (
                _is_a(inner, types.BuiltinFunctionType) and inner.__name__ in FACT_FUNCTIONS):
            self.asked_tensors.update(self._held)

    def _refuse_name(self, name: str, depth: int = 3) -> None:
        """Keep the first read of a tensor by a name that is no known one.  depth is the count of the frames from
        _seen to the one that reads."""
        if name in HOST_READS:
            self.host_read = self.host_read or self._seen(f"Tensor.{name}", depth)
        else:
            self.refused_name = self.refused_name or self._seen(name, depth)

    def _judge_direct_read(self, code: types.CodeType, offset: int, function: Any, first: Any) -> None:
        """Judge a read of a tensor that asks no slot of its class, so the reader of names does not hear it.

        Three calls read one: the __get__ of a descriptor of the class, an
        attribute of super(), and object.__getattribute__.  A function of C such
        as map() can get one of them as its first argument, and its calls give no
        event.  A super object in a variable gives no event for its reads.
        """
        for value in (function, first):
            given, name = _inner_function(value), None
            if _is_a(given, type) and issubclass(given, super):
                name = self._name_of_super(code, offset, first) if value is function else "super"
            elif given is operator.methodcaller:
                name = first if type(first) is str and first in _READER_NAMES else None
            elif _is_reader(given):
                # As the function of the call itself, the first argument tells what it reads.
                name = given.__name__ if value is first or given is not function else _name_of_field(first)
            else:
                name = _name_of_descriptor(given)
            if name in compared_names():
                # The event does not tell the tensor, so each held one can be it.
                self.asked_tensors.update(self._held)
            if name is not None and not is_known_tensor_name(name) and (
                    name not in TENSOR_FACTS or not _is_a(first, torch.Tensor)
                    or TENSOR_FACTS[name].has_fact(first)) and not _is_vessel_file(code.co_filename):
                self._refuse_name(name, 4)

    @staticmethod
    def _name_of_super(code: types.CodeType, offset: int, first: Any) -> str | None:
        """The name that super() reads from an object of a class of tensors, "super" for an object that a variable
        holds, or None for an object of another class.  A class of tensors can derive from the class of the call."""
        name = _names_of_super(code).get(offset, "super")
        if is_silent_name(name):
            return None
        # The frames between are _judge_direct_read, _judge_call and _on_call.
        cls = first if _is_a(first, type) else sys._getframe(4).f_locals.get("__class__")
        is_of_tensor = any(cls is base for tensor in _classes_of_tensors() for base in _class_field(tensor, "__mro__"))
        return name if is_of_tensor else None

    def _judge_function(self, code: types.CodeType, function: Any, tensor: torch.Tensor) -> None:
        """Keep the first call that gives the identity of a tensor, and the first one of a method or of a function of
        torch that is no known one.  A call of the session itself is none."""
        name = function.__name__
        if any(function is reader for reader in _WEAK_READERS):
            self._refuse_name("__weakref__")
        is_identity = any(function is known for known in _IDENTITY_FUNCTIONS)
        owner = _read_attribute(function, "__self__", None)
        if _is_a(owner, torch.Generator):
            # The caller keeps each call of a generator (flag_read).
            return
        if _is_a(owner, torch.Tensor) or _find_in_class(torch.Tensor, name) is function:
            is_known = is_known_tensor_name(name)
        else:
            # An operator of a program, such as torch.ops.name.op, has another module, and it runs its op.
            module = _module_of(function)
            is_of_torch = _is_a(function, _C_CALLABLES) and (module == "torch" or module.startswith("torch._C"))
            is_known = not is_of_torch or is_known_function(name)
        if (is_known and not is_identity) or _is_vessel_file(code.co_filename):
            return
        if not is_identity:
            self.refused_name = self.refused_name or self._seen(name, 3)
        elif code is not _TENSOR_HASH and not _is_parameter(tensor):
            self.identity = self.identity or self._seen(name, 3)

    def _judge_other_function(self, code: types.CodeType, function: Any) -> None:
        """Keep the first call of a function of C of torch that is no known one, that can take a tensor
        (_can_take_a_tensor), and whose first argument is none.  It can have a tensor in a list, after that argument or
        by a keyword, and no event tells it."""
        text = function.__doc__
        if _can_take_a_tensor(function.__name__, text if type(text) is str else "") and (
                _module_of(function).startswith("torch") and function.__name__ not in _HELD_FLAGS
                and not _is_vessel_file(code.co_filename) and not is_known_function(function.__name__)):
            self._refuse_name(function.__name__)

    def _judge_call_of_c(self, code: types.CodeType, offset: int, called: Any, given: Any) -> None:
        """Judge a call by the kind of its function (CallKind), and keep the first one that the table does not hold."""
        facts = _facts_of(called)
        if facts is not None and facts.is_quiet:
            return
        function, first = _unwrap_call(called, given)
        kind = _kind_of_call(function)
        is_seen, is_known = function is called, True
        if kind in _KINDS_OF_READS:
            is_known = self._note_reads(code, function, first, kind)
        elif kind is CallKind.FIRST:
            is_known = self._judge_handed(code, first)
        elif kind is CallKind.ONE:
            is_known = (is_seen and _instruction_at(code, offset) == ("CALL", 1)) or self._judge_handed(code, first)
        elif kind is CallKind.LATER or kind is CallKind.SUBSTITUTE:
            is_known = is_seen and self._judge_told(code, offset, kind, function, first)
        elif kind is CallKind.KEYED:
            # A partial can hold the key.
            is_known = (is_seen or self._judge_handed(code, called)) and (
                _instruction_at(code, offset)[0] == "CALL" or self._judge_key(code, offset))
        elif kind is CallKind.PLAIN or kind is CallKind.MAKER:
            is_known = is_seen and self._judge_plain(code, offset, kind, function, first)
        elif any(called is known for known in _IMPORTS) and not is_library_code(code):
            # Another judge looks at each import of the program (_keep_state_call).
            return
        if (kind is not None and is_known) or self._runs_in_quiet_code():
            return
        name = _read_attribute(function, "__qualname__", _class_field(type(function), "__qualname__"))
        what, advice = REFUSED_FORMS.get(kind, ("", ""))
        if is_library_code(code):
            # The program cannot write that call in another form.
            what, advice = f"{what or 'its arguments'} in {code.co_qualname} of a library", "leave out this call"
        refused = self._seen(
            f"{_module_of(function)}.{name}" + (f" with {what}, and no event tells what it reads, so {advice}" if what else
                                                ", a function of C that no table of the adapter holds, and no event "
                                                "tells what it reads"), 3)
        if kind is not None and is_seen and self._keep_whole(code, offset, function, first):
            self.whole_call = self.whole_call or refused
        else:
            self.unknown_call = refused

    def _keep_whole(self, code: types.CodeType, offset: int, function: Any, first: Any) -> bool:
        """Keep the arguments of a call whose function can read each name of them, or return False when the code of the
        call does not show each argument.

        The function reads nothing unwatched when the walk follows every name of
        every argument.  So such a call reads whole namespaces (reads_whole), and
        refusal_of looks that the pins hold each object.  A function of numpy asks an
        object for special names that the walk does not follow, so it gets numbers
        alone.
        """
        found = _arguments_of(code, offset)
        if found is None or len(found[0]) != found[1] or _is_a(function, operator.methodcaller):
            # A methodcaller holds arguments that the code of the call does not show.
            return False
        frame = sys._getframe(4)
        told = [_told_values(part, frame) for part in found[0]]
        if None in told:
            return False
        # The object of a method is an argument too, and the instruction does not count it.
        values = [*itertools.chain.from_iterable(told), *([first] if _is_a(function, types.MethodDescriptorType) else [])]
        values = [value for value in values if value is not _loaded_value]
        reached = _reached_from([function, *values])
        kinds = {_kind_of_call(value) for value in reached if callable(value)}
        # A tensor has facts that no walk holds, and the walk follows a module of the tree by the names in the code alone.
        others = (torch.Tensor, torch.nn.Module, functools.partial, functools._lru_cache_wrapper)
        has_others = any(_is_a(value, others) or _is_unseen_read(code, value) for value in reached)
        has_special_name = any(type(value) is str and "__" in value for value in reached)
        objects = [value for value in values if not is_constant(value) and not _is_function_of_c(value)]
        has_object = any(not is_constant(value) and not callable(value) and not _is_exactly(value, (list, tuple, dict))
                         for value in reached)
        if has_object and not kinds.isdisjoint((CallKind.PLAIN, CallKind.MAKER)):
            return False
        if None in kinds or has_others or has_special_name:
            return False
        self.whole_values += objects
        self.reads_whole, self.shows = self.reads_whole or bool(objects), True
        return True

    @staticmethod
    def _runs_in_quiet_code() -> bool:
        """True when the code of a library that makes a call runs for a quiet file (_is_quiet_file), such as os.path for a
        log.  Linear in the frames up to the first one of the program."""
        frame = sys._getframe(4)
        while frame is not None and is_library_code(frame.f_code):
            if _is_quiet_file(frame.f_code.co_filename):
                return True
            frame = frame.f_back
        return False

    def _judge_told(self, code: types.CodeType, offset: int, kind: CallKind, function: Any, first: Any) -> bool:
        """Judge the argument that a function of some kind calls (CALLED_PARAMETERS), and return False when the
        instructions do not tell it.  For an item that the frame does not tell, each function of the container counts."""
        found, frame = _arguments_of(code, offset), sys._getframe(4)
        if found is None:
            return False
        parts, count, keywords = found
        place, names = CALLED_PARAMETERS[kind]
        by_place = count - len(keywords)
        if by_place > 0 and _is_a(function, types.MethodDescriptorType):
            # pattern.sub(make, text) does not count the pattern, and re.Pattern.sub(pattern, make, text) does.
            own = _told_values(parts[0], frame) if len(parts) == count else None
            if own is None:
                return False
            place += any(value is first for value in own)
        named = [by_place + index for index, name in enumerate(keywords) if name in names]
        if not named and place >= by_place:
            # The call leaves the argument out.
            return True
        # The parts are the last arguments.
        from_end = count - (named[0] if named else place)
        if from_end > len(parts) or _runs_after(parts, parts[-from_end]):
            return False
        told = _told_values(parts[-from_end], frame)
        return told is not None and all(self._judge_handed(code, value) for value in _reached_from(told))

    def _judge_plain(self, code: types.CodeType, offset: int, kind: CallKind, function: Any, first: Any) -> bool:
        """Judge the arguments of a function of numpy or of a maker of tensors, and return False when one is no plain value
        (_is_plain, _is_data), or when nothing tells it.  The event tells the first one, and the instructions tell the
        others.  A maker copies a tensor that it gets as its data with an op."""
        is_maker, is_method = kind is CallKind.MAKER, _is_a(function, types.MethodDescriptorType)
        is_known = _is_data if is_maker else _is_plain
        if is_maker and _is_a(first, torch.Tensor):
            if not is_method:
                return True
        elif first is not sys.monitoring.MISSING and not is_known(first):
            return False
        (opname, count), frame = _instruction_at(code, offset), sys._getframe(4)
        # The instruction does not count the object of a method.
        others = count if is_method else count - 1
        if opname == "CALL" and others <= 0:
            return True
        found = _arguments_of(code, offset)
        if found is None or len(found[0]) < others:
            return False
        parts = [part for part in found[0][len(found[0]) - others:]
                 if not (is_maker and _is_a(_loaded_value(part, frame), torch.Tensor))]
        told = [_told_values(part, frame) for part in parts]
        return None not in told and all(map(is_known, itertools.chain.from_iterable(told)))

    def _judge_key(self, code: types.CodeType, offset: int) -> bool:
        """Judge the keyword key of a call, and return False when the instructions do not tell its value, or for code of
        a library, whose caller gives the key."""
        if _instruction_at(code, offset)[0] == "CALL_FUNCTION_EX":
            # The dict of the keywords stands at the end, or nothing.
            loads = tuple(itertools.takewhile(lambda load: load.offset != offset, _loads_in(code)))
            keywords = _parts_before(loads, 1)[-1:]
            is_empty = bool(keywords) and keywords[0][-1].opname == "PUSH_NULL"
            told = [] if is_empty else _told_values(keywords[0], sys._getframe(4)) if keywords else None
            return told is not None and all(self._judge_handed(code, value) for value in _reached_from(told))
        found = _arguments_of(code, offset)
        if found is None:
            return False
        # The parts of the keywords stand at the end.
        keywords = dict(zip(reversed(found[2]), reversed(found[0])))
        if "key" not in found[2]:
            return True
        if "key" not in keywords or _runs_after(found[0], keywords["key"]):
            return False
        value = _ABSENT if is_library_code(code) else _loaded_value(keywords["key"], sys._getframe(4))
        return value is not _ABSENT and self._judge_handed(code, value)

    def _judge_handed(self, code: types.CodeType, function: Any) -> bool:
        """Judge a function that code of C calls with no event, and return False when no table holds it.  Nobody sees
        its arguments, so only the kinds pass that hold for each argument.  A partial can give a function to another one,
        such as functools.partial(max, key=abs)."""
        if not callable(function):
            return True
        if _is_a(function, functools.partial):
            given = (*_read_attribute(function, "args"), *_read_attribute(function, "keywords").values())
            if not all(self._judge_handed(code, value) for value in given if callable(value)):
                return False
        function, first = _unwrap_call(function, None)
        if _is_unseen_read(code, function):
            return False
        kind = _kind_of_call(function)
        # The code of C gives no keyword key.
        return kind is CallKind.KEYED or (kind in _KINDS_OF_READS and self._note_reads(code, function, first, kind))

    def _judge_caller(self, code: types.CodeType, caller: operator.methodcaller, target: Any) -> bool:
        """Judge the method that a methodcaller calls.  An unknown object, such as each one of a map, can be of any class
        and also a module.  So only a name passes whose methods of C are all quiet for plain arguments (_is_plain), or
        for data with no tensor inside when the method makes a tensor (_is_data)."""
        name, given = _parts_of_caller(caller)
        method = _ABSENT if target is None or target is sys.monitoring.MISSING else _attribute_of(target, name)
        if method is _ABSENT:
            is_known = name in METHODS_FOR_PLAIN or (name not in WHOLE_NAMES and is_known_tensor_name(name))
            return is_known and all(map(_is_data if name in MAKERS_OF_TENSORS else _is_plain, given))
        kind = _kind_of_call(_unwrap_call(method, None)[0])
        return (kind is CallKind.QUIET or kind is CallKind.SHOWS) and self._judge_handed(code, method)

    def _note_reads(self, code: types.CodeType, function: Any, first: Any, kind: CallKind) -> bool:
        """Keep the names that a function of C asks of an object, and return False for a methodcaller that can call a
        function of C which is not quiet, and for a str.format whose text the call does not show."""
        if kind is CallKind.WHOLE:
            name = function.__name__
            # The names in the code tell what it does with vars(), and the recorder hears getattr().
            is_told = vars(builtins)[name] is function if name in _ATTRIBUTE_READERS else name in code.co_names
            self.reads_whole = self.reads_whole or not is_told
        elif kind is CallKind.GETTER:
            names = _names_of_getter(function)
            self.asked_names |= names
            self.shows = True
            return _is_a(function, operator.attrgetter) or self._judge_caller(code, function, first)
        elif kind is CallKind.TEMPLATE:
            text = first if _is_a(function, types.MethodDescriptorType) else function.__self__
            names = _names_of_template(str.__str__(text)) if _is_a(text, str) else None
            self.asked_names |= names or frozenset()
            self.shows = True
            return names is not None
        elif kind is CallKind.FIELD:
            descriptor = function.__self__ if type(function) is types.MethodWrapperType else first
            self.reads_whole = self.reads_whole or not _is_a(descriptor, _DESCRIPTORS)
            self.asked_names |= {descriptor.__name__} if _is_a(descriptor, _DESCRIPTORS) else set()
        else:
            self.shows = self.shows or kind is CallKind.SHOWS
            if first is not sys.monitoring.MISSING and not is_constant(first):
                self.asked_names |= names_asked(_entry_of(function))
        return True

    def _on_call(self, code: types.CodeType, offset: int, function: Any, first: Any) -> Any:
        """Judge a call of the forward.  A call of the session itself is none, and the code of the trace gives no event
        again (_FILES_OF_TRACE).

        Most calls of a forward are ones in which no judge finds anything, such
        as len() in code of torch.  _is_quiet knows many of these at once.
        """
        if code.co_filename in _FILES_OF_TRACE:
            return sys.monitoring.DISABLE
        is_judged = threading.get_ident() == self._thread and not _is_vessel_file(code.co_filename)
        try:
            if is_judged and not self._is_quiet(code, offset, function, first):
                self._judge_call(code, offset, function, first)
        except Exception as error:
            # An error of an event would come out in the middle of the forward.
            if not is_error_of_session(error):
                raise
            # Its frames hold the trace, so only the last line of them stays.
            frames = traceback.extract_tb(error.__traceback__)
            error.add_note(f"{frames[-1].filename}:{frames[-1].lineno}, in a call of the type {type(function).__name__}")
            self.own_error = error.with_traceback(None)
        return None

    def _is_quiet(self, code: types.CodeType, offset: int, function: Any, first: Any) -> bool:
        """True for a call in which _judge_call finds nothing but a held or an unheld tensor, which this function keeps
        in its place (_note_held).  False says nothing, and the judges decide."""
        # Code of C can call the first argument with no event, and a judge looks at a class and at a function there.  The
        # __call__ of a module is Python code, which gives its own events.
        if callable(first) and not _is_a(first, torch.nn.Module):
            return False
        kind = type(function)
        if kind is types.FunctionType or kind is types.MethodType:
            return self._is_quiet_in_python(function, first)
        if issubclass(kind, torch.nn.Module):
            return is_library_code(code)
        facts = _facts_of(function)
        if facts is None or facts.is_listed:
            return False
        module = _module_of(function)
        is_of_torch = module == "torch" or module.startswith("torch.")
        if not is_of_torch and not (module == "builtins" and facts.is_in_table):
            return False
        if _is_a(first, torch.Tensor):
            if not (is_known_function(facts.name) and is_known_tensor_name(facts.name)):
                return False
            self._note_held(first, facts.name)
            return True
        # A function of torch with no argument reads a flag, and one that is not known can take a tensor in a list.
        return kind is types.MethodDescriptorType or not is_of_torch or facts.is_held_flag or (
            first is not sys.monitoring.MISSING and is_known_function(facts.name))

    def _is_quiet_in_python(self, function: Any, first: Any) -> bool:
        """_is_quiet for a function or a method of Python code.  Its code gives its own events, so only its name and its
        module matter, and a program can write both."""
        is_method = type(function) is types.MethodType
        inner = function.__func__ if is_method else function
        if type(inner) is not types.FunctionType:
            return False
        name, module = inner.__name__, inner.__module__
        # A program can give a function a module and a name of a class with an == of its own.
        if type(module) is not str or type(name) is not str:
            return False
        if module == "builtins" and inner.__code__.co_filename == __file__:
            # The recorder of the names hears the name itself, and it calls the function of C in this file.
            return True
        if not (module == "torch" or module.startswith("torch.")) or name in HOST_READS:
            return False
        tensors = [value for value in (first, function.__self__ if is_method else None) if _is_a(value, torch.Tensor)]
        if tensors and (is_method and tensors[-1] is function.__self__ or _find_in_class(torch.Tensor, name) is function) and (
                not is_known_tensor_name(name)):
            return False
        if is_method:
            for tensor in tensors:
                self._note_held(tensor, name)
        return True

    def _judge_call(self, code: types.CodeType, offset: int, function: Any, first: Any) -> None:
        """Keep the first host read, the first read of a fact or of an identity, the first impure call, the first read
        of a flag, the first guard of a key and the first call that can read another state."""
        is_program = not is_library_code(code)
        variable = _variable_of(function, first) if is_program else None
        if variable is not None and self._is_own_value(variable, function.__name__):
            return
        kind = type(function)
        # Most calls: a function of Python, one of C, and a method of C.
        is_plain = kind is types.FunctionType or kind is types.BuiltinFunctionType or kind is types.MethodDescriptorType
        if not is_plain and self.hidden_ops is None and any(function is guard for guard in _KEY_GUARDS):
            self.hidden_ops = self._seen(f"torch._C.{function.__name__}")
        if kind is types.BuiltinFunctionType and any(function is start for start in _THREAD_STARTS):
            self.state_call = self.state_call or self._seen(
                "threading.Thread.start, and no trace hears what another thread reads, so start it outside of the "
                "forward")
        if self.state_call is None and is_program:
            self._keep_state_call(code, function, first)
        if is_program and _gives_address(function, first):
            self.identified.setdefault(id(first), (first, self._seen(function.__name__)))
        if not is_plain or issubclass(type(first), _DIRECT_KINDS):
            self._judge_direct_read(code, offset, function, first)
        if kind is not types.FunctionType and not self.hands_functions:
            self.hands_functions = _is_handing_call(code, offset, function)
        if kind is not types.FunctionType:
            self._note_hidden_reads(function, first)
        if kind is not types.FunctionType or _is_of_numpy(function):
            if self.unknown_call is None and not _is_quiet_file(code.co_filename):
                self._judge_call_of_c(code, offset, function, first)
        inner = function
        while type(inner) is types.MethodType:
            inner = inner.__func__
        if not is_plain and not _is_a(inner, _CALLABLES):
            return
        name = str.__str__(inner.__name__)
        owner = None if kind is types.FunctionType else _read_attribute(function, "__self__")
        if self.host_read is None and name in HOST_READS:
            # A function of torch._C can take its tensors in a list, a tuple or a dict.
            is_of_torch = _module_of(function) == "torch._C"
            if is_of_torch or _is_a(first, torch.Tensor) or _is_a(owner, torch.Tensor):
                self.host_read = self._seen(f"{'torch._C' if is_of_torch else 'Tensor'}.{name}")
        tensors = [value for value in (first, owner) if value is not None and _is_a(value, torch.Tensor)]
        for tensor in tensors:
            self._judge_function(code, function, tensor)
            if kind is not types.FunctionType and not _is_vessel_file(code.co_filename):
                self._note_held(tensor, name)
        if self.impure_call is None and is_program:
            module = _module_of(function)
            if (module in _IMPURE_MODULES or module.startswith(_IMPURE_PACKAGE)
                    or (module == "datetime" and name in _CLOCK_METHODS)):
                self.impure_call = self._seen(f"{module}.{name}")
        if self.flag_read is None and type(function) is types.BuiltinFunctionType and name not in _HELD_FLAGS:
            module = function.__module__
            has_argument = first is not sys.monitoring.MISSING
            reads_flag = is_program and name.startswith(_FLAG_NAMES) and not _is_a(first, torch.Tensor)
            if _is_a(owner, torch.Generator):
                self.flag_read = self._seen(f"torch.Generator.{name}")
            elif type(module) is str and module in _FLAG_MODULES and (reads_flag or not has_argument):
                self.flag_read = self._seen(f"{module}.{name}")
        # A call with keywords alone has no first argument for the event.
        has_other_argument = first is not sys.monitoring.MISSING or _instruction_at(code, offset)[0] != "CALL"
        if kind is types.BuiltinFunctionType and self.flag_read is None and not tensors and has_other_argument:
            self._judge_other_function(code, function)


class NameRecorder:
    """The names that one forward asks of the objects of a walk through getattr and hasattr.

    The code of a forward does not hold a name that it computes, such as
    getattr(self, f"norm{index}"), and an event of sys.monitoring gives the
    object of a call but not the name.  So for the time of one traced forward,
    the recorder stands in the place of getattr and hasattr in builtins.  Its
    functions keep each name that the thread of the forward asks of any object,
    also when code of torch asks, as get_submodule does.  No id tells an object
    that the forward makes, and super() gives another one for each call, so a name
    counts for each object.  They keep the names that it asks of a tensor also
    alone (tensor_names).  Then they call the original, so the result and the
    error are the same.

    builtins belongs to the whole process, so these rules hold:

    - One recorder at a time holds the place.  A second trace gets no place.
    - The originals are the functions at the import of this module.  When
      builtins holds another function, such as one of another tool, the
      recorder does not take the place.
    - remove() puts each original back, but it leaves a function that another
      tool put over the recorder in the meantime.  Such a function goes on to
      call the one of the recorder, which then only calls the original.
    - After remove() the recorder holds no object, only names.  Its functions
      hold the recorder, so it drops them, and no cycle waits for the collector.
    """

    __slots__ = ("names", "tensor_names", "_thread", "_readers")

    # The recorder that stands in builtins.  One call of a dict takes the place
    # or finds it taken, so no error of a signal handler comes between.
    _standing: dict[str, NameRecorder] = {}

    def __init__(self) -> None:
        """Make a recorder with no name yet."""
        self.names: set[str] = set()
        self.tensor_names: set[str] = set()
        self._thread = 0
        self._readers: dict[str, Callable[..., Any]] = {}

    def _recording(self, original: Callable[..., Any]) -> Callable[..., Any]:
        """A function that keeps the name of a call and then calls the original."""

        @functools.wraps(original)
        def read(*args: Any, **kwargs: Any) -> Any:
            """Keep the name that the thread of the forward asks, and call the original."""
            if len(args) > 1 and _is_a(args[1], str) and threading.get_ident() == self._thread:
                # The watch of the replay module compares the names and runs no
                # Python code, so a name of a subclass of str goes in as a str.
                name = str.__str__(args[1])
                caller = sys._getframe(1).f_code
                if name in _OWN_NAMES and caller in _COPYING_CODES:
                    return original(*args, **kwargs)
                if _is_a(args[0], torch.Tensor) or args[0] is torch.Tensor:
                    self.tensor_names.add(name)
                self.names.add(name)
            standing = vars(builtins)[original.__name__]
            if not self._thread and type(standing) is types.FunctionType and standing.__code__.co_filename == __file__:
                # A module that another thread loaded in an earlier trace kept this function.
                return standing(*args, **kwargs)
            return original(*args, **kwargs)

        return read

    def install(self) -> bool:
        """Take the place of the readers in builtins, or return False when another recorder or another tool has it."""
        if self._standing.setdefault("builtins", self) is not self:
            return False
        if any(vars(builtins)[name] is not original or not isinstance(original, types.BuiltinFunctionType)
               for name, original in _ATTRIBUTE_READERS.items()):
            self.remove()
            return False
        self._thread = threading.get_ident()
        self._readers.update((name, self._recording(original)) for name, original in _ATTRIBUTE_READERS.items())
        vars(builtins).update(self._readers)
        return True

    def remove(self) -> None:
        """Put the originals back, and drop each object.  A recorder that does not stand there does nothing, and a
        second call does what an error of a signal handler stopped."""
        if self._standing.get("builtins") is not self:
            return
        for name, original in _ATTRIBUTE_READERS.items():
            if vars(builtins)[name] is self._readers.get(name):
                vars(builtins)[name] = original
        self._thread = 0
        self._readers.clear()
        self._standing.pop("builtins", None)


class _Holder(NamedTuple):
    """A namespace that code reads by attribute names: the __dict__ of an object, of a class or of a module.

    skipped holds the names that the pins hold in another way.  followed holds
    each name whose value the walk followed, with the read that reached it.
    lazy is the object whose __dict__ the walk pins when the walked code reads
    a name of it, or None when the walk pins the namespace in another way.
    is_module is True for a module in the tree of the model.
    """

    namespace: Mapping[str, Any]
    place: str
    skipped: frozenset[str]
    followed: set[tuple[str, Read]]
    lazy: Any
    is_module: bool = False


# The names that logging itself puts on a logger.  Each other one is a value of the program.
_LOGGER_FIELDS = frozenset(vars(logging.Logger("the fields of a logger")))
# The classes of an annotation such as list[float] | None, which no code can change.
_ANNOTATION_KINDS = (types.UnionType, types.GenericAlias)
# The classes of the values that _PinWalk._follow_code takes, beside sys.modules.
_CODE_KINDS = (torch.nn.Module, torch.Tensor, types.ModuleType, type, logging.Logger, *_CALLERS, *_WRAPPERS, *_C_CALLABLES,
               *_FIXED_OBJECTS, *_ANNOTATION_KINDS)


# The classes of the values of a library that are code, or a lock, whose state gives a forward no value.  A logger is one of
# them too, but it has a level.
_KINDS_WITH_NO_STATE = (types.FunctionType, types.BuiltinFunctionType, *_CODE_KINDS, _thread.LockType, _thread.RLock)
# The modules whose own tables give a forward no value, each with the kinds of the exceptions.  A question for a level reads
# the loggers and the tables of the names.  An import gives a module, whose names have their own watch.
_QUIET_MODULES: dict[str, tuple[type, ...]] = {
    "logging": (dict, logging.Logger, logging.Manager), "warnings": (), "_py_warnings": (), "threading": (), "importlib": ()}


def _is_library_state(value: Any, look: Callable[[Any], type] = type) -> bool:
    """True for a value of a module or of a class of a library whose content a program can change: a container, a logger,
    or an object that no code can call.  look gives the class of a value (_Door.class_of).  It runs no code of a program."""
    # Most values of a library are functions, and no object of C gets the class of another one.
    if _is_a(value, _KINDS_WITH_NO_STATE):
        return _is_a(value, logging.Logger)
    cls = look(value)
    return not (is_constant(value) or any(_find_in_class(cls, name) is not _ABSENT for name in ("__call__", "__get__")))


def _value_in(holder: Any, name: str) -> Any:
    """The value of a name that a module or a class holds, read with no code of it."""
    return _find_in_class(holder, name) if _is_a(holder, type) else _dict_of_module(holder)[name]


class LibraryState(NamedTuple):
    """A value with a state (_is_library_state) that code of a library reads by a name, with that code and its place."""

    value: Any
    code: types.CodeType
    place: str


def _states_of(holder: Any, names: Iterable[str], look: Callable[[Any], type]) -> Iterator[tuple[str, Any]]:
    """The names of a module or of a class, among some that it holds, whose value has a state, with that value.  look gives
    the class of a value (_is_library_state)."""
    for name in sorted(names):
        value = _value_in(holder, name)
        if _is_library_state(value, look):
            yield name, value


def _states_read_by(readers: Mapping[types.CodeType, dict[str, Any]], classes: Iterable[Any], libraries: dict[int, bool],
                    door: _Door | None = None) -> Iterator[LibraryState]:
    """Each value with a state that some code of a library can read: in its own module, in the modules and the classes that
    it names, and in the classes, whose objects it can get.

    Args:
        readers: The code, each with its globals
        classes: The classes that the walk reached
        libraries: What is a module or a class of a library, by the id (_read_namespaces)
        door: The door of a walk, which takes each module, each class and the globals of the code before the read of their
            names, or None for a look with no walk

    sys.modules does not count, because an import has its own watch.  Linear in
    the names of the code for each module and each class.
    """
    readers_of: dict[str, types.CodeType] = {}
    hear, look = (None, type) if door is None else (door.hear_namespace, door.class_of)
    for code, namespace in readers.items():
        found = _names_of(code)
        if hear is not None:
            hear(namespace)
        module = str(namespace.get("__name__"))
        kinds = _QUIET_MODULES.get(module.partition(".")[0], (object,))
        readers_of |= dict.fromkeys(found.attributes, code) if kinds == (object,) else {}
        values = {name: namespace[name] for name in sorted(found.globals & namespace.keys())}
        modules = [other for name in found.imports for other in _imported_modules(name, namespace)]
        states = [(f"{module}.{name}", value) for name, value in values.items() if _is_library_state(value, look)]
        for holder, held in _read_namespaces(found.attributes, [*values.values(), *modules], libraries, hear):
            states.extend((f"{_name_of_namespace(holder)}.{name}", value) for name, value in _states_of(holder, held, look))
        yield from (LibraryState(value, code, place) for place, value in states
                    if _is_a(value, kinds) and value is not sys.modules)
    for holder, held in _read_namespaces(readers_of.keys(), classes, libraries, hear):
        yield from (LibraryState(value, readers_of[name], f"{_name_of_namespace(holder)}.{name}")
                    for name, value in _states_of(holder, held, look))


# An event of a log: the object, the key or None for the whole object, the value of the name before the event or
# NotImplemented for none, the number of the thread that wrote, and the code that wrote or None (begin_log of
# replay_module.cpp).
type LogEvent = tuple[Any, Any, Any, int, types.CodeType | None]
# The file of the code that runs a finalizer of weakref.finalize.  The function can be one of C, such as setattr.
_FINALIZER_FILE = weakref.finalize.__call__.__code__.co_filename


class StateLog:
    """The writes of the watched state while a session tries to make a plan, in three parts that follow each other.

    The walk reads the state, then the forward runs, and only the prepare gives the plan a watch of its own.  A finalizer,
    a signal handler or another thread can write the state in between.  The pins would then hold an object that the program
    no longer uses, and no later change of the new one would end the plan.  So the walk listens to each dict and to each
    class before it reads it (listen), and the log hears each write from then on, up to the watch of the plan.

    Only the trace tells which names of a library the forward reads, and the forward has read them then.  So the log hears
    sys.modules and the names of each module of the process from its start (begin).  Beside a library such as transformers
    these are some 4,400 dicts.

    The parts are lists that the replay module fills (begin_log), with the object, the key, the value before the event, the
    thread and the code of each one.  One part begins before the last one ends, so a write between two parts stands in
    both.

    Attributes:
        before: The events up to the start of the forward
        during: The events of the forward
        after: The events from its end on
        listen: Watches a dict or a class up to the end of the log
    """

    __slots__ = ("before", "during", "after", "listen", "_module", "_thread")

    def __init__(self, module: Any) -> None:
        """Make a log with no event for a forward of this thread, which hears nothing yet.  module is the replay module."""
        self.before: list[LogEvent] = []
        self.during: list[LogEvent] = []
        self.after: list[LogEvent] = []
        self.listen: Callable[[Any], None] = module.listen
        self._module, self._thread = module, threading.get_ident()

    def begin(self) -> None:
        """Hear each write of the objects that listen gets, of sys.modules and of the names of each module.  Linear in the
        modules of the process."""
        self._module.begin_log(self.before)
        self._module.listen_to_modules(sys.modules)

    def begin_forward(self) -> None:
        """Take the events from now on as the ones of the forward."""
        self._module.begin_log(self.during)
        self._module.end_log(self.before)

    def end_forward(self) -> None:
        """Take the events from now on as the ones after the forward."""
        self._module.begin_log(self.after)
        self._module.end_log(self.during)

    def writes(self) -> list[LogEvent]:
        """The events that can make the pins of the try wrong (ReplayPins.is_written).

        Each write inside of the forward counts, because the forward can have read the name after it.  Under the other
        object it can also have read other names than in each other call, and then the plan watches too few.  So a name that
        one finalizer writes and another one takes back counts too.

        Only a name that code of a library takes back does not count (_names_taken_back).  Code of torch gives a name of its
        module another value for the time of a call, such as the getter of a context in torch._library.fake_impl, and each
        forward does the same.

        The recorder of the session puts its own readers into the builtins for each trace (NameRecorder), and no plan watches
        these names (hold_library_names).
        """
        names, taken_back = vars(builtins), self._names_taken_back()
        events = [*self.before, *(event for event in self.during
                                  if type(event[1]) is not str or (id(event[0]), event[1]) not in taken_back), *self.after]
        return [event for event in events if event[0] is not names or event[1] not in _ATTRIBUTE_READERS]

    def _names_taken_back(self) -> set[tuple[int, str]]:
        """The names that only code of a library wrote inside of the forward, in its own thread, and that hold their first
        value again.  Each one is the id of its dict and the key.  One function can write such a name and another one take it
        back, as __enter__ and __exit__ of warnings.catch_warnings do, so all writes of a name count together.  Linear in the
        events."""
        first: dict[tuple[int, str], tuple[dict[Any, Any], Any]] = {}
        others = set()
        for holder, key, former, thread, code in self.during:
            if type(key) is not str:
                continue
            name = id(holder), key
            first.setdefault(name, (holder, former))
            if thread != self._thread or code is None or code.co_filename == _FINALIZER_FILE or not is_library_code(code):
                others.add(name)
        return {name for name, (holder, former) in first.items()
                if name not in others and dict.get(holder, name[1], NotImplemented) is former}

    def end(self) -> bool:
        """Hear nothing more, and tell whether the log holds each event.  A second call changes nothing."""
        parts = self.before, self.during, self.after
        for part in parts:
            self._module.end_log(part)
        # A full part can lack an event.
        return max(map(len, parts)) < self._module.MOST_EVENTS


class _Door:
    """The door of a walk to the state of the program.  Each read of the walk goes through it, and each method states how a
    later write of what it gives shows.  There are three answers:

    1. A watcher of CPython hears the write, also the log of the try (StateLog).  So the walk reads the names of a dict (hear)
       and of a class (hear_class) and the code and the defaults of a function (hear_function).
    2. No watcher hears it, so the door holds what the first read gave, and a compare by identity finds another object.  So
       the walk reads the class and the __dict__ of an object (take, class_of), the __dict__ and the annotations of a
       function (dict_of_function, annotations_of), a field of C (field), the content of a cell and of a slot (content_of,
       slots_of), and the items of a list, of a set and of an OrderedDict (lists_of, items_of).
    3. Neither of the two.  Then has_unheld is True, and no walk lives on (ReplayPins.walked_state).  A read of a field of C
       that no table names is one, so a new kind of read keeps no walk before it has one of the first two answers.

    The first read of an object counts, and a second one gives the same.  A step that reads an object with no door reads one
    that the door took before, so a write between the two shows too.  What nothing can write, such as an item of a tuple,
    needs no door.

    Attributes:
        listen: Watches a dict or a class up to the end of the log, or None for a walk with no log
        facts: The facts of each class that the walk met, by its id
        dicts: Each dict of the first answer, by its id, as in each table here, which holds the object, so no other one gets
            its id
        classes: Each class of the heap of the first answer
        functions: Each function of the first answer, beside the walked ones, which the walk holds itself
        objects: Each object with its class and its __dict__
        seen: Each object whose class alone counts, because the walk only asked if code can call it
        references: The name or the descriptor, the holder and the content of each reference, as the replay module takes them
        function_dicts: The same for the __dict__ of each function
        lists: Each list, each set and each OrderedDict with its items
        has_unheld: True after a read with the third answer
    """

    __slots__ = ("listen", "facts", "dicts", "classes", "functions", "objects", "seen", "references", "function_dicts", "lists",
                 "has_unheld")

    def __init__(self, listen: Callable[[Any], None] | None) -> None:
        """Start with no object.  With None for listen, no log hears the objects."""
        self.listen = listen
        self.facts: dict[int, _ClassFacts] = {}
        self.dicts: dict[int, dict[Any, Any]] = {}
        self.classes: dict[int, type] = {}
        self.functions: dict[int, types.FunctionType] = {}
        self.objects: dict[int, ObjectPin] = {}
        self.seen: dict[int, tuple[Any, type]] = {}
        self.references: dict[tuple[int, Any], tuple[Any, Any, Any]] = {}
        self.function_dicts: dict[int, tuple[int, types.FunctionType, dict[str, Any]]] = {}
        self.lists: dict[int, tuple[Any, tuple[Any, ...]]] = {}
        self.has_unheld = False

    def _tables(self) -> tuple[dict[Any, Any], ...]:
        """Each table of the door."""
        return (self.facts, self.dicts, self.classes, self.functions, self.objects, self.seen, self.references,
                self.function_dicts, self.lists)

    def mark(self) -> tuple[tuple[int, ...], bool]:
        """The state of the door now, for go_back(): the count of the entries of each table, and has_unheld."""
        return tuple(map(len, self._tables())), self.has_unheld

    def go_back(self, mark: tuple[tuple[int, ...], bool]) -> _Door:
        """Another door that holds what this one held at a mark, for a second walk from there on.  A table keeps the order of
        its entries, and no later read takes one away, so they are the first ones.  Linear in them."""
        other, (counts, other_has_unheld) = _Door(self.listen), mark
        for table, whole, count in zip(other._tables(), self._tables(), counts, strict=True):
            table.update(itertools.islice(whole.items(), count))
        other.has_unheld = other_has_unheld
        return other

    def take(self, value: Any, place: str) -> tuple[type, _ClassFacts, dict[str, Any] | None]:
        """Give the class of an object, the facts of the class and the __dict__ of the object, and hold it with its class, its
        __dict__ and its fields of C.  The __dict__ is None for an object with none, for one whose class gives another one
        than CPython, and for a class, whose names are for hear_class.  The class of a class is its metaclass.  A function
        has methods of its own.

        The walk calls this for each object that it meets, so one answer holds the three, and a step asks one time."""
        pin = self.objects.get(id(value))
        if pin is not None:
            _, _, cls, namespace = pin
            return cls, self.facts[id(cls)], None if namespace is _CLASS_ALONE else namespace
        cls = type(value)
        facts = self.facts.get(id(cls)) or self.facts_for(cls)
        _, _, has_dict, is_usual, can_change, fields = facts
        if fields:
            self.hold_fields(value, fields)
        if not (can_change or has_dict):
            return cls, facts, None
        if issubclass(cls, type):
            if can_change:
                self.objects[id(value)] = new_record(ObjectPin, (place, value, cls, _CLASS_ALONE))
            return cls, facts, None
        namespace = None if not has_dict else vars(value) if is_usual else _dict_of(value)
        if namespace is not None:
            self.hear(namespace)
        self.objects[id(value)] = new_record(ObjectPin, (
            place, value, cls, _CLASS_ALONE if has_dict and namespace is None else namespace))
        return cls, facts, namespace

    def facts_for(self, cls: type) -> _ClassFacts:
        """The facts of a class, after the log hears it."""
        facts = self.facts.get(id(cls))
        if facts is None:
            facts = self.facts[id(cls)] = _facts_of_class(self.hear_class(cls))
        return facts

    def class_of(self, value: Any) -> type:
        """Give the class of a value that the walk only looks at, and hold it when a program can change it."""
        pin = self.objects.get(id(value))
        if pin is not None:
            return pin.cls
        cls = type(value)
        if _can_change(cls):
            cls = self.hear_class(self.seen.setdefault(id(value), (value, cls))[1])
        return cls

    def hold_fields(self, value: Any, fields: Iterable[types.MemberDescriptorType]) -> None:
        """Hold what some fields of C of an object give."""
        for field in fields:
            if (id(value), field.__name__) not in self.references:
                self.references[id(value), field.__name__] = (field, value, field.__get__(value))

    def field(self, value: Any, name: str) -> Any:
        """Give a field of C of an object that take() took.  A field in none of the two tables has the third answer."""
        held = self.references.get((id(value), name))
        if held is not None:
            return held[2]
        if not any((id(base), name) in _LASTING_FIELDS for base in _class_field(type(value), "__mro__")):
            self.has_unheld = True
        return _read_attribute(value, name)

    def hear_function(self, function: types.FunctionType) -> None:
        """Take a function before the read of its code and of its defaults.  The function watcher tells each write of them."""
        self.functions.setdefault(id(function), function)

    def dict_of_function(self, function: types.FunctionType) -> dict[str, Any]:
        """Give the __dict__ of a function, and hold it."""
        held = self.function_dicts.get(id(function))
        if held is None:
            held = self.function_dicts[id(function)] = (_DICT_FIELD, function, self.hear(vars(function)))
        return held[2]

    def annotations_of(self, value: Any) -> dict[str, Any] | None:
        """Give the annotations of a function or of a class that something asked for before, or None.  The door holds the ones
        of a function, also none, and the watcher of a class tells each write of its ones."""
        found = _annotations_of(value)
        if not _is_a(value, types.FunctionType):
            return found
        held = self.references.setdefault((id(value), _ANNOTATIONS_FIELD), (
            _ANNOTATIONS_FIELD, value, _ANNOTATIONS_FIELD if found is None else found))[2]
        return None if held is _ANNOTATIONS_FIELD else held

    def content_of(self, cell: types.CellType) -> Any:
        """Give the content of a closure cell, and hold it, or _ABSENT for an empty one, whose first content nothing tells."""
        held = self.references.get((id(cell), 0))
        if held is not None:
            return held[2]
        try:
            content = cell.cell_contents
        except ValueError:
            self.has_unheld = True
            return _ABSENT
        self.references[id(cell), 0] = (0, cell, content)
        return content

    def slots_of(self, value: Any, slots: Iterable[types.MemberDescriptorType]
                 ) -> tuple[tuple[types.MemberDescriptorType, Any], ...]:
        """Give what each slot of an object holds, or _ABSENT for an empty one (_content_of), and hold it."""
        found = tuple((slot, _content_of(slot, value)) for slot in slots)
        self.references.update(((id(value), slot), (slot, value, slot if held is _ABSENT else held)) for slot, held in found)
        return found

    def lists_of(self, value: Any) -> tuple[tuple[list[Any], tuple[Any, ...]], ...] | None:
        """Give the lists of a plain value (_lists_in), and hold each list that this look reads."""
        parts, is_plain = _find_lists(value)
        for rows, items in parts:
            if items is None:
                self.has_unheld = True
            else:
                self.lists.setdefault(id(rows), (rows, items))
        return parts if is_plain else None

    def items_of(self, rows: set[Any] | collections.OrderedDict[Any, Any]) -> tuple[Any, ...]:
        """Give the items of a set or the keys of an OrderedDict in their order, and hold them with their classes."""
        items = self.lists.setdefault(id(rows), (rows, _ordered_items(rows)))[1]
        for item in items:
            self.class_of(item)
        return items

    def state(self) -> tuple[tuple[Any, ...], ...]:
        """The references, the objects and the lists that the door holds, as three parts of a state for the replay module
        (ReplayPins.pinned_state).  Linear in them."""
        return (tuple(itertools.chain.from_iterable((*self.references.values(), *self.function_dicts.values()))),
                (*_references_of(self.objects.values()),
                 *itertools.chain.from_iterable((value, cls, cls) for value, cls in self.seen.values())),
                tuple(self.lists.values()))

    def hear(self, holder: dict[Any, Any]) -> dict[Any, Any]:
        """Give a dict back after the log hears it."""
        key = id(holder)
        if key not in self.dicts:
            self.dicts[key] = holder
            if self.listen is not None:
                self.listen(holder)
        return holder

    def hear_class(self, cls: type) -> type:
        """Give a class back after the log hears it and the classes that it derives from.  CPython tells a change of a
        base for each class that derives from it, and no program can change a class of C."""
        if id(cls) not in self.classes and cls.__flags__ & _HEAP_CLASS:
            self.classes[id(cls)] = cls
            if self.listen is not None:
                self.listen(cls)
        return cls

    def hear_namespace(self, holder: Any) -> Any:
        """Give a module, a class or a globals dict back after the log hears its names."""
        if _is_a(holder, type):
            self.hear_class(holder)
        else:
            self.hear(_dict_of_module(holder) if _is_a(holder, types.ModuleType) else holder)
        return holder


class Told(NamedTuple):
    """What the traced forwards of a model told its walk (_PinWalk).

    Attributes:
        names: The names that they computed for getattr (NameRecorder)
        reads_namespaces: True when code of a library read a whole namespace
        codes: The code that they ran, or None for a walk of all code
        state_readers: The code of a library that read a state, each with its globals (unknown_state_readers)
        library_code: Each code of a library that the first forward of a large model ran, with its globals.  It can read a
            state behind a class that only the walk finds
    """

    names: frozenset[str] = frozenset()
    reads_namespaces: bool = False
    codes: frozenset[types.CodeType] | None = None
    state_readers: Mapping[types.CodeType, dict[str, Any]] = types.MappingProxyType({})
    library_code: Mapping[types.CodeType, dict[str, Any]] = types.MappingProxyType({})


class LargeWalkError(Exception):
    """The walk reaches more values or functions than one of all code takes (_MOST_VALUES, _MOST_FUNCTIONS)."""


# The operations that load a global and that give the next one a larger argument.
_LOAD_GLOBAL, _EXTENDED_ARG = dis.opmap["LOAD_GLOBAL"], dis.EXTENDED_ARG


def _loaded_globals(code: types.CodeType) -> Iterator[str]:
    """The names of the globals that a code object loads, from its bytes alone.  Linear in the bytes."""
    units, names = code.co_code, code.co_names
    place = units.find(_LOAD_GLOBAL)
    while place >= 0:
        if place % 2 == 0:
            argument, before, shift = units[place + 1], place - 2, 8
            while before >= 0 and units[before] == _EXTENDED_ARG:
                argument |= units[before + 1] << shift
                before, shift = before - 2, shift + 8
            yield names[argument >> 1]
        place = units.find(_LOAD_GLOBAL, place + 1)


def _has_more_functions(classes: Iterable[type], bound: int) -> bool:
    """True when a walk of all code from some classes surely reaches more functions than a bound.

    The count takes the functions of each class and what their code loads as a global: a
    function, one that it wraps, and a class of the program.  A walk takes these too
    (_PinWalk), and it takes more, so False says nothing.  The count decodes no code, so one
    function costs some 10 us.  It reads the state with no door, because its answer changes
    only the way to a plan and nothing that a plan holds.  Linear in the functions.
    """
    seen: set[int] = set()
    functions = {id(function): function for cls in classes for function in _functions_with(cls, seen)}
    pending = list(functions.values())
    while pending and len(functions) <= bound:
        function = pending.pop()
        values = [dict.get(vars(function), "__wrapped__")]
        if not is_library_code(function.__code__):
            read = functools.partial(dict.get, function.__globals__)
            values += (value for code in nested_codes(function.__code__) for value in map(read, _loaded_globals(code))
                       if type(value) is types.FunctionType or (_is_a(value, type) and not _is_library(value)))
        new = {id(found): found for value in values for found in _functions_with(value, seen) if id(found) not in functions}
        functions |= new
        pending += new.values()
    return len(functions) > bound


def _functions_with(value: Any, seen: set[int]) -> list[types.FunctionType]:
    """The functions that a walk surely takes with a value: the value itself, or the ones of a class and of its bases, or
    none.  seen holds the ids of the classes that gave theirs before.  Linear in the names of the classes."""
    if type(value) is types.FunctionType:
        return [value]
    found: list[types.FunctionType] = []
    for base in _class_field(value, "__mro__") if _is_a(value, type) else ():
        if id(base) not in seen and _class_field(base, "__flags__") & _HEAP_CLASS:
            seen.add(id(base))
            of_base = (_class_field(base, "__dict__").get("forward"),) if _is_library(base) else _functions_of_class(base)
            found += (function for function in of_base if type(function) is types.FunctionType)
    return found


class _PinWalk:
    """The walk from the classes of a module tree to each Python value that their code reads.

    The walk has no record of the object that an attribute name belongs to, so
    it reads each attribute name of the walked code in each namespace that it
    reached.  So it can watch more than the forward reads, and it does not miss
    a value that the forward reads by a name.  The code does not hold a name
    that it computes for getattr, so the walk takes the names that a recorder
    learned in an earlier forward (learned).  When the walked code reads a
    whole namespace by a computed key, the walk follows each name of each
    namespace.  The walk ends, because it takes each function and each class
    one time, and each value one time for each read.  Linear in them.

    A library such as transformers has so much code that each of its names leads to
    another module.  A forward runs a small part of it, and only code that runs reads
    a value.  So such a model gets a walk of the code that its traced forwards ran
    (ran).  A replay stands for a forward with the same watched state, which takes
    the same path and runs the same code.  The trace of the forward of a plan makes
    sure that this walk knew each code object (ReplayPins.unknown_codes).  A function
    that such code reads and that did not run keeps its own state: its attributes,
    its defaults and its cells.

    A walk can stop after some steps and go on in a later call (go_on), and it can take
    more that a forward told it (extend).  What it found does not depend on the order: a
    walk that learned a name late follows the name in each namespace that it reached
    before.  So such a walk finds what a new one finds, as long as nothing wrote what it
    read (ReplayPins.walked_state).
    """

    def __init__(self, modules: list[nn.Module], places: dict[int, str], told: Told, constants: tuple[Any, ...],
                 door: _Door) -> None:
        """Look at the classes of the modules and at the state of each module, whose places have a name for a person.  With
        no codes in told, each code object counts, and a walk with too many steps raises LargeWalkError.  constants are
        the arguments that each call of the plan has, and a member of an enum among them can hold a state.  The walk reads
        each state through door, which took the modules before."""
        self.door, self._hear, self._hear_class, self._hear_namespace = door, door.hear, door.hear_class, door.hear_namespace
        self._ran = told.codes
        # The steps of the walk so far, and the most ones of a walk of all code.
        self.steps, self._values, self._has_count = 0, 0, False
        self.dicts: dict[int, dict] = {}
        self.places: dict[int, str] = {}
        self.types: dict[int, type] = {}
        # The classes of the program among them, whose attributes a forward
        # can write.
        self.classes: list[type] = []
        self.functions: dict[int, Any] = {}
        self.codes: set[types.CodeType] = set()
        # The globals of each function and the __dict__ of each module of
        # Python, each with the names that the walked code reads.  A script
        # that defines its model rebinds other globals in its loop, such as the
        # loop variable, so a watch of such a dict reacts only to these names.
        self.globals: dict[int, tuple[dict, set[str]]] = {}
        # The ids of the __dict__ of each module of Python, which each
        # attribute name of the walked code can read.
        self.namespaces: set[int] = set()
        # Each module and each class of a library that the walked code can
        # read, also one in an attribute, a closure cell, a default or a dict.
        self.libraries: dict[int, Any] = {}
        # The keys of sys.modules that the walk read.
        self.imported: set[str] = set()
        # Each closure cell with its name and its content.  No forward of the program names a cell of a function of a library.
        self.cells: list[tuple[str, types.CellType, Any]] = []
        # The references of the door that a plan compares, which are the fields of C of each followed object, and the ids of
        # the functions with an attribute that the walked code can read.
        self.compared: dict[tuple[int, Any], None] = {}
        self.read_functions: dict[int, None] = {}
        # The ids of the objects of which the walk read the class and some names, and not all that they reach.
        self.glanced: set[int] = set()
        # Each object whose class and whose __dict__ a replay compares.
        self.objects: dict[int, ObjectPin] = door.objects
        # Each tensor that the walked code reads by a name, with its place.
        self.tensors: dict[int, tuple[str, torch.Tensor]] = {}
        self.unwatched: list[UnwatchedState] = []
        # The __dict__ of each logger that the walked code can read, with its place, by the id of the logger.  The fields of
        # logging itself change no result, but a program can keep a value beside them.
        self.loggers: dict[int, tuple[str, dict[str, Any]]] = {}
        # The read that reaches each function of _READER_NAMES that the program holds.
        self.readers: set[Read | types.CodeType] = set()
        # The read that reaches each object of C that reads names itself, such as
        # an attrgetter, with the reads of that object.
        self.getters: list[tuple[Read | types.CodeType, frozenset[Read]]] = []
        # The memos, the lists of plain values and the sets that the walked code can read.
        self.memos: dict[int, HeldMemo] = {}
        self.lists: dict[int, HeldList] = {}
        # Whether the walk reached a types.SimpleNamespace, whose text and whose == code
        # of C makes from each value.
        self.has_space = False
        # Each attribute name that the walked code reads.
        self.names: set[str] = set(told.names)
        # Whether the walked code of the program computes a name for getattr,
        # whether it reads a whole namespace by a computed key, and whether code of a
        # library did that in a forward before.
        self.computes_names = False
        self.has_whole_read = False
        self.reads_namespaces = told.reads_namespaces
        self._tree = {id(module) for module in modules}
        # The functions to walk, the names to follow, each with the namespace and the place of its holder and with its read,
        # and the values whose annotations wait for a question for some (_follow_annotations).
        self._pending: list[Any] = []
        self._wanted: collections.deque[tuple[Mapping[str, Any], str, str, Read]] = collections.deque()
        self._annotated: list[tuple[Any, str]] = []
        # The functions of the classes with no code that ran, and the code of each walked function that counted so far.
        self._idle: list[types.FunctionType] = []
        self._counted: dict[int, tuple[types.CodeType, ...]] = {}
        self.holders: list[_Holder] = []
        self._held: set[int] = set()
        # Each value that the walk followed for a read, by its id and the read.  This table holds the value, so no later
        # object gets the id, also when the walk made the value itself, such as the arguments of an itemgetter.
        self._seen: dict[tuple[int, Read | types.CodeType], Any] = {}
        # The names that the code of the library classes of a class reads, by its id.
        self._read_in_library: dict[int, tuple[str, ...]] = {}
        # The special methods of each class of the program that code of C gives, by the id of the class, and each
        # class that a read reached.
        self._specials: dict[int, tuple[tuple[str, Any], ...]] = {}
        self._reached: set[tuple[int, Read | types.CodeType]] = set()
        # The objects with slots that the walked code can read.
        self.slots: dict[int, HeldSlots] = {}
        # The code of a library that reads a state, each with its globals.
        self._state_readers = told.state_readers
        # What is a module or a class of a library, by the id, and each name of one that _follow_library_state looked at.
        self._are_libraries: dict[int, bool] = {}
        self._looked_in_library: dict[int, set[str]] = {}
        self._looked_for_state: tuple[int, ...] | None = None
        # The holders that _look_at_holders looked at, the names that it looked for there, and whether it looked for each
        # name of the ones of the tree and of the other ones.
        self._looked = 0
        self._looked_for: frozenset[str] = frozenset()
        self._looked_for_each = (False, False)
        # The loggers whose level the walk watches, by the id of the __dict__, and the classes of the loggers.
        self._leveled: set[int] = set()
        for module in modules:
            place = places[id(module)]
            cls, facts, namespace = door.take(module, place)
            namespace = namespace or module.__dict__
            self._add_class(cls, _LAYER_READ)
            if facts.slots:
                self._hold_slots(module, cls, facts.slots, _LAYER_READ, place)
            self.holders.append(_Holder(namespace, place, _MODULE_FIELDS, set(), None, True))
            self._hold_lists_of_layer(cls, namespace, place)
            for owner in (module._parameters, module._buffers):
                for name, tensor in owner.items():
                    if tensor is not None:
                        self._hold_lazily(tensor, door.take(tensor, f"the tensor {place}.{name}")[2], f"{place}.{name}")
        for constant in constants:
            self._follow(constant, _LAYER_READ, "an argument of the call")

    def go_on(self, most: int | None = None) -> bool:
        """Walk on for about most steps, or up to the end with None, and tell whether the walk is at its end."""
        last, counted = None if most is None else self.steps + most, None
        while (self._pending or self._wanted or self._look_at_holders() or self._follow_library_state()
               or self._look_at_annotations()):
            while self._pending or self._wanted:
                if last is not None and self.steps >= last:
                    return False
                if self._ran is None and self.steps != counted:
                    # Each value and each function that the walk took counts a step.
                    counted = self.steps
                    self._look_at_size()
                if self._pending:
                    self._walk_function(self._pending.pop())
                else:
                    namespace, place, name, read = self._wanted.popleft()
                    value = namespace.get(name, _ABSENT)
                    # Most values are numbers and texts, or functions that another read reached.
                    if (value is not _ABSENT and id(type(value)) not in _PLAIN_CONSTANTS
                            and (id(value), read) not in self._seen):
                        self._follow(value, read, f"{place}.{name}")
        return True

    def extend(self, told: Told) -> None:
        """Take what more forwards told, for the next go_on.  told holds all that the walk knows too.  The memos count from
        here on, because each traced forward counts the ones that it calls.  Linear in the walked functions."""
        self.names |= told.names
        self.reads_namespaces = self.reads_namespaces or told.reads_namespaces
        self._state_readers = told.state_readers
        self.memos = {key: memo._replace(counts=_counts_of(memo.value)) for key, memo in self.memos.items()}
        if self._ran is None or told.codes is None or told.codes <= self._ran:
            return
        self._ran = told.codes
        self._pending.extend(function for function in self.functions.values()
                             if len(self._codes_of(function)) > len(self._counted[id(function)]))
        idle, self._idle = self._idle, []
        self._walk_later(idle)

    def _walk_later(self, functions: Iterable[Any]) -> None:
        """Keep the functions of a class for the walk, or for the forward that runs them (extend)."""
        for function in functions:
            if _is_a(function, types.FunctionType):
                self.door.hear_function(function)
            (self._pending if self._has_run(function) else self._idle).append(function)

    def _add_class(self, cls: type, reader: Read | types.CodeType) -> None:
        """Watch a class and each class that it derives from, and follow their special methods for the read that reaches
        the class.  A function of Python that is one tells its reads itself."""
        if (id(cls), reader) in self._reached:
            return
        self._reached.add((id(cls), reader))
        self._hear_class(cls)
        for base in cls.__mro__:
            if base.__flags__ & _HEAP_CLASS and id(base) not in self.types:
                self._watch_class(base)
            if id(base) in self._specials:
                self._add_class(self.door.take(base, base.__qualname__)[0], reader)
                for name, value in self._specials[id(base)]:
                    self._follow_called(value, reader, f"{base.__qualname__}.{name}")

    def _watch_class(self, cls: type) -> None:
        """Watch a class that the walk did not reach before, and walk its functions."""
        self.types[id(cls)] = cls
        if _is_library(cls):
            self._walk_later(filter(None, (cls.__dict__.get("forward"),)))
            return
        self.classes.append(cls)
        # The interpreter looks a special name up with no name in any code, such as an __enter__ that is a partial.
        # The one that torch gives to a class of tensors calls the function that the forward called.
        self._specials[id(cls)] = tuple(
            (name, value) for name, value in vars(cls).items() if name.startswith("__") and callable(value)
            and not _is_a(value, (type, types.FunctionType)) and value is not torch._C._disabled_torch_function_impl
            and not _is_of_extension(cls, value))
        kind = self.door.take(cls, cls.__qualname__)[0]
        if kind is not type:
            self._follow_library_reads(kind, cls)
        for value in vars(cls).values():
            # The functions of a class stand in these fields.
            if _is_a(value, (staticmethod, classmethod, property)):
                self.door.hold_fields(value, self.door.facts_for(type(value)).fields)
        self._walk_later(_functions_of_class(cls))
        self.holders.append(_Holder(vars(cls), cls.__qualname__, frozenset(), set(), None))

    def _look_at_size(self) -> None:
        """Raise LargeWalkError when a walk of all code passes a bound, or when a count of the functions that it would reach
        shows early that it does."""
        is_large = self._values > _MOST_VALUES or len(self.functions) > _MOST_FUNCTIONS
        if not is_large and not self._has_count and self.steps > _STEPS_BEFORE_COUNT:
            self._has_count = True
            is_large = _has_more_functions(self.classes, _MOST_FUNCTIONS)
        if is_large:
            raise LargeWalkError

    def _codes_of(self, function: types.FunctionType) -> tuple[types.CodeType, ...]:
        """The code objects of a function whose reads count."""
        codes = nested_codes(function.__code__)
        if self._ran is None:
            return codes
        if len(codes) == 1:
            return codes if codes[0] in self._ran else ()
        return tuple(code for code in codes if code in self._ran)

    def _has_run(self, function: Any) -> bool:
        """True when some code of a function of a class counts, and for a callable object of another kind."""
        return self._ran is None or not _is_a(function, types.FunctionType) or len(self._codes_of(function)) > 0

    def _hold_lists_of_layer(self, cls: type, namespace: Mapping[str, Any], place: str) -> None:
        """Hold each list of plain values that the Python code of a library reads in a layer of it, such as output_size of
        a pooling layer.  The reader is the code object, so the list counts only for a forward that ran the code.  Any
        other value there is state of the library.  Linear in the names of the layer."""
        names = sorted(name for name in namespace.keys() - _MODULE_FIELDS if type(namespace[name]) is list)
        readers = {} if not names else _find_readers_in_library(cls) if _is_library(cls) else _find_readers_in_bases(cls)
        for name in names:
            if name in readers and self.door.lists_of(namespace[name]) is not None:
                for code in readers[name]:
                    self._follow(namespace[name], code, f"{place}.{name}")

    def _follow_library_reads(self, cls: type, base: type) -> None:
        """Follow each value of a class of the program that the Python code of its metaclass reads, when that is one of a
        library, such as the members of an enum.  Linear in the names of the class."""
        readers = _find_readers_in_library(cls) if _is_library(cls) else _find_readers_in_bases(cls)
        for name in sorted(readers.keys() & vars(base).keys()):
            for code in () if is_constant(vars(base)[name]) else readers[name]:
                self._follow(vars(base)[name], code, f"{base.__qualname__}.{name}")

    def _follow_called(self, function: Any, reader: Read | types.CodeType, place: str) -> None:
        """Follow a function that code of C calls with no event, such as the accessor of a property.  A function of C
        that the table does not hold for each argument, or that reads a state of the process, has no watch."""
        # The door takes each object around the inner function before the look at them.
        self._follow(function, reader, place)
        inner = _unwrap_call(function, None)[0]
        kind = _kind_of_call(inner)
        is_known = kind is CallKind.KEYED or (kind in _KINDS_OF_READS and kind is not CallKind.TEMPLATE)
        if not is_known or _reads_a_state(inner):
            self.unwatched.append(UnwatchedState(reader, f"{place}, a function of C that can read another state"))

    def _look_at_holders(self) -> bool:
        """Take each name of the walked code that a namespace binds and that the walk did not follow yet for go_on, and
        return True when there was one.  A namespace that an earlier round looked at gives more only for a new name, so a
        chain of objects costs one look at each, and a new name costs one lookup in each namespace."""
        looked, new, had_each = self._looked, self.names - self._looked_for, self._looked_for_each
        self._looked, self._looked_for = len(self.holders), frozenset(self.names)
        self._looked_for_each = has_each = (self.has_whole_read, self.reads_namespaces)
        for place in range(looked if not new and has_each == had_each else 0, len(self.holders)):
            namespace, name_of_holder, skipped, followed, lazy, is_module = self.holders[place]
            is_told = is_module or lazy is not None
            asks_each = has_each[0 if is_told else 1]
            is_known = place < looked and (not asks_each or had_each[0 if is_told else 1])
            if is_known and namespace.keys().isdisjoint(new):
                continue
            names = namespace.keys() & new if is_known else (
                list(namespace) if asks_each else namespace.keys() & self.names)
            wanted = [(name, read) for name in names if name not in skipped
                      for read in self._reads_of_name(name, is_told) if (name, read) not in followed]
            if not wanted:
                continue
            if lazy is not None:
                self._pin_object(lazy, namespace, name_of_holder)
            if len(wanted) > 1:
                # A read is its kind and its name, so the order is the one of the names and then of the kinds.
                wanted.sort()
            followed.update(wanted)
            self._wanted.extend((namespace, name_of_holder, name, read) for name, read in wanted)
        return len(self._wanted) > 0

    def _follow_library_state(self) -> bool:
        """Follow each value with a state that the walked code can read from a module or a class of a library, and return
        True when there was one.

        A library holds dicts, lists and objects that a program can change, such as the options of
        torch.set_printoptions, the level of logging.root or Normal.arg_constraints.  The watch of the module sees only
        that the name gets another value (hold_library_names).  So the walk takes such a value like one of the program:
        it watches the value, or it keeps it as unwatched, and then a forward that reads the name gets no plan.

        The code of a library reads such a value too, such as the table of the classes in torch.utils._pytree.  Only the
        code that an earlier forward ran counts there (state_readers), and it is the reader itself.

        A function of a library and an object that code can call are no state here, because the trace judges the calls.
        A program can keep a value on one, so its attributes count.  Linear in the names of the code for each module and
        each class.
        """
        # Only a new name, a new module, a new class or new code of a library gives more.
        wanted = (len(self.names), len(self.libraries), len(self.types), len(self._state_readers))
        if wanted == self._looked_for_state:
            return False
        self._looked_for_state = wanted
        holders = [*self.libraries.values(), *self.types.values()]
        for holder, names in _read_namespaces(self.names, holders, self._are_libraries, self._hear_namespace):
            known = self._looked_in_library.setdefault(id(holder), set())
            for name in sorted(names - known):
                value, place = _value_in(holder, name), f"{_name_of_namespace(holder)}.{name}"
                if _is_library_state(value, self.door.class_of):
                    self._follow(value, Read(ReadKind.ATTRIBUTE, name), place)
                elif _is_a(value, types.FunctionType):
                    self._hold_lazily(value, self.door.dict_of_function(value), place)
                elif not _is_a(value, _NAMESPACES):
                    self._hold_lazily(value, self._glance(value, place)[1], place)
            known |= names
        if self._state_readers:
            self._hear(sys.modules)
            self.imported.update(key for code, namespace in self._state_readers.items() for name in _names_of(code).imports
                                 for key in _module_names(name, namespace))
            for value, code, place in _states_read_by(self._state_readers, holders, self._are_libraries, self.door):
                self._follow(value, code, place)
        return True

    def _reads_of_name(self, name: str, is_told: bool) -> list[Read]:
        """The reads of the walked code that can give a name of a namespace.  A computed key gives each name of the
        program, and no name of the interpreter, which has two underscores at its start.

        Code of a library that reads a whole namespace, such as copy.copy(), gets an
        object of the program.  is_told is True for a namespace of a module of the
        tree, of a function or of a tensor, which it does not get.
        """
        reads = [Read(ReadKind.ATTRIBUTE, name)] if name in self.names else []
        if (self.has_whole_read if is_told else self.reads_namespaces) and not name.startswith("__"):
            reads.append(_NAMESPACE_READ)
        return reads

    def _hold(self, value: Any, namespace: Mapping[str, Any], place: str, is_lazy: bool = False,
              skipped: frozenset[str] = frozenset()) -> None:
        """Read the names of the walked code in the namespace of a value, without the skipped ones."""
        if id(value) not in self._held:
            self._held.add(id(value))
            self.holders.append(_Holder(namespace, place, skipped, set(), value if is_lazy else None))

    def _glance(self, value: Any, place: str) -> tuple[type, dict[str, Any] | None]:
        """Give the class and the __dict__ of an object of which the walk reads some names alone, and hold it (_Door.take)."""
        if id(value) not in self.door.objects:
            self.glanced.add(id(value))
        cls, _, namespace = self.door.take(value, place)
        return cls, namespace

    def _hold_lazily(self, value: Any, namespace: dict[str, Any] | None, place: str) -> None:
        """Read the names of the walked code in the __dict__ of a tensor or of a function, and watch each write of it only
        when they give one.  Most of them have no attribute of a program."""
        if namespace:
            self._hold(value, namespace, place, is_lazy=True)

    def _pin_object(self, value: Any, namespace: dict[str, Any], place: str) -> None:
        """Watch each write into the __dict__ of a value that the door took."""
        self._watch(namespace, f"{place}.__dict__")
        self.glanced.discard(id(value))
        if _is_a(value, types.FunctionType):
            self.read_functions[id(value)] = None

    def _watch(self, owner: dict[str, Any], place: str) -> None:
        """Watch each write of a dict.  The caller reads it after this."""
        self.dicts.setdefault(id(owner), self._hear(owner))
        self.places.setdefault(id(owner), place)

    def _hold_order(self, table: collections.OrderedDict[Any, Any], reader: Read | types.CodeType, place: str) -> None:
        """Hold the keys of an OrderedDict in their order (HeldList).  A table with one key has one order, and each new
        key gives an event.  Linear in the keys."""
        keys = self.door.items_of(table)
        if len(keys) < 2:
            return
        if all(map(_hashes_in_c, keys)):
            self.lists.setdefault(id(table), HeldList(((table, keys),), place, set())).readers.add(reader)
        else:
            self.unwatched.append(UnwatchedState(reader, f"{place}, an OrderedDict with a key whose hash or compare is "
                                                         f"code of Python"))

    def _hold_slots(self, value: Any, cls: type, slots: tuple[types.MemberDescriptorType, ...],
                    reader: Read | types.CodeType, place: str) -> None:
        """Hold what each slot of an object holds, and read the names of the walked code in the slots.  cls is the class of
        the object, which the door took.  Linear in the slots."""
        if id(value) not in self.slots:
            held = HeldSlots(value, self.door.slots_of(value, slots), place, set())
            self.slots[id(value)] = held
            self.holders.append(_Holder(held.contents(), place, frozenset(), set(), None))
        held = self.slots[id(value)]
        held.readers.add(reader)
        self._follow_reads_in_library(cls, held.contents(), reader, place)

    def _follow_reads_in_library(self, cls: type, namespace: Mapping[str, Any], reader: Read | types.CodeType,
                                 place: str) -> None:
        """Follow what the methods of the library classes of an object read in it, for the read that reaches the object.
        The methods are no readers of their own, because other code of the library reads the same names, such as
        enum.property for the value of a member.  Linear in the names that they read."""
        for name in self._names_for(cls):
            if name in namespace and id(type(namespace[name])) not in _PLAIN_CONSTANTS:
                self._follow(namespace[name], reader, f"{place}.{name}")

    def _names_for(self, cls: type) -> tuple[str, ...]:
        """The names that the methods of the library classes of a class read (_names_in_library), in their order, with one
        question for each class."""
        if id(cls) not in self._read_in_library:
            self._read_in_library[id(cls)] = tuple(sorted(_names_in_library(cls)))
        return self._read_in_library[id(cls)]

    def _follow(self, value: Any, reader: Read | types.CodeType, place: str) -> None:
        """Follow a value that code reads: watch its state and walk its code, or keep it as unwatched."""
        if id(type(value)) in _PLAIN_CONSTANTS or id(value) in self._tree or (id(value), reader) in self._seen:
            return
        self._seen[id(value), reader] = value
        self.steps += 1
        self._values += 1
        if type(value) is types.FunctionType:
            # Most values are functions.
            self._pending.append(value)
            self._annotated.append((value, place))
            return
        # Each step below goes by the class of this one read, and the state holds it (_Door).
        cls, (slots, is_code, has_dict, _, _, fields), namespace = self.door.take(value, place)
        if self.glanced:
            self.glanced.discard(id(value))
        if fields:
            self.compared.update(((id(value), field.__name__), None) for field in fields)
        if slots:
            self._hold_slots(value, cls, slots, reader, place)
        is_code = is_code or value is sys.modules
        if is_code and issubclass(cls, _WRAPPERS) and namespace is not None:
            self._pin_object(value, namespace, place)
            self._hold(value, namespace, place)
        if is_code and self._follow_code(value, cls, namespace, reader, place):
            return
        self._add_class(cls, reader)
        if namespace is None and has_dict:
            self.unwatched.append(UnwatchedState(reader, f"{place}, a value of the type {cls.__qualname__} with an own __dict__"))
        if namespace is not None:
            self._pin_object(value, namespace, place)
            self._hold(value, namespace, place)
            # The walk takes no code of a library, but a method of a library class reads the object of the program.
            # A log changes no result, so the filters of a handler do not count.
            if not issubclass(cls, logging.Filterer):
                self._follow_reads_in_library(cls, namespace, reader, place)
            if issubclass(cls, types.SimpleNamespace):
                self.has_space = True
        if issubclass(cls, (tuple, frozenset)):
            # An item can be a member of an enum, which has a __dict__.
            for item in (tuple if issubclass(cls, tuple) else frozenset).__iter__(value):
                self._follow(item, reader, f"an item of {place}")
        elif is_constant(value):
            return
        elif cls is types.MappingProxyType:
            # No function of Python gives the mapping of a proxy, and nothing gives it another one.
            for mapping in gc.get_referents(value):
                self._follow(mapping, reader, place)
        elif issubclass(cls, dict):
            self._watch(value, place)
            if issubclass(cls, collections.OrderedDict):
                self._hold_order(value, reader, place)
            factory = self.door.field(value, "default_factory") if issubclass(cls, collections.defaultdict) else None
            if factory is not None:
                self._follow_called(factory, reader, f"the function of {place}")
            for key, item in list(dict.items(value)):
                if id(type(item)) in _PLAIN_CONSTANTS:
                    continue
                shown = repr(key) if id(type(key)) in _PLAIN_CONSTANTS else f"a key of the type {type(key).__qualname__}"
                self._follow(item, reader, f"{place}[{shown}]")
        elif cls is list and (id(value) in self.lists or (parts := self.door.lists_of(value)) is not None):
            # No watcher sees a write into a list, so each replay compares the items.
            if id(value) not in self.lists:
                self.lists[id(value)] = HeldList(parts, place, set())
            self.lists[id(value)].readers.add(reader)
        elif cls is set and _is_fixed_set(items := self.door.items_of(value)):
            self.lists.setdefault(id(value), HeldList(((value, items),), place, set())).readers.add(reader)
            for item in items:
                self._follow(item, reader, f"an item of {place}")
        elif not _has_known_state(cls, len(slots)):
            self.unwatched.append(UnwatchedState(reader, f"{place}, a value of the type {cls.__qualname__}"))

    def _follow_code(self, value: Any, cls: type, held: dict[str, Any] | None, reader: Read | types.CodeType,
                     place: str) -> bool:
        """Follow a value that is code, a namespace of code or state of torch, and return True when it is one.  cls and held
        are the class and the __dict__ of the value, as the door gave them (_Door.take)."""
        if cls is logging.Logger:
            self._follow_logger(value, cls, held, reader, place)
        elif issubclass(cls, torch.nn.Module):
            # The pins hold the parameters, the training flag and the hooks of
            # the modules of the tree only.
            self.unwatched.append(UnwatchedState(reader, f"{place}, a module outside of the tree of the model"))
        elif issubclass(cls, torch.Tensor):
            # The prepare binds the storage of a tensor, or it refuses the
            # region.  A forward can also compare an argument with the tensor
            # by "is", which runs no op.
            self.tensors.setdefault(id(value), (place, value))
            self._hold_lazily(value, held, place)
        elif value is sys.modules:
            self.unwatched.append(UnwatchedState(reader, f"{place}, which is sys.modules"))
        elif issubclass(cls, _NAMESPACES) and _is_library(self._hear_namespace(value)):
            self.libraries[id(value)] = value
        elif issubclass(cls, types.ModuleType):
            # A module can get a class with properties of its own.
            namespace = self._hear(_dict_of_module(value))
            self._hold(value, namespace, place)
            if "__getattr__" in namespace:
                self._follow_called(namespace["__getattr__"], reader, f"{place}.__getattr__")
            self.namespaces.add(id(namespace))
            self.globals.setdefault(id(namespace), (namespace, set()))
        elif issubclass(cls, type):
            self._add_class(cls, reader)
            self._add_class(value, reader)
            self._annotated.append((value, place))
        elif issubclass(cls, types.MethodType):
            self._follow(self.door.field(value, "__func__"), reader, place)
            self._follow(self.door.field(value, "__self__"), reader, place)
        elif issubclass(cls, functools.partial):
            texts = [part for part in self.door.field(value, "args") if type(part) is str]
            self._add_getter(reader, frozenset(map(_read_of, texts)))
            for name in ("func", "args", "keywords"):
                self._follow(self.door.field(value, name), reader, place)
        elif issubclass(cls, functools._lru_cache_wrapper):
            self._follow((held or {}).get("__wrapped__"), reader, place)
            self.memos.setdefault(id(value), HeldMemo(value, place, _counts_of(value)))
        elif _is_hidden_read(value):
            self.unwatched.append(UnwatchedState(reader, f"{place}, a function that reads a tensor on the host, a fact "
                                                         f"of it or its identity"))
        elif issubclass(cls, (types.BuiltinFunctionType, types.MethodWrapperType)):
            self._follow_bound(value, reader, place)
        elif issubclass(cls, (property, functools.cached_property)):
            accessors = (((held or {}).get("func"),) if issubclass(cls, functools.cached_property)
                         else [self.door.field(value, name) for name in ("fget", "fset", "fdel")])
            for accessor in accessors:
                if accessor is not None:
                    self._follow_called(accessor, reader, place)
        elif issubclass(cls, (staticmethod, classmethod)):
            self._follow(self.door.field(value, "__func__"), reader, place)
        elif issubclass(cls, _ANNOTATION_KINDS):
            for part in (typing.get_origin(value), *typing.get_args(value)):
                self._follow(part, reader, f"a part of {place}")
        else:
            if _is_reader(value):
                self.readers.add(reader)
            if issubclass(cls, (operator.attrgetter, operator.methodcaller)):
                self._add_getter(reader, frozenset(map(_read_of, _names_of_getter(value))))
            if issubclass(cls, (operator.methodcaller, operator.itemgetter)):
                # It gives the arguments that it holds to a method.
                given = _parts_of_caller(value)[1] if issubclass(cls, operator.methodcaller) else value.__reduce__()[1]
                self._follow(given, reader, f"the arguments of {place}")
            if issubclass(cls, logging.Logger):
                self._follow_logger(value, cls, held, reader, place)
            # A descriptor of C belongs to a class of C, which no program can write, and the judge of the calls takes the
            # function of each call.
            return issubclass(cls, (logging.Logger, *_DESCRIPTORS, *_FIXED_OBJECTS))
        return True

    def _follow_logger(self, logger: logging.Logger, cls: type, namespace: dict[str, Any] | None,
                       reader: Read | types.CodeType, place: str) -> None:
        """Follow each value that the program keeps on a logger, and watch the fields that decide its level.  Its class cls
        can be one of the program.  namespace is its __dict__, or None when its class gives another one than CPython.

        A logger with no level has the one of its parent, and the manager can turn off each level.  The logger keeps an
        answer in a cache, so the code of a forward does not show these reads.  Linear in the parents.
        """
        if namespace is None:
            self.unwatched.append(UnwatchedState(reader, f"{place}, a logger with an own __dict__"))
            return
        self.loggers.setdefault(id(logger), (place, namespace))
        self._hold(logger, namespace, place, is_lazy=True, skipped=_LOGGER_FIELDS)
        holder: Any = logger
        # The parents of a parent are the same for each logger below it.
        while holder is not None:
            kind, fields = self._glance(holder, f"a parent of {place}")
            if fields is None or id(fields) in self._leveled:
                break
            self._leveled.add(id(fields))
            names = fields.keys() & self._names_for(kind)
            self.globals.setdefault(id(fields), (fields, set()))[1].update(names)
            holder = fields.get("parent")
        manager = None if id(cls) in self._leveled else _find_in_class(cls, "manager")
        self._leveled.add(id(cls))
        if _is_a(manager, logging.Manager):
            fields = self._glance(manager, f"the manager of {place}")[1] or vars(manager)
            self.globals.setdefault(id(fields), (self._hear(fields), set()))[1].add("_disable")

    def _follow_bound(self, function: Any, reader: Read | types.CodeType, place: str) -> None:
        """Follow the object that a stored function of C is bound to, such as the dict of vars(config).get, and keep the
        names that the function reads."""
        kind = kind_of(_entry_of(function))
        if kind is CallKind.WHOLE:
            # No recorder hears a getattr that the program keeps itself, so it can read each name.
            self._add_getter(reader, frozenset({_NAMESPACE_READ}))
        elif kind is CallKind.FIELD:
            self._add_getter(reader, frozenset({_read_of(function.__self__.__name__)}))
        owner = self.door.field(function, "__self__")
        if _is_bound(function) and not _is_a(owner, _DESCRIPTORS):
            self._follow(owner, reader, f"the object of {place}")

    def _look_at_annotations(self) -> bool:
        """Follow the annotations of each function and of each class that the walk reached since the last look, when the
        walked code or a forward before asked for some, and return True when there was one."""
        if "__annotations__" not in self.names or not self._annotated:
            return False
        annotated, self._annotated = self._annotated, []
        for value, place in annotated:
            if (annotations := self.door.annotations_of(value)) is not None:
                self._follow(annotations, _ANNOTATIONS_READ, f"the annotations of {place}")
        return True

    def _add_getter(self, reader: Read | types.CodeType, reads: frozenset[Read]) -> None:
        """Keep what an object of C reads.  No code holds these names, and the walk follows an object by the names that
        something reads."""
        self.names.update(read.name for read in reads if read.kind is ReadKind.ATTRIBUTE)
        self._note_whole_read(reads)
        self.getters.append((reader, reads))

    def _note_whole_read(self, reads: Iterable[Read]) -> None:
        """Keep that code of the program reads a whole namespace, when one of its reads does."""
        self.has_whole_read = self.has_whole_read or _NAMESPACE_READ in reads
        self.reads_namespaces = self.reads_namespaces or self.has_whole_read

    def _walk_codes(self, function: types.FunctionType) -> None:
        """Walk the code of a function that counts and that the walk did not take before: its names and its imports."""
        key = id(function)
        known, codes = self._counted.get(key), self._codes_of(function)
        self._counted[key] = codes
        if known:
            codes = tuple(code for code in codes if code not in known)
        if not codes:
            return
        self.steps += _STEPS_OF_CODE * len(codes)
        self.codes.update(codes)
        owner = function.__globals__
        self.globals.setdefault(id(owner), (owner, set()))[1].update(*(_names_of(code).globals for code in codes))
        if is_library_code(function.__code__):
            return
        reads = sorted(frozenset().union(*map(reads_of, codes)), key=lambda read: (read.kind.value, read.name))
        self.names.update(read.name for read in reads if read.kind is ReadKind.ATTRIBUTE)
        self.computes_names = self.computes_names or _COMPUTED_READ in reads
        self._note_whole_read(reads)
        for read in reads:
            if read.kind is ReadKind.GLOBAL and read.name in owner:
                self._follow(owner[read.name], read, f"the global {read.name}")
        if _NAMESPACE_READ in reads and Read(ReadKind.GLOBAL, "globals") in reads:
            self._follow_whole_globals(owner)
        self._follow_imports([read for read in reads if read.kind is ReadKind.IMPORT], owner)

    def _walk_function(self, pending: Any) -> None:
        """Walk a function and each function that it wraps: its code, its closure and its defaults.  A function that the
        walk took before gives its new code alone, and none to a walk of all code."""
        function = pending
        if id(function) in self.functions:
            if self._ran is not None:
                self._walk_codes(function)
            return
        while _is_a(function, types.FunctionType) and id(function) not in self.functions:
            self.functions[id(function)] = function
            self.steps += 1
            self._hear(function.__globals__)
            self._walk_codes(function)
            is_library = is_library_code(function.__code__)
            if not is_library:
                if function.__kwdefaults__:
                    # The function watcher sees another dict, and no change in this one.
                    self._watch(function.__kwdefaults__, f"the keyword defaults of {function.__qualname__}")
                for value in (*(function.__defaults__ or ()), *(function.__kwdefaults__ or {}).values()):
                    self._follow(value, function.__code__, f"a default of {function.__qualname__}")
            namespace = self.door.dict_of_function(function)
            if namespace and not _is_vessel_file(function.__code__.co_filename):
                # A program can keep a value on a function of a library too.  The module of a function does not tell whose
                # it is: a wrapper of torch.no_grad has the module of what it wraps, and a partial has the one of functools.
                self._hold_lazily(function, namespace, function.__qualname__)
            if function.__closure__ is not None:
                self._follow_cells(function, is_library)
            function = namespace.get("__wrapped__")

    def _follow_whole_globals(self, owner: dict[str, Any]) -> None:
        """Watch each write of the globals of a function that reads globals() by a computed key, and follow each one."""
        self._watch(owner, f"the globals of {owner.get('__name__')}")
        for name in [name for name in owner if not name.startswith("__")]:
            self._follow(owner[name], _NAMESPACE_READ, f"the global {name}")

    def _follow_imports(self, reads: list[Read], namespace: dict[str, Any]) -> None:
        """Follow each module that the code of a function imports."""
        for read in reads:
            self._hear(sys.modules)
            self.imported.update(_module_names(read.name, namespace))
            modules = _imported_modules(read.name, namespace)
            if not modules:
                self.unwatched.append(UnwatchedState(
                    Read(ReadKind.LOAD, read.name), f"the module {read.name}, which no import loaded yet"))
            for module in modules:
                # A program can put any object into sys.modules, also one with no name.
                self._follow(module, read, read.name)

    def _follow_cells(self, function: Any, is_library: bool) -> None:
        """Follow the content of each closure cell.  A wrapper of a library, such as the one of torch.no_grad, holds
        the function or the object that it calls, and its other state is state of the library.  A function of
        functools.singledispatch also holds the table of its functions, which a register() writes.  The code of a
        library is the reader itself, because no read of the program names its cell."""
        has_table = function.__code__.co_filename == functools.singledispatch.__code__.co_filename
        for name, cell in zip(function.__code__.co_freevars, function.__closure__ or (), strict=True):
            place = f"the closure cell {name!r} of {function.__qualname__}"
            read = Read(ReadKind.CELL, name)
            content = self.door.content_of(cell)
            if content is _ABSENT:
                # An empty cell can take a value after the prepare.
                self.unwatched.append(UnwatchedState(read, f"{place}, which is empty"))
                continue
            if not is_library:
                self.cells.append((name, cell, content))
            cls = self.door.class_of(content)
            is_called = issubclass(cls, types.FunctionType) or (
                callable(content) and not issubclass(cls, type) and not _is_vessel_file(function.__code__.co_filename)
                and (_is_bound(content) or issubclass(cls, _CALLERS) or not _is_library(cls)))
            if not is_library or is_called or (has_table and cls is dict):
                self._follow(content, function.__code__ if is_library else read, place)


def _with_bytes_of(tensors: Iterable[Any], others: Iterable[torch.Tensor]) -> list[torch.Tensor]:
    """Each tensor of the first ones whose storage has the address of a storage of the others.  Linear in both."""

    def address_of(tensor: Any) -> int:
        """The address of the first byte of the storage of a tensor, or 0 for an object with none."""
        try:
            return _STORAGE_OF_CLASS(tensor).data_ptr() if _is_a(tensor, torch.Tensor) else 0
        except (RuntimeError, NotImplementedError):
            return 0

    with torch._C.DisableTorchFunction():
        addresses = set(map(address_of, others)) - {0}
        return [tensor for tensor in tensors if address_of(tensor) in addresses]


def library_code_of(trace: ForwardTrace) -> dict[types.CodeType, dict[str, Any]]:
    """The code of a library that a traced forward ran, each with its globals.  Linear in the code that ran."""
    return {code: space for code, space in trace.namespaces.items()
            if is_library_code(code) and not _is_vessel_file(code.co_filename)}


def _find_readers(readers: dict[types.CodeType, dict[str, Any]], holders: tuple[Any, ...], watched: AbstractSet[int],
                  door: _Door | None = None) -> dict[types.CodeType, dict[str, Any]]:
    """The code among some readers that can read a state of a library, each with its globals (_states_read_by).

    Args:
        readers: The code of a library, each with its globals
        holders: The classes and the modules that the walk reached
        watched: The ids of the dicts that the pins watch, whose states do not count
        door: The door of the walk, or None for a look with no walk
    """
    return {state.code: readers[state.code] for state in _states_read_by(readers, holders, {}, door)
            if id(state.value) not in watched}


def touches(events: list[LogEvent], state: tuple[tuple[Any, ...], ...]) -> bool:
    """True when an event of a log (StateLog) changed what a watch of a state sees (ReplayPins.pinned_state).  A name of a
    globals dict that the state does not name does not count.  Linear in the state."""
    if not events:
        return False
    dicts, globals_, classes, functions = state[:4]
    whole = {*map(id, dicts), *map(id, classes), *map(id, functions)}
    written = {id(holder) for holder, *_ in events}
    # The __dict__ of a logger can stand there two times.
    names = [(id(owner), found) for owner, found in globals_ if id(owner) in written]
    return any(id(holder) in whole or any(id(holder) == owner and (type(key) is not str or key in found) for owner, found in names)
               for holder, key, *_ in events)


# A builtin function with no argument and its value before the forward.  Each replay calls it and compares the value.
type Probe = tuple[types.BuiltinFunctionType, Any]


def _probe_of(ask: Callable[[], Any]) -> Probe | None:
    """The probe of a fact that has no event.  None for a function of Python, such as one that the program put in the
    place of a builtin one: a replay calls a probe where no Python code may run, so the module refuses it (is_probe)."""
    return (ask, ask()) if type(ask) is types.BuiltinFunctionType else None


class ReplayPins:
    """The Python state of a module that a replay skips, as it was at the prepare of its plan.

    A replay runs no Python of the module, so each Python state that changes
    the ops of its forward is pinned here and checked at each call:

    - owners: each entry of _parameters, _buffers and _modules of each module
      of the tree, with its object.  A replaced parameter, buffer or
      submodule, by setattr or by a direct write of the dict, fails the
      identity check.
    - training: the training flag of each module, which dropout and batch
      norm read.
    - hooks: the forward hooks and pre-hooks of each submodule, and the global
      ones.  A hook runs Python that a replay skips, so the pins hold only the
      scope hooks of the session, which only label the record.  The hooks of
      the root run around the wrap in Module.__call__, so they are no pin.

    The replay module watches the dicts that hold this state (dicts): the
    __dict__ of each module, which holds its training flag, its _parameters,
    _buffers and _modules, the hook dicts of each submodule, the global hook
    dicts, and each dict and each __dict__ of an object that the walk reached
    (_PinWalk), such as the config object of a model.  It also watches each
    globals dict and each __dict__ of a module of Python for the names that
    the walked code reads (globals: each dict with its names), each walked
    class (types), and each walked function for a change of its code or its
    defaults (functions).  So a changed number of a config object, a rebound
    global, a changed class attribute or new defaults make the plan stale.  A
    write of another global, such as the loop variable of a script, leaves the
    plan live.  A write to any watched state of the plan makes it stale, so a
    call reads one flag for them.
    Four changes fire no watcher: a new content of a closure cell, a new
    class or a new __dict__ of an object, a new __dict__ of a function, and a
    new field of an object of C, such as a functools.partial (_WRITTEN_FIELDS).
    So a call also compares the content of each cell (cells), the class and the
    __dict__ of each object and of each module of the tree (objects), and each
    of these fields (fields), one load and one compare for each.
    refusal_of() names what a traced forward did that a replay cannot keep,
    and the wrap refuses the module.  refusal() stays the oracle of the tests.
    The C entries check the rest: the storage and the layout of each tensor,
    grad mode, inference mode, the default element type and autocast.  Linear
    in the modules of the tree and in the values, the functions and the
    classes of the walk.

    The walk of a model with much code takes more than one call of the program, and a
    try that gives no plan tells it what more to read.  So the pins can go on with
    their walk (go_on), and walked_state gives what must stay the same up to then.
    The pins have no field of the walk before they are ready for a trace (is_ready).
    """

    __slots__ = ("is_ready", "steps", "session_hooks", "_walk", "_tree_state", "function_dicts", "fields", "glanced",
                 "annotations", "owners", "sizes", "modules", "places", "training", "hooks", "bound", "dicts", "names", "globals",
                 "types", "functions", "codes", "unwatched", "bindings", "cells", "objects", "computes_names", "known",
                 "spaces", "module_spaces", "attribute_dicts", "asked_attributes", "held_tensors", "unbound", "asked_tensors",
                 "readers", "getters", "held_slots", "slots", "state_readers",
                 "held_memos", "memos", "held_lists", "tree_tables", "lists", "has_space", "token", "probes", "read_names", "names_of",
                 "has_library_read", "ran", "listen",
                 "libraries", "plan", "form", "build", "loose")

    def __init__(self, model: nn.Module, session_hooks: frozenset[int], told: Told = Told(),
                 constants: tuple[Any, ...] = (), listen: Callable[[Any], None] | None = None, most: int | None = None) -> None:
        """Pin the state of model, with the ids of the scope hooks that the session owns, what its earlier forwards told
        (Told), and the constants of the form of the call (CallForm).  listen gets each dict and each class before the
        read of it (StateLog), or it is None for pins that no plan uses.  The walk takes about most steps, or all with
        None (is_ready)."""
        # The door of StateLog, for what the pins read after the walk (_hold_items).
        self.listen = listen
        self.session_hooks = session_hooks
        door = _Door(listen)
        # The plan of the replay module that a prepare built with these pins, or
        # None before it.
        self.plan: Any = None
        # The form of the result of that prepare, and the function that builds the
        # result from the tensors of a replay.  Both are None before it, and the
        # function is None for a result that is one tensor alone.
        self.form: ResultForm | None = None
        self.build: Callable[[Any], Any] | None = None
        # The lists, the dicts and the objects with no tensor that the forward of the
        # prepare gave.  They live up to the first follow, whose forward must give others:
        # an object that both give was there before the call, such as one of a library.
        self.loose: tuple[Any, ...] = ()
        self.owners: list[tuple[dict, str, Any]] = []
        # The count of the entries of each owner dict, so an added entry, such
        # as a layer appended to a Sequential, fails the check too.
        self.sizes: list[tuple[dict, int]] = []
        self.modules: list[nn.Module] = []
        self.hooks: list[tuple[dict, frozenset[int]]] = []
        # The parameters and the buffers, each tensor one time, in the order
        # of the walk.  A parameter that two modules share is one tensor.
        self.bound: list[torch.Tensor] = []
        seen: set[int] = set()
        watched: dict[int, dict] = {}
        # The name of each watched dict beside the ones of the tree, for the error of a forward that writes one (owner_name).
        self.names: dict[int, str] = {}
        # The place of each module, by its id.
        self.places: dict[int, str] = {}
        places, hear, owners = self.places, door.hear, self.owners
        # One pass gives the modules and their places, so another thread that writes the tree meanwhile gives no module
        # without a place.
        for prefix, module in model.named_modules():
            # The walk of the tree reads the children of a module after this step.
            path = places[id(module)] = prefix or type(module).__name__
            door.take(module, path)
            self.modules.append(module)
            tables = parameters, buffers, children = module._parameters, module._buffers, module._modules
            for owner in (module.__dict__, *tables):
                watched.setdefault(id(owner), hear(owner))
            for owner in tables:
                self.sizes.append((owner, len(owner)))
            for owner in (parameters, buffers):
                for name, tensor in owner.items():
                    owners.append((owner, name, tensor))
                    if tensor is not None and id(tensor) not in seen:
                        seen.add(id(tensor))
                        self.bound.append(tensor)
            for name, child in children.items():
                owners.append((children, name, child))
            for hooks in (module._forward_hooks, module._forward_pre_hooks):
                hear(hooks)
                if module is not model:
                    self.hooks.append((hooks, frozenset(hooks.keys() & session_hooks)))
        self.training = tuple(module.training for module in self.modules)
        globals_ = door.hear_namespace(torch.nn.modules.module)
        for hooks, _ in self.hooks:
            watched.setdefault(id(hooks), hooks)
        for field in ("_global_forward_hooks", "_global_forward_pre_hooks", "_global_forward_hooks_always_called",
                      "_global_backward_hooks", "_global_backward_pre_hooks"):
            hooks = getattr(globals_, field)
            watched.setdefault(id(hooks), door.hear(hooks))
            self.names.setdefault(id(hooks), f"torch.nn.modules.module.{field}")
        # The dicts of the tree.  The children and the tensors of a module that an earlier version of PyTorch wrote into a
        # file are OrderedDicts, and each forward can walk them.
        self._tree_state = watched
        self.tree_tables: tuple[HeldList, ...] = tuple(
            HeldList(((owner, door.items_of(owner)),), "the children or the tensors of a module", set())
            for owner, size in self.sizes if size > 1 and _is_a(owner, collections.OrderedDict))
        # The steps of the walk in this call.
        self.steps = 0
        of_tree = door.mark()
        try:
            self._walk = _PinWalk(self.modules, places, told, constants, door)
            self._take_steps(told, most)
        except LargeWalkError:
            # The first forward of such a model tells its code to the next walk.
            told = told._replace(codes=frozenset())
            self._walk = _PinWalk(self.modules, places, told, constants, door.go_back(of_tree))
            self._take_steps(told, most)

    def _take_steps(self, told: Told, most: int | None) -> None:
        """Walk on for about most steps, and take what the walk found when it is at its end and this call has the time for a
        trace too (is_ready)."""
        self.has_library_read = told.reads_namespaces
        # The code that the walk took, or None when it took all code.
        self.ran = told.codes
        walk, before = self._walk, self._walk.steps
        is_at_end = walk.go_on(most)
        while is_at_end and (readers := self._find_late_readers(told)):
            told = told._replace(state_readers={**told.state_readers, **readers})
            walk.extend(told)
            is_at_end = walk.go_on(None if most is None else before + most - walk.steps)
        self.state_readers = told.state_readers
        self.steps = walk.steps - before
        self.is_ready = is_at_end and (most is None or self.steps <= STEPS_BESIDE_TRACE)
        if self.is_ready:
            self._take(self._walk, dict(self._tree_state))

    def _find_late_readers(self, told: Told) -> dict[types.CodeType, dict[str, Any]]:
        """The code of a library that an earlier forward ran, and that can read a state behind a class which the walk found
        since then, each with its globals.  Without this, the next forward would find it, and that try would give no plan."""
        walk = self._walk
        readers = {code: space for code, space in told.library_code.items() if code not in told.state_readers}
        return {} if not readers else _find_readers(
            readers, (*walk.types.values(), *walk.libraries.values()), {*self._tree_state, *walk.dicts}, walk.door)

    def go_on(self, told: Told, listen: Callable[[Any], None], most: int | None) -> None:
        """Go on with the walk of an earlier call, when nothing wrote what it read (walked_state), with what more the
        forwards told.  listen is the door of the log of this try, which hears all that the walk read before too.  A walk of
        all code with too many steps raises LargeWalkError."""
        if told.codes is None:
            told = told._replace(codes=self.ran)
        self.listen = self._walk.door.listen = listen
        self._walk.extend(told)
        self._take_steps(told, most)

    def end_walk(self) -> None:
        """Release what only the walk needs, for pins that a plan holds or whose walk nothing goes on with."""
        self._walk = self._tree_state = None

    def walked_state(self) -> tuple[tuple[Any, ...], ...] | None:
        """All that the walk read so far, as a state for the replay module (pinned_state), or None when it read something
        whose later write neither a watcher nor a compare tells (_Door).

        A plan holds the state that a forward reads.  This state also holds what only the walk read: each name of a
        module of a library, each list, each slot and each function with no code that ran.  An event for a name that the
        walk does not read in the globals of the program changes nothing, and so does the import of another module.
        Linear in what the walk reached.
        """
        walk, door = self._walk, self._walk.door
        if door.has_unheld:
            return None
        asked = frozenset(walk.names | {"__getattr__"})
        # The program writes other names of these dicts too.
        named = {key: owner for key, (owner, _) in walk.globals.items()
                 if not (_is_library_name(owner.get("__name__")) or (walk.reads_namespaces and key in walk.namespaces))}
        spaces = {**{key: named[key] for key in walk.namespaces & named.keys()},
                  **{id(fields): fields for _, fields in walk.loggers.values() if id(fields) in named}}
        whole = {key: owner for key, owner in door.dicts.items() if key not in named and owner is not sys.modules}
        references, objects, lists = door.state()
        return (tuple((self._tree_state | walk.dicts | whole).values()),
                (*((owner, frozenset(walk.globals[key][1])) for key, owner in named.items()),
                 *((owner, asked) for owner in spaces.values()), (sys.modules, frozenset(walk.imported))),
                tuple((walk.types | door.classes).values()), tuple((walk.functions | door.functions).values()), references,
                objects, (), lists)

    def _take(self, walk: _PinWalk, watched: dict[int, dict]) -> None:
        """Keep what the walk found: the state to watch beside the watched dicts, and the values before the forward."""
        for key, owner in walk.dicts.items():
            watched.setdefault(key, owner)
            self.names.setdefault(key, walk.places[key])
        if walk.reads_namespaces:
            # A computed key can read a name that a module of the program gets later.
            watched |= {key: walk.globals[key][0] for key in walk.namespaces}
        self.dicts: tuple[dict, ...] = tuple(watched.values())
        self.globals: tuple[tuple[dict, frozenset[str]], ...] = tuple(
            # The interpreter asks a module for __getattr__ when a name is not there.
            (owner, frozenset(names | walk.names | {"__getattr__"} if key in walk.namespaces else names))
            for key, (owner, names) in walk.globals.items())
        # Whether the forward computes a name for getattr, so that its trace
        # needs a recorder, and the names that the walk followed.
        self.computes_names = walk.computes_names
        self.known: frozenset[str] = frozenset(walk.names)
        # The namespaces that the walk reached, each with the names that the pins hold
        # in another way, and whether no pin holds it yet, and the ids of those of
        # modules (learn).
        self.spaces: tuple[tuple[Mapping[str, Any], frozenset[str], bool], ...] = tuple(
            (holder.namespace, holder.skipped, holder.lazy is not None) for holder in walk.holders)
        self.module_spaces = frozenset(walk.namespaces)
        # The modules and the classes of a library whose names the program can
        # read (hold_library_names).
        self.libraries: tuple[Any, ...] = tuple(walk.libraries.values())
        self.types: tuple[type, ...] = tuple(walk.types.values())
        self.readers = frozenset(walk.readers)
        self.getters = tuple(walk.getters)
        # The objects with slots of the walk, and the references of the ones that the forward can read (_hold_items).
        self.held_slots: tuple[HeldSlots, ...] = tuple(walk.slots.values())
        self.slots: tuple[Any, ...] = ()
        self.has_space = walk.has_space
        # The memos and the lists of the walk.  A plan holds the dicts of the memos that
        # the traced forward called, and the lists that it can read (_hold_items).
        self.held_memos: tuple[HeldMemo, ...] = tuple(walk.memos.values())
        self.memos: tuple[dict, ...] = ()
        self.held_lists: tuple[HeldList, ...] = tuple(walk.lists.values())
        self.lists: tuple[tuple[list[Any], tuple[Any, ...]], ...] = ()
        # The cache token of abc before the forward (_probe_of), each fact that a replay
        # asks again (hold_library_names), the names that the traced forward read with no
        # name in its code, and each name of a class or of a function that it can read
        # (_hold_names).
        self.token = _probe_of(abc.get_cache_token)
        self.probes: tuple[Probe, ...] = ()
        self.read_names: frozenset[str] = frozenset()
        self.names_of: tuple[Any, ...] = ()
        # Each walked function: a change of its code, its defaults or its
        # keyword defaults makes the plan stale through the function watch.
        self.functions: tuple[Any, ...] = tuple(walk.functions.values())
        # Each code object that the walk reached, and each value that it found
        # with no watcher (refusal_of).
        self.codes: frozenset[types.CodeType] = frozenset(walk.codes)
        self.unwatched: tuple[UnwatchedState, ...] = tuple(walk.unwatched)
        self.bindings: tuple[Binding, ...] = (
            *(Binding("the global {}", owner, {name: owner.get(name, _ABSENT) for name in sorted(names)}, False)
              for owner, names in self.globals),
            *(Binding(cls.__qualname__ + ".{}", vars(cls), dict(vars(cls)), True) for cls in walk.classes))
        self.cells: tuple[tuple[str, types.CellType, Any], ...] = tuple(walk.cells)
        # Each parameter, each buffer and each tensor that the walk reached is a
        # pinned object too.  A new class can give it __torch_function__, which
        # a replay does not run.  And a forward can compare an argument with it
        # by "is", so the replay module takes no pinned object as an argument.
        names = {id(tensor): name for _, name, tensor in self.owners}
        tensors = {id(tensor): (names[id(tensor)], tensor) for tensor in self.bound} | walk.tensors
        # The tensors that the program holds, for the trace of the forward.
        self.held_tensors = {key: tensor for key, (_, tensor) in tensors.items()}
        # The ones that are no parameter and no buffer.  Most programs hold none.
        bound = set(map(id, self.bound))
        self.unbound: tuple[torch.Tensor, ...] = tuple(tensor for key, tensor in self.held_tensors.items() if key not in bound)
        # Those that the forward asked for a fact (hold_library_names).
        self.asked_tensors: tuple[torch.Tensor, ...] = ()
        door = walk.door
        self.objects: tuple[ObjectPin, ...] = tuple(door.objects.values())
        self.glanced: frozenset[int] = frozenset(walk.glanced)
        attributed = [door.function_dicts[id(function)] for function in self.functions
                      if not _is_vessel_file(function.__code__.co_filename)]
        # What each replay compares beside the objects and the cells: the __dict__ of each function that can hold a value for
        # the forward, and each field of C of an object that the walk followed.
        self.function_dicts: tuple[tuple[int, types.FunctionType, dict[str, Any]], ...] = tuple(attributed)
        if walk.read_functions:
            known = {id(function) for _, function, _ in attributed}
            self.function_dicts += tuple(door.function_dicts[key] for key in walk.read_functions if key not in known)
        self.fields: tuple[tuple[Any, Any, Any], ...] = tuple(map(door.references.__getitem__, walk.compared))
        # The annotations of each function that the walk looked at (_Door.annotations_of).
        self.annotations: dict[int, Any] = {key: held for (key, field), (_, _, held) in door.references.items()
                                            if field == _ANNOTATIONS_FIELD}
        self._hold_attributes([(f"the tensor {name}", namespace) for name, tensor in tensors.values()
                               if (namespace := door.take(tensor, name)[2]) is not None] + list(walk.loggers.values()),
                              [namespace for _, _, namespace in attributed], walk.reads_namespaces)

    def _hold_attributes(self, holders: list[tuple[str, dict[str, Any]]], of_functions: list[dict[str, Any]],
                         is_whole: bool) -> None:
        """Keep the __dict__ of each tensor and of each logger, with its place, and the ones of the functions, whose place
        only owner_name looks for.

        Most of them hold no attribute, but a forward can ask for one that the
        program sets later, such as getattr(self.weight, "scale", 1.0).  The
        module watches each such dict for the names that the program reads, which
        costs a replay nothing, or for each name when is_whole is true.
        """
        self.attribute_dicts: tuple[dict[str, Any], ...] = (*(namespace for _, namespace in holders), *of_functions)
        # The names that code of a library asked of a tensor too (hold_library_names).
        self.asked_attributes: frozenset[str] = frozenset()
        self.names.update((id(namespace), f"{place}.__dict__") for place, namespace in holders if id(namespace) not in self.names)
        if is_whole:
            self.dicts += self.attribute_dicts

    def pinned_state(self) -> tuple[tuple[Any, ...], ...]:
        """The state for the replay module, in the order of its PinnedPart: the watched dicts, globals, types and
        functions, then 0, a closure cell and its content in turn, with the fields of C and of functions, the names
        (_hold_names) and the slots (HeldSlots) after them, each object, its class and its __dict__ in turn
        (_references_of), the pairs of a probe and its value, and the pairs of a list and its items, or of an
        OrderedDict and its keys.

        The kernels of the ops are no part of the state, because the plan compares them (KernelPlaces of
        crucible_fallback.cpp).  Linear in the cells, the slots and the objects.
        """
        chain = itertools.chain.from_iterable
        references = (*(item for _, cell, content in self.cells for item in (0, cell, content)), *chain(self.function_dicts),
                      *chain(self.fields), *self.names_of, *self.slots)
        # A model with many weights has many such dicts, and each of them has the same names.
        asked = self._names_of_attributes()
        attributes = tuple((owner, asked) for owner in self.attribute_dicts)
        return (self.dicts + self.memos, self.globals + attributes, self.types, self.functions,
                references, tuple(_references_of(self.objects)), self.probes, self.lists)

    def holds_any(self, arguments: Iterable[Any]) -> bool:
        """True when an argument of a call is an object of the pins, such as a buffer of the module, or has the bytes of a
        tensor that the program holds in no buffer.

        The forward can compare the two with "is", and an op that reads the held
        tensor has the address of the argument.  So a plan of this call would be
        wrong for a call with another tensor.  Linear in the objects.
        """
        holders, given = {id(pin.holder) for pin in self.objects}, list(arguments)
        return any(id(argument) in holders for argument in given) or (
            bool(self.unbound) and bool(_with_bytes_of(given, self.unbound)))

    def unknown_codes(self, trace: ForwardTrace) -> frozenset[types.CodeType]:
        """The code objects of a traced forward that the walk did not take, because no forward ran them before."""
        return frozenset() if self.ran is None else frozenset(trace.namespaces) - self.ran

    def unknown_state_readers(self, trace: ForwardTrace) -> dict[types.CodeType, dict[str, Any]]:
        """The code of a library that a traced forward ran, that can read a state there, and that the walk did not know,
        each with its globals.  A dict that the pins watch, such as the table of the global hooks, does not count.

        The walk does not know before the forward which code of a library runs.  So the
        next walk follows what this code reads.  Linear in the names of the code.
        """
        readers = {code: space for code, space in library_code_of(trace).items() if code not in self.state_readers}
        return _find_readers(readers, (*self.types, *self.libraries), {id(owner) for owner in self.dicts})

    def learn(self, asked: frozenset[str]) -> bool:
        """Take the names that a forward computed and that the walk did not know, or return False when one of them has a
        value that only another walk follows.

        A name with a plain value that holds no list, or with no value in the
        namespaces of the walk, needs none, such as getattr(self, "weight_ih_l0") of a
        layer of torch, whose parameters the pins hold.  A later write of the name ends
        the plan.  Linear in the namespaces for each name.
        """
        new = asked - self.known
        # The walk follows the annotations of a function only when it knows that something asks for them.
        if "__annotations__" in new:
            return False
        for name, (space, skipped, is_lazy) in itertools.product(sorted(new), self.spaces):
            if name in space and name not in skipped and (is_lazy or _lists_in(space[name]) != ()):
                return False
        if new:
            self.known |= new
            self.globals = tuple((owner, names | new if id(owner) in self.module_spaces else names)
                                 for owner, names in self.globals)
        return True

    @staticmethod
    def misses_names(trace: ForwardTrace) -> bool:
        """True when code of the trace computed a name for getattr, so that only a recorder tells the name.

        The walk finds such code of the program before the forward.  Code of a
        library shows it only when it runs, such as string.Formatter.  Linear in the
        code that ran.
        """
        return any(code is not _LOOKUP_IN_C and _COMPUTED_READ in reads_of(code) for code in trace.namespaces)

    def misses_namespaces(self, trace: ForwardTrace, asked: frozenset[str]) -> bool:
        """True when code of a library or a function of C read a whole namespace, such as copy.copy() and the == of
        argparse.Namespace, and the walk did not follow each name.  asked holds the names that the forward computed."""
        return not self.has_library_read and (
            trace.reads_whole or not asked.isdisjoint(WHOLE_NAMES) or (trace.shows and self.has_space))

    def _hold_names(self, trace: ForwardTrace, most: int, ran: list[types.CodeType]) -> Refusal | None:
        """Take each name of a class or of a function that the forward can read into the state of the plan, or tell that
        they are too many: its place in _OWN_NAMES, the holder, and the name.  No event tells a write of one.

        The names of functions count only when some code can read them, which
        type(x).__name__ cannot.  Linear in the classes and the functions of the walk.
        """
        readers = trace.name_readers
        read = self.read_names.union(*(_names_of(code).own_names for code in readers))
        fields = [field for field in _OWN_NAMES if field in read]
        # A getter and a name that the forward computes do not tell which object they ask.
        # A class of the program can give a function as the __class__ of its objects.
        is_told = all(map(_names_only_classes, readers)) and self.read_names.isdisjoint(_OWN_NAMES) and not any(
            "__class__" in vars(cls) for cls in self.types)
        functions = () if is_told else [value for value in self.functions if not is_library_code(value.__code__)]
        # CPython gives an event for each other field of a class.
        found = [(field, holder, vars(kind)[field].__get__(holder)) for field in fields if field != "__annotations__"
                 for kind, holders in ((type, self.types if field in _NAMES_OF_CLASS else ()), (types.FunctionType, functions))
                 for holder in holders]
        if "__annotations__" in fields:
            found += self._held_annotations(functions)
        if len(found) > most:
            return Refusal(f"the forward reads {fields[0]}, which can be the one of {len(found)} classes and functions, and each "
                           f"replay would compare them, which is too much for the ops of the forward, so ask "
                           f"type(x).{fields[0]} or keep the value in an attribute", place_of_name(ran, fields[0]))
        self.names_of = tuple(part for field, holder, value in found for part in (_OWN_NAMES.index(field), holder, value))
        return None

    def _held_annotations(self, functions: Iterable[types.FunctionType]) -> Iterator[tuple[str, types.FunctionType, Any]]:
        """The annotations of some functions as the walk read them, because it followed these.  A function can have other ones
        since then.  The first question for annotations runs their code, so a function that nobody asked is none of them.
        Linear in the functions."""
        for function in functions:
            held, now = self.annotations.get(id(function), _ANNOTATIONS_FIELD), _annotations_of(function)
            if held is not _ANNOTATIONS_FIELD or now is not None:
                yield "__annotations__", function, held

    def hold_library_names(self, trace: ForwardTrace) -> None:
        """Watch each name that the code of the trace reads in a module or a class of a library, and torch.Tensor.

        The walk follows no library, but a program can change what one holds: a
        flag in the globals of a module of torch, such as the one of
        torch.backends.mha.set_fastpath_enabled, a function, such as
        torch.nn.functional.relu, a constant, such as math.pi, a name of the
        builtins, or an attribute of a class.  So the trace gives each code
        object that ran with its globals.  The code of a library reads a module by
        a global or by an import, and a value of it by an attribute.  The code of
        the program can also pass a module on, or keep one in an attribute, so the
        attributes of all its code count in each module and in each class that the
        walk reached (libraries).

        The watch of the dict of a module makes the plan stale when one of these
        names gets another value.  The watch of a class sees each change of it and
        of the classes that it derives from.  A program can also test for a name
        that a library does not have, so its names count there too, and each name of
        a module counts when the program reads a whole namespace by a computed key.
        A watch costs a call nothing.  Linear in the instructions of the code that
        ran, and in the names for each module and each class.
        """
        self.asked_attributes = frozenset(trace.attribute_names)
        if trace.checks_abc and self.token is not None:
            self.probes += (self.token,)
        # With no reader of names, or with a function that code of C calls with no event, the trace does not tell which
        # tensor the forward asked, so each one counts.  A held tensor with no place, such as a sparse one, then gives
        # no replay, also when the forward never asks it: no compare could tell a change of the answer.
        is_told = trace.reads_names and not trace.hands_functions
        self.asked_tensors = tuple(((trace.asked_tensors if is_told else self.held_tensors) | self._aliases()).values())
        watched = {id(owner): (owner, set(names)) for owner, names in self.globals}
        in_builtins = watched.setdefault(id(vars(builtins)), (vars(builtins), set()))[1]
        # An import in a function reads sys.modules at each call.
        imported = watched.setdefault(id(sys.modules), (sys.modules, set()))[1]
        classes = {id(cls): cls for cls in (*self.types, torch.Tensor)}
        # What the code of the program reads: its attributes, and whether it reads a whole namespace by a computed key.
        asked: set[str] = set()
        reads_namespaces = False
        readers: list[tuple[AbstractSet[str], Iterable[Any]]] = [(asked, self.libraries)]
        for code, namespace in trace.namespaces.items():
            found = _names_of(code)
            names, attributes, is_library = found.globals, found.attributes, is_library_code(code)
            if found.is_computed:
                attributes |= self.known
            reads_namespaces |= found.reads_namespace and not is_library
            modules = [module for name in found.imports for module in _imported_modules(name, namespace)]
            for name in found.imports:
                imported.update(_module_names(name, namespace))
            if _is_library_name(namespace.get("__name__")):
                watched.setdefault(id(namespace), (namespace, set()))[1].update(names)
            in_builtins |= names.difference(namespace)
            if is_library:
                readers.append((attributes, [*map(namespace.get, names), *modules]))
            else:
                asked |= attributes
        libraries: dict[int, bool] = {}
        for attributes, holders in readers:
            for holder, held in _read_namespaces(attributes, holders, libraries):
                is_program = attributes is asked
                wanted = asked if is_program else held
                if not _is_a(holder, type):
                    whole = vars(holder) if is_program and reads_namespaces else ()
                    watched.setdefault(id(vars(holder)), (vars(holder), set()))[1].update(wanted, whole)
                elif wanted and holder.__flags__ & _HEAP_CLASS:
                    classes[id(holder)] = holder
        # A recorder puts its own readers into the builtins for each trace.
        in_builtins.difference_update(_ATTRIBUTE_READERS)
        self.globals = tuple((owner, frozenset(names)) for owner, names in watched.values() if names)
        self.types = tuple(classes.values())
        # The walk did not know the modules and the classes of a library that the forward reached.
        for holder in (*(owner for owner, _ in self.globals), *self.types):
            self._hear_late(holder)

    def _hear_late(self, holder: dict[Any, Any] | type) -> None:
        """Let the log of the try hear a dict or a class after the walk (StateLog.listen)."""
        if self.listen is not None:
            self.listen(holder)

    def _names_of_attributes(self) -> frozenset[str]:
        """The names that count in the __dict__ of a tensor, of a function and of a logger."""
        return self.known | self.asked_attributes

    def find_write(self, events: list[LogEvent]) -> tuple[dict[Any, Any], Any] | None:
        """The first event of the forward (StateLog.during) that wrote a dict of the pins, as the dict and the key, or
        None.  Linear in the dicts."""
        held = {*map(id, self.dicts), *map(id, self.attribute_dicts)} if events else ()
        return next(((owner, key) for owner, key, *_ in events if id(owner) in held), None)

    def is_written(self, events: list[LogEvent]) -> bool:
        """True when an event of the try (StateLog.writes) changed what the pins read or what the plan watches (touches).
        An event of the forward counts too: the forward can have read the former object before it, and find_write looks only
        at the dicts of the pins.  Linear in the pins."""
        return bool(events) and touches(events, self.pinned_state())

    def _aliases(self) -> dict[int, torch.Tensor]:
        """Each held tensor that is no parameter and no buffer and that has the bytes of one, by its id.

        An op that read the alias has the address of the buffer, so the plan binds the buffer.  The program can give the
        alias other bytes, and the buffer keeps its own ones.  So each replay compares the storage of the alias too.
        """
        return {id(tensor): tensor for tensor in _with_bytes_of(self.unbound, self.bound)} if self.unbound else {}

    def owner_name(self, owner: dict) -> str:
        """The name of a watched dict, such as "layers.2.__dict__", or "a pinned dict" for another dict.  Linear in the
        modules and in the functions."""
        fields = ("_parameters", "_buffers", "_modules", "_forward_hooks", "_forward_pre_hooks")
        of_tree = (f"{self.places[id(module)]}.{field}" for module in self.modules
                   for field, held in (("__dict__", vars(module)), *((field, vars(module).get(field)) for field in fields))
                   if held is owner)
        of_functions = (f"the function {function.__qualname__}.__dict__" for _, function, namespace in self.function_dicts
                        if namespace is owner)
        return next(of_tree, None) or self.names.get(id(owner)) or next(of_functions, "a pinned dict")

    @staticmethod
    def has_foreign_hooks(model: nn.Module, session_hooks: frozenset[int]) -> bool:
        """True when a submodule of model, or the global table, holds a forward hook that the session does not own."""
        globals_ = torch.nn.modules.module
        if (globals_._global_forward_hooks or globals_._global_forward_pre_hooks
                or globals_._global_forward_hooks_always_called):
            return True
        for module in model.modules():
            if module is model:
                continue
            for hooks in (module._forward_hooks, module._forward_pre_hooks):
                if not set(hooks.keys()) <= session_hooks:
                    return True
        return False

    def written(self) -> Written | None:
        """The first global, class attribute, object or closure variable that has another value than at the pin, or
        None.  Linear in them."""
        classes = _ClassTable()
        # While the class of an object gives no __dict__, only a change of the class counts.
        found = itertools.chain((binding.written() for binding in self.bindings), (
            pin.written(classes) for pin in self.objects if pin.namespace is not None or type(pin.holder) is not pin.cls))
        for written in found:
            if written is not None:
                return written
        for name, cell, content in self.cells:
            try:
                is_same = cell.cell_contents is content
            except ValueError:
                is_same = False
            if not is_same:
                return Written(f"the closure variable {name}", name)
        for _, function, namespace in self.function_dicts:
            if function.__dict__ is not namespace:
                return Written(f"the __dict__ of {function.__qualname__}", "__dict__")
        for field, holder, content in self.fields:
            if field.__get__(holder) is not content:
                return Written(f"the {field.__name__} of a {type(holder).__name__}", field.__name__)
        return None

    def _held_ids(self) -> set[int]:
        """The ids of the dicts, the functions, the types, the lists and the objects that the walk followed.  Linear in
        them."""
        return {*map(id, (*self.dicts, *self.functions, *self.types)),
                *(id(rows) for held in self.held_lists for rows, _ in held.parts),
                *(id(pin.holder) for pin in self.objects if id(pin.holder) not in self.glanced)}

    def _holds_object(self, value: Any) -> bool:
        """True when an object lives as long as the plan, so its address stays: one of the pins, a layer, a class, a
        module, a function of C or a single object such as None.  Linear in the pins."""
        lasting = (types.NoneType, bool, type, types.EllipsisType, types.ModuleType, types.BuiltinFunctionType)
        return _is_a(value, lasting) or id(value) in self._held_ids().union(
            map(id, (*self.modules, *self.attribute_dicts)))

    def holds_container(self, containers: Iterable[Any]) -> bool:
        """True when the program holds one of the lists, the dicts and the objects that a forward returned, such as an
        attribute of the module.  A replay would give a new one in its place, and the program can compare the two with
        "is" or write into its own one.  Linear in the pins."""
        held = self._held_ids().union(map(id, self.attribute_dicts))
        return any(id(container) in held for container in containers)

    def _holds_each(self, values: list[Any]) -> bool:
        """True when the pins hold each of some objects, so that the walk followed all that it reaches.  A tuple counts as
        its items, and a function that the forward makes holds nothing of the program.  Linear in the pins and in the
        items."""
        held = self._held_ids()
        pending = list(values)
        while pending:
            value = pending.pop()
            if type(value) is tuple:
                pending.extend(value)
            elif type(value) is types.FunctionType and value.__code__ in self.codes and not vars(value):
                continue
            elif not is_constant(value) and id(value) not in held:
                return False
        return True

    def _fact_refusal(self, names: set[str], ran: list[types.CodeType], args: tuple[Any, ...]) -> Refusal | None:
        """The first field of a tensor that the names read and that a replay does not compare (TENSOR_FACTS), or None,
        for a forward that no reader of names saw.

        A fact that a tensor can lack counts when an argument or a tensor of
        the module has it.  Linear in the tensors.
        """
        for name, fact in TENSOR_FACTS.items():
            if name in names and any(fact.has_fact(tensor) for tensor in (*args, *self.bound)
                                     if isinstance(tensor, torch.Tensor)):
                return Refusal(f"the forward {_text_of_name(name)}", place_of_name(ran, name))
        return None

    def refusal_of(self, trace: ForwardTrace, op_count: int, asked: frozenset[str] = frozenset(),
                   asked_of_tensors: frozenset[str] = frozenset(), args: tuple[Any, ...] = ()) -> Refusal | None:
        """What the traced forward did that a replay cannot keep, or None when the pins hold each value that it read.
        A trace that missed a name (missed_names) tells no more than that it found nothing.

        op_count is the count of the ops of the region, which bounds the names that a
        replay compares.  asked holds the names that a recorder kept, each of them in
        known, and asked_of_tensors the names that it kept of tensors.  args are the
        arguments of the forward.  Linear in the instructions of the code that ran, in
        the values with no watcher, in the bindings and in the tensors.
        """
        if not trace.is_active:
            return Refusal("the forward ran with no trace, because other tools hold each free tool id of "
                           "sys.monitoring", reach=RefusalReach.MODEL)
        if trace.host_read is not None:
            return Refusal(f"the forward reads the value or the address of a tensor on the host with "
                           f"{trace.host_read.function}", trace.host_read.place)
        if trace.refused_name is not None:
            return Refusal(f"the forward {_text_of_name(trace.refused_name.function)}", trace.refused_name.place)
        if trace.identity is not None:
            return Refusal(f"the forward asks for the identity of a tensor with {trace.identity.function}, and each "
                           f"call can bring another tensor object", trace.identity.place)
        made = next((seen for value, seen in trace.identified.values() if not self._holds_object(value)), None)
        if made is not None:
            return Refusal(f"the forward asks for the identity of an object with {made.function}, and each call can "
                           f"make another object", made.place)
        if trace.impure_call is not None:
            return Refusal(f"the forward calls {trace.impure_call.function}, which gives another value at each call",
                           trace.impure_call.place)
        if trace.flag_read is not None:
            return Refusal(f"the forward calls {trace.flag_read.function}, which reads a flag of torch that no watch "
                           f"of a replay sees", trace.flag_read.place)
        if trace.state_call is not None:
            return Refusal(f"the forward calls {trace.state_call.function}", trace.state_call.place)
        if trace.unheld_read is not None:
            return Refusal(f"the forward asks a tensor for {trace.unheld_read.function}, and the walk of its Python "
                           f"state did not find that tensor, so keep it in an attribute or a buffer of the module",
                           trace.unheld_read.place)
        if trace.hidden_ops is not None:
            return Refusal(f"the forward enters {trace.hidden_ops.function}, whose body can run ops that the record "
                           f"does not hold", trace.hidden_ops.place)
        ran = trace.program_codes()
        written = self.written()
        if written is not None:
            return Refusal(f"the forward writes {written.text}, which a replay does not run",
                           place_of_name(ran, written.name, is_write=True))
        readers: set[Read | types.CodeType] = set(ran)
        readers.update(Read(ReadKind.ATTRIBUTE, name) for name in asked)
        for code in ran:
            if code not in self.codes:
                return Refusal(f"the forward runs {code.co_qualname}, which the walk of its Python state did not reach",
                               place_of(code, code.co_firstlineno))
            readers |= reads_of(code)
        # The constructor of a dataclass holds the functions of its fields in its closure.
        readers.update(read for code in trace.own_codes() for read in reads_of(code) if read.kind is ReadKind.CELL)
        # The code of a library reads a value by itself, such as the list of a pooling layer.
        readers.update(trace.namespaces)
        readers.add(_LAYER_READ)
        if self.has_library_read:
            readers.add(_NAMESPACE_READ)
        reads = {reader.name for reader in readers if isinstance(reader, Read)}
        if "__globals__" in reads:
            return Refusal("the forward reads the globals of a function", place_of_name(ran, "__globals__"))
        if trace.reads_inside or not _INSIDE_NAMES.isdisjoint(reads):
            # A default and the content of a cell count for the code of their function, and other code reads them here.
            inside = (*(state.reader for state in self.unwatched), *(part for held in self.held_lists for part in held.readers))
            readers.update(reader for reader in inside if not isinstance(reader, Read) or reader.kind is ReadKind.CELL)
        own = {read.name for code in ran for read in reads_of(code)}
        if not (FRAME_NAMES.isdisjoint(own) and FRAME_NAMES.isdisjoint(asked)):
            name = min(FRAME_NAMES & (own | asked))
            return Refusal(f"the forward asks a frame for {name}, which gives each global and each local of a function",
                           place_of_name(ran, name))
        if "default_factory" in own | asked:
            return Refusal("the forward can give a defaultdict another function, which code of C calls with no event",
                           place_of_name(ran, "default_factory"))
        if _LOADING_CODE in trace.namespaces:
            # Some import of the forward loaded a module, or tried to.
            readers.update({Read(ReadKind.LOAD, reader.name) for reader in readers
                            if isinstance(reader, Read) and reader.kind is ReadKind.IMPORT})
        # What one getter gives can be another getter, so the last round finds no new name.
        count = -1
        while count != len(readers):
            count = len(readers)
            for reader, reads in self.getters:
                readers |= reads if reader in readers else frozenset()
        self.read_names = asked | {read.name for reader, reads in self.getters if reader in readers for read in reads}
        names = {reader.name for reader in readers if isinstance(reader, Read)}
        for name in sorted(_ENVIRONMENT_NAMES & names):
            return Refusal("the forward reads the environment of the process", place_of_name(ran, name))
        if trace.context_values and "old_value" in names:
            return Refusal("the forward reads the old_value of a token, which is a value of a context variable from "
                           "outside of the forward", place_of_name(ran, "old_value"))
        left = trace.left_variable()
        if left is not None:
            return Refusal(f"the forward leaves another value in the context variable {left}, which a replay does not do",
                           place_of_name(ran, "set"))
        facts = {reader.name for reader in readers if isinstance(reader, Read) and reader.kind is ReadKind.FACT}
        refusal = None if trace.reads_names else self._fact_refusal(facts | asked_of_tensors, ran, args)
        if refusal is not None:
            return refusal
        held = [reader for reader in readers
                if reader in self.readers or (isinstance(reader, Read) and reader.kind is ReadKind.READER)]
        if trace.hands_functions and held:
            return Refusal("the forward gives a function to code of C that can call it with no event of a call, and it "
                           "holds object.__getattribute__ or the __get__ of a descriptor, which read any fact of a "
                           "tensor")
        given = [reader.name for reader in readers if isinstance(reader, Read) and reader.kind is ReadKind.VALUE]
        if given:
            return Refusal(f"the forward gives the function {min(given)} to other code, which can call it with no "
                           f"event of a call", place_of_name(ran, min(given)))
        if trace.checks_abc and self.token is None:
            return Refusal("the forward asks for a class of abc, and abc.get_cache_token is no builtin function, so a "
                           "replay cannot see a register() of a class")
        for state in self.unwatched:
            if state.reader in readers:
                reader = state.reader
                place = (place_of_name(ran, reader.name) if isinstance(reader, Read)
                         else place_of(reader, reader.co_firstlineno))
                return Refusal(f"the forward reads {state.text}, which no watch of a replay sees", place)
        # The next walk follows each name of the arguments (misses_namespaces), and then the pins hold them or not.
        is_whole = not self.has_library_read or not trace.whole_values or self._holds_each(trace.whole_values)
        unknown = trace.unknown_call or (None if is_whole else trace.whole_call)
        if unknown is not None:
            return Refusal(f"the forward calls {unknown.function}", unknown.place)
        if self.held_memos and "cache_info" in own | asked:
            return Refusal("the forward reads the counts of a memo, which a replay does not change",
                           place_of_name(ran, "cache_info"))
        return self._hold_items(readers) or self._hold_names(trace, min(op_count * _NAMES_PER_OP, _MOST_NAMES), ran)

    def _hold_items(self, readers: set[Read | types.CodeType]) -> Refusal | None:
        """Take the lists, the OrderedDicts, the sets and the objects with slots that some reads reach and the memos that the
        forward called into the state of the plan, or tell why no plan can hold them.  Linear in their items."""
        read = [*self.tree_tables, *(held for held in self.held_lists if not held.readers.isdisjoint(readers))]
        for held in read:
            if not held.is_same():
                kind = {list: "a list", set: "a set"}.get(type(held.parts[0][0]), "an OrderedDict")
                return Refusal(f"the forward writes {held.place}, {kind}, which a replay does not run")
        self.lists = tuple({id(rows): (rows, items) for held in read for rows, items in held.parts}.values())
        slotted = [held for held in self.held_slots if not held.readers.isdisjoint(readers)]
        written = next((f"{held.place}.{name}" for held in slotted if (name := held.written()) is not None), None)
        if written is not None:
            return Refusal(f"the forward writes {written}, a slot, which a replay does not run")
        self.slots = tuple(part for held in slotted for part in held.references())
        if sum(len(items) for _, items in self.lists) > _MOST_ITEMS:
            return Refusal(f"the forward reads lists, sets and OrderedDicts with more than {_MOST_ITEMS} items together, "
                           f"such as {read[0].place}, and each replay would compare them. A dict needs no such compare")
        # A hit runs no code, so a result can be older than each watched value.  Each new entry and cache_clear() write
        # the dict of the memo, and a hit does not.
        called = [memo for memo in self.held_memos if memo.has_calls()]
        full = next((memo.place for memo in called if memo.is_full()), None)
        if full is not None:
            return Refusal(f"the forward reads {full}, a memo that is full, and a replay does not keep its entry there, "
                           f"so give the memo a larger maxsize")
        for parts in filter(None, (_results_of(memo.value) for memo in called)):
            # The forward itself fills a memo, so the log hears its dict only from here on, and the read comes after it.
            self._hear_late(parts[0])
        found = [(memo.place, _results_of(memo.value)) for memo in called]
        for place, parts in found:
            if parts is None or any(_lists_in(result) != () for result in parts[1]):
                return Refusal(f"the forward reads {place}, a memo with a result that can change or with more than "
                               f"{_MOST_ITEMS} results")
        self.memos = tuple(parts[0] for _, parts in found)
        return None

    def refusal(self) -> str | None:
        """The name of the first pin that the module no longer holds, or None when each holds."""
        for owner, size in self.sizes:
            if len(owner) != size:
                return "owners"
        for owner, name, value in self.owners:
            if owner.get(name) is not value:
                return "owners"
        for module, training in zip(self.modules, self.training, strict=True):
            if module.training is not training:
                return "training"
        for hooks, keys in self.hooks:
            if hooks.keys() != keys:
                return "hooks"
        globals_ = torch.nn.modules.module
        if (globals_._global_forward_hooks or globals_._global_forward_pre_hooks
                or globals_._global_forward_hooks_always_called):
            return "hooks"
        return None


# A fork in a trace gives a child whose classes still hold the reader.
os.register_at_fork(after_in_child=ForwardTrace.end_in_child)
