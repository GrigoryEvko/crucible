"""The functions of C that a traced forward can call, each group with its reason.

A replay runs no Python of the forward, so the pins hold each value that the
forward read.  The walk of the pins finds these values by the names in the code
of the program.  No code holds a name that a function of C asks of an object, and
no event tells a function that C calls.  So a function of C passes only when this
table knows it (kind_of), and the prepare refuses a forward that calls another one.
A function that a new Python or a new PyTorch adds thus needs no list to be refused.

The kinds tell what a function can do with an object of the program (CallKind).  A
QUIET function asks an object for special names alone, such as __len__.  The walk
follows each special method of a class, and a method of Python gives events of its
own.

READ_FOR holds the versions of CPython and of PyTorch whose sources these entries
were read in.  test_calls_of_c.py gives each function objects that keep each
question, and it fails for other versions.
"""

from __future__ import annotations

import _abc
import _bisect
import _collections
import _heapq
import _string
import _struct
import _thread
import _warnings
import binascii
import builtins
import cmath
import collections
import contextvars
import enum
import functools
import hashlib
import itertools
import math
import operator
import re
import sys
import types
import weakref
import zlib
from typing import Any, NamedTuple

import torch

from tensor_names import known_functions, known_tensor_names

# The versions of CPython and of PyTorch that the entries hold for.
READ_FOR = ("3.14", "2.16")


class CallKind(enum.Enum):
    """What a function of C can do with an object of the program."""

    # It asks for special names alone, and it calls no other function of C that it gets.
    QUIET = "quiet"
    # The same, and it can make a text of an object or compare two of them.
    SHOWS = "shows"
    # It can read each name of an object.
    WHOLE = "whole"
    # It reads the names that it holds itself, as an attrgetter does.
    GETTER = "getter"
    # It reads the name of the descriptor that it belongs to.
    FIELD = "field"
    # It calls its first argument.
    FIRST = "first"
    # With two arguments it calls the first one.
    ONE = "one"
    # It calls its second parameter (CALLED_PARAMETERS).
    LATER = "later"
    # It calls its first parameter, beside the object that it is a method of (CALLED_PARAMETERS).
    SUBSTITUTE = "substitute"
    # It calls the value of the keyword key.
    KEYED = "keyed"
    # It reads the names in the fields of its text, such as "{0.scale}".
    TEMPLATE = "template"
    # A function of numpy, which is quiet when each argument is a constant, a tensor, an array, a class of numbers, or a
    # list or a tuple of them.  No watch holds an array of the program, so the forward made that one.
    PLAIN = "plain"
    # A function of torch that makes a tensor from data (MAKERS_OF_TENSORS).  Its data is as for PLAIN, but with no
    # tensor inside, and it is no array.
    MAKER = "maker"


class Group(NamedTuple):
    """Some names of a module or of a class of C, with the kind of these functions and the reason for it.

    The name of a class stands for its constructor, and __call__ of a class for a call of its objects.
    """

    owner: Any
    names: str
    kind: CallKind
    reason: str


# PyTorch imports numpy when the environment has it.
_NUMPY = sys.modules.get("numpy")
_ERRORS = tuple(value for value in vars(builtins).values()
                if isinstance(value, type) and issubclass(value, BaseException))
_GUARD = "a replay takes no mode and no subclass, so it does not matter if __torch_function__ is off"
_COMPARES = "__eq__ __ne__ __lt__ __le__ __gt__ __ge__"

GROUPS = (
    Group(math, "acos acosh asin asinh atan atan2 atanh cbrt ceil comb copysign cos cosh degrees dist erf erfc exp exp2 "
                "expm1 fabs factorial floor fma fmod frexp fsum gamma gcd hypot isclose isfinite isinf isnan isqrt lcm "
                "ldexp lgamma log log10 log1p log2 modf nextafter perm pow prod radians remainder sin sinh sqrt sumprod "
                "tan tanh trunc ulp", CallKind.QUIET, "a number of its numbers"),
    Group(cmath, "acos acosh asin asinh atan atanh cos cosh exp isclose isfinite isinf isnan log log10 phase polar rect "
                 "sin sinh sqrt tan tanh", CallKind.QUIET, "a number of its numbers"),
    Group(operator, "abs add and_ concat delitem floordiv getitem iadd iand iconcat ifloordiv ilshift imatmul imul index "
                    "inv invert ior ipow irshift is_ is_none is_not is_not_none isub itemgetter itruediv ixor "
                    "length_hint lshift matmul mul neg not_ or_ pos pow rshift setitem sub truediv truth xor",
          CallKind.QUIET, "the special method of an operator"),
    Group(operator, "contains countOf eq ge gt imod indexOf le lt mod ne", CallKind.SHOWS,
          "it compares two objects, or makes a text of one"),
    Group(operator, "attrgetter methodcaller", CallKind.QUIET, "it keeps the names, and its call shows them"),
    Group(operator.itemgetter, "__call__", CallKind.QUIET, "an item, and the walk follows each item"),
    Group(operator.attrgetter, "__call__", CallKind.GETTER, "the object tells its names"),
    Group(operator.methodcaller, "__call__", CallKind.GETTER, "the object tells its name"),
    Group(operator, "call", CallKind.FIRST, "it calls the function"),
    Group(builtins, "abs aiter all anext any bin callable chr delattr divmod hash hex id isinstance issubclass len locals "
                    "next oct ord pow round setattr sum __build_class__", CallKind.QUIET, "the special method of its name"),
    Group(builtins, "ascii format print repr str", CallKind.SHOWS, "a text of an object"),
    Group(builtins, "max min sorted", CallKind.KEYED, "it calls the key for each item"),
    Group(builtins, "iter", CallKind.ONE, "with two arguments it calls the first one"),
    Group(builtins, "dir getattr globals hasattr vars", CallKind.WHOLE, "a name that no event tells, or each name"),
    Group(builtins, "bool bytearray bytes complex dict enumerate float frozenset int list memoryview object range "
                    "reversed set slice super tuple type zip", CallKind.QUIET, "a value of its arguments"),
    Group(builtins, "classmethod filter map property staticmethod", CallKind.FIRST, "it calls the function"),
    Group(builtins, " ".join(error.__name__ for error in _ERRORS), CallKind.QUIET, "an error keeps its arguments"),
    *(Group(error, " ".join(vars(error).keys() & {"__init__", "__new__", "with_traceback"}), CallKind.QUIET,
            "an error keeps its arguments") for error in _ERRORS),
    Group(BaseException, "add_note", CallKind.QUIET, "a text for a person"),
    Group(object, "__delattr__ __hash__ __init__ __init_subclass__ __new__ __setattr__ __sizeof__ __subclasshook__",
          CallKind.QUIET, "a new object, or the write of a name that the watchers see"),
    Group(object, f"__format__ __repr__ __str__ {_COMPARES}", CallKind.SHOWS, "a text or a compare"),
    Group(object, "__dir__ __getattribute__ __getstate__ __reduce__ __reduce_ex__", CallKind.WHOLE,
          "a name that no event tells, or the whole __dict__"),
    Group(type, "__call__ __delattr__ __init__ __instancecheck__ __new__ __prepare__ __setattr__ __subclasscheck__ mro",
          CallKind.QUIET, "it makes a class or an object, whose methods give events"),
    Group(type, "__dir__ __getattribute__", CallKind.WHOLE, "a name that no event tells, or each name"),
    Group(str, "__add__ __contains__ __getitem__ __hash__ __iter__ __len__ __mul__ __new__ __rmul__ capitalize casefold "
               "center count encode endswith expandtabs find index isalnum isalpha isascii isdecimal isdigit "
               "isidentifier islower isnumeric isprintable isspace istitle isupper join ljust lower lstrip maketrans "
               "partition removeprefix removesuffix replace rfind rindex rjust rpartition rsplit rstrip split splitlines "
               "startswith strip swapcase title translate upper zfill", CallKind.QUIET, "a text of texts and numbers"),
    Group(str, f"__format__ __mod__ __repr__ __rmod__ __str__ {_COMPARES}", CallKind.SHOWS, "a text of an object"),
    Group(str, "format format_map", CallKind.TEMPLATE, "a field of the text can name an attribute"),
    Group(bytes, "__add__ __contains__ __getitem__ __hash__ __iter__ __len__ __new__ count decode endswith find fromhex "
                 "hex index join replace split startswith strip", CallKind.QUIET, "bytes of bytes and numbers"),
    Group(list, "__add__ __delitem__ __getitem__ __iadd__ __imul__ __init__ __iter__ __len__ __mul__ __new__ __reversed__ "
                "__rmul__ __setitem__ append clear copy extend insert pop reverse", CallKind.QUIET,
          "the items, which the walk follows"),
    Group(list, f"__contains__ __repr__ count index remove {_COMPARES}", CallKind.SHOWS, "it compares the items"),
    Group(list, "sort", CallKind.KEYED, "it calls the key for each item"),
    Group(tuple, "__add__ __getitem__ __hash__ __iter__ __len__ __mul__ __new__ __rmul__", CallKind.QUIET,
          "the items, which the walk follows"),
    Group(tuple, f"__contains__ __repr__ count index {_COMPARES}", CallKind.SHOWS, "it compares the items"),
    Group(dict, "__contains__ __delitem__ __getitem__ __init__ __ior__ __iter__ __len__ __new__ __or__ __reversed__ "
                "__ror__ __setitem__ clear copy fromkeys get items keys pop popitem setdefault update values",
          CallKind.QUIET, "the keys and the values, which the walk follows"),
    Group(dict, f"__repr__ {_COMPARES}", CallKind.SHOWS, "it compares the values"),
    *(Group(cls, " ".join(vars(cls).keys() - {"__repr__", "__reduce__", "__sizeof__", "__doc__", "__class_getitem__"}),
            CallKind.QUIET, "it asks the items for a hash and for ==, and no namespace has a hash")
      for cls in (set, frozenset)),
    Group(int, "__abs__ __add__ __bool__ __ceil__ __eq__ __float__ __floor__ __floordiv__ __format__ __index__ __int__ "
               "__lt__ __mod__ __mul__ __neg__ __new__ __pow__ __repr__ __round__ __sub__ __truediv__ __trunc__ "
               "as_integer_ratio bit_count bit_length conjugate from_bytes is_integer to_bytes", CallKind.QUIET,
          "a number of its numbers"),
    Group(float, "__abs__ __add__ __bool__ __ceil__ __eq__ __float__ __floor__ __floordiv__ __format__ __int__ __lt__ "
                 "__mod__ __mul__ __neg__ __new__ __pow__ __repr__ __round__ __sub__ __truediv__ __trunc__ "
                 "as_integer_ratio conjugate from_number fromhex hex is_integer", CallKind.QUIET, "a number of its numbers"),
    Group(range, "__contains__ __getitem__ __iter__ __len__ count index", CallKind.QUIET, "a number of its numbers"),
    Group(slice, "indices", CallKind.QUIET, "a number of its numbers"),
    Group(property, "__get__ getter setter deleter", CallKind.QUIET, "the walk follows the functions of a property"),
    *(Group(type(iter(items)), "__next__", CallKind.QUIET, "the items, which the walk follows")
      for items in ((), [], {}, {}.values(), {}.items(), "", set(), range(0))),
    Group(itertools, "batched chain combinations combinations_with_replacement compress count cycle islice pairwise "
                     "permutations product repeat tee zip_longest", CallKind.QUIET, "the items, which the walk follows"),
    Group(itertools.chain, "from_iterable", CallKind.QUIET, "the items, which the walk follows"),
    Group(itertools, "accumulate groupby", CallKind.LATER, "it calls the second argument"),
    Group(itertools, "dropwhile filterfalse starmap takewhile", CallKind.FIRST, "it calls the function"),
    Group(functools, "cmp_to_key reduce", CallKind.FIRST, "it calls the function"),
    Group(functools, "partial _lru_cache_wrapper", CallKind.QUIET, "it keeps the function, and its call shows it"),
    Group(_bisect, "bisect_left bisect_right insort_left insort_right", CallKind.KEYED, "it calls the key for an item"),
    Group(_heapq, "heapify heapify_max heappop heappop_max heappush heappush_max heappushpop heappushpop_max heapreplace "
                  "heapreplace_max", CallKind.SHOWS, "it compares the items"),
    Group(_struct, "Struct calcsize iter_unpack pack pack_into unpack unpack_from", CallKind.QUIET, "bytes of numbers"),
    Group(_struct.Struct, "iter_unpack pack pack_into unpack unpack_from", CallKind.QUIET, "bytes of numbers"),
    Group(binascii, "a2b_base64 a2b_hex b2a_base64 b2a_hex hexlify unhexlify", CallKind.QUIET, "bytes of bytes"),
    Group(hashlib, "blake2b blake2s md5 sha1 sha224 sha256 sha384 sha3_224 sha3_256 sha3_384 sha3_512 sha512",
          CallKind.QUIET, "a hash of bytes"),
    *(Group(cls, "copy digest hexdigest update", CallKind.QUIET, "a hash of bytes")
      for cls in (type(hashlib.sha256()), hashlib.blake2b, hashlib.blake2s)),
    Group(zlib, "adler32 crc32", CallKind.QUIET, "a number of bytes"),
    Group(contextvars.ContextVar, "get", CallKind.QUIET,
          "a setting of a library.  A call of the program refuses the forward as a state of the process"),
    Group(collections, "deque OrderedDict", CallKind.QUIET, "the items, which the walk follows"),
    Group(collections, "defaultdict", CallKind.FIRST, "it calls the function for an absent key"),
    Group(collections.defaultdict, "__copy__ __init__ __missing__ __or__ __ror__ copy", CallKind.QUIET,
          "the constructor or the walk judged its function"),
    Group(collections.deque, "__contains__ __copy__ __getitem__ __iter__ __len__ __setitem__ append appendleft clear copy "
                             "count extend extendleft index insert pop popleft remove reverse rotate", CallKind.SHOWS,
          "it can compare the items"),
    Group(collections.OrderedDict, "__delitem__ __init__ __iter__ __ior__ __or__ __reversed__ __ror__ __setitem__ clear "
                                   "copy fromkeys items keys move_to_end pop popitem setdefault update values",
          CallKind.QUIET, "the keys and the values, which the walk follows"),
    Group(_collections, "_count_elements", CallKind.QUIET, "it counts the items for collections.Counter"),
    Group(types, "GenericAlias MappingProxyType MethodType SimpleNamespace", CallKind.QUIET, "it keeps its arguments"),
    Group(types.MappingProxyType, "__contains__ __getitem__ __iter__ __len__ copy get items keys values", CallKind.QUIET,
          "the keys and the values, which the walk follows"),
    Group(types.GeneratorType, "__iter__ __next__ close send throw", CallKind.QUIET, "the code of a generator gives events"),
    Group(types.CoroutineType, "close send throw", CallKind.QUIET, "the code of a coroutine gives events"),
    Group(types.FunctionType, "__get__", CallKind.QUIET, "it binds the function"),
    Group(types.MethodType, "__get__", CallKind.QUIET, "it binds the function"),
    Group(types.GetSetDescriptorType, "__get__", CallKind.FIELD, "the descriptor tells its name"),
    Group(types.MemberDescriptorType, "__get__", CallKind.FIELD, "the descriptor tells its name"),
    Group(re.Pattern, "findall finditer fullmatch match scanner search split", CallKind.QUIET, "a part of a text"),
    Group(re.Pattern, "sub subn", CallKind.SUBSTITUTE, "it calls a function in the place of a text for each match"),
    Group(re.Match, "__getitem__ end expand group groupdict groups span start", CallKind.QUIET, "a part of a text"),
    Group(weakref, "ReferenceType", CallKind.LATER, "it keeps no value, and it calls the callback"),
    Group(weakref.ReferenceType, "__call__ __init__ __new__", CallKind.QUIET, "the walk follows a weak reference"),
    Group(_thread, "get_ident", CallKind.QUIET, "the number of the thread of the forward"),
    Group(_thread.LockType, "__enter__ __exit__ acquire locked release", CallKind.QUIET, "a lock gives no value"),
    Group(_thread.RLock, "__enter__ __exit__ acquire release", CallKind.QUIET, "a lock gives no value"),
    Group(sys, "_getframe _getframemodulename", CallKind.QUIET, "the names of a frame refuse the forward (FRAME_NAMES)"),
    Group(sys, "getrecursionlimit intern", CallKind.QUIET, "inspect bounds a loop with it, or the same text"),
    Group(sys, "exc_info exception", CallKind.QUIET, "the error that the forward handles"),
    Group(_abc, "_abc_instancecheck _abc_register _abc_subclasscheck get_cache_token", CallKind.QUIET,
          "the cache token of abc tells a change of the answer"),
    Group(_string, "formatter_field_name_split formatter_parser", CallKind.QUIET,
          "the parts of a text, and string.Formatter asks for the names through getattr"),
    Group(_warnings, "warn warn_explicit", CallKind.QUIET, "a warning gives a forward no value"),
    *(() if _NUMPY is None else (
        Group(_NUMPY, "abs absolute add all allclose amax amin any arange arccos arccosh arcsin arcsinh arctan arctan2 "
                      "arctanh argmax argmin argsort around array array_equal asarray bitwise_and bitwise_or bitwise_xor "
                      "bool_ broadcast_to cbrt ceil clip complex128 complex64 concatenate copysign cos cosh count_nonzero cumprod "
                      "cumsum deg2rad degrees diag diff divide divmod dot dtype einsum equal exp exp2 expand_dims expm1 eye fabs "
                      "finfo flip float16 float32 float64 float_power floor floor_divide fmax fmin fmod frexp full gcd "
                      "geomspace greater greater_equal heaviside hstack hypot identity iinfo inner int16 int32 int64 "
                      "int8 interp invert isclose isfinite isinf isnan isscalar kron lcm ldexp less less_equal linspace "
                      "log log10 log1p log2 logaddexp logical_and logical_not logical_or logical_xor logspace matmul max "
                      "maximum mean median meshgrid min minimum mod modf multiply nan_to_num negative nextafter "
                      "nonzero not_equal ones ones_like outer pad percentile polyval positive power prod ptp quantile rad2deg radians ravel reciprocal "
                      "remainder repeat reshape rint roll round searchsorted shape sign signbit sin sinc sinh size sort "
                      "split sqrt square squeeze stack std subtract sum swapaxes take tan tanh tile trace transpose tri "
                      "tril tril_indices triu triu_indices true_divide trunc uint16 uint32 uint64 uint8 unique var vstack "
                      "where zeros zeros_like", CallKind.PLAIN,
              "a value of its arguments.  One that reads a file, a clock, a random number or a setting stays out"),
        Group(_NUMPY.ndarray, "all any argmax argmin argsort astype clip conj conjugate copy cumprod cumsum diagonal dot "
                              "flatten item max mean min nonzero prod ravel repeat reshape round searchsorted sort squeeze "
                              "std sum swapaxes take tobytes tolist trace transpose var", CallKind.PLAIN, "a value of the array"),
        Group(_NUMPY.generic, "all any astype clip conj conjugate copy cumprod cumsum flatten item max mean min prod ravel "
                              "reshape round squeeze std sum tobytes tolist var", CallKind.PLAIN, "a value of the number"),
        Group(_NUMPY.linalg, "cholesky det eigh inv lstsq norm pinv qr solve svd", CallKind.PLAIN, "a value of its arguments"))),
    Group(torch, "Size device finfo iinfo", CallKind.QUIET, "a value of its arguments"),
    Group(torch, "Generator", CallKind.QUIET, "a new generator, whose calls refuse the forward (ForwardTrace.flag_read)"),
    Group(torch._C, "DisableTorchFunction DisableTorchFunctionSubclass", CallKind.QUIET, _GUARD),
    Group(torch._C.DisableTorchFunction, "__enter__ __exit__", CallKind.QUIET, _GUARD),
    Group(torch._C.DisableTorchFunctionSubclass, "__enter__ __exit__", CallKind.QUIET, _GUARD),
    Group(torch.jit.ScriptFunction, "__call__", CallKind.QUIET, "its ops go through the dispatcher"),
)

# The functions of C of torch that take no tensor, by the reason.  The code of a
# program gets its own judge for a flag (ForwardTrace.flag_read).
CALLS_OF_TORCH = {
    "a state of the thread that the plan compares":
        "is_grad_enabled is_inference_mode_enabled is_autocast_enabled is_any_autocast_enabled get_default_dtype "
        "_is_tracing _get_tracing_state _len_torch_dispatch_stack _len_torch_function_stack "
        "_peek_should_skip_torch_function",
    "a flag that no kernel of the CPU reads": "_get_cudnn_enabled",
    "a mode of the thread for a part of the forward, which each op of the record had": "_InferenceMode",
    "a guard whose constructor the table holds": "__enter__ __exit__",
    "the code of torch.nn asks it for a device that is no CPU": "_get_deterministic_algorithms",
    "an operator, whose ops the record holds": "_PyObjectDispatchFunc",
}

# For a refused call of a known function: what the call has that no event tells, and the form that replays.
REFUSED_FORMS = {
    CallKind.FIRST: ("a function of C that the adapter does not know", "write a loop or a comprehension"),
    CallKind.GETTER: ("a method that can read another name", "call the method itself"),
    CallKind.KEYED: ("a key that the code of the call does not show", "give the key as a lambda"),
    CallKind.ONE: ("a function that the code of the call does not show", "write a loop"),
    CallKind.LATER: ("a function that the code of the call does not show", "write a loop"),
    CallKind.SUBSTITUTE: ("a function that the code of the call does not show", "give the function by its name"),
    CallKind.PLAIN: ("an argument that is no number and no array, or that the code of the call does not show",
                     "use a function of torch, or compute the value before the forward"),
    CallKind.MAKER: ("data that is an array or holds a tensor, or that the code of the call does not show",
                     "give it numbers in lists, or make the tensor before the forward"),
    CallKind.TEMPLATE: ("a text that the call does not show", "use an f-string"),
}
# The parameter that a function of these kinds calls: its place, and its keyword in one of the functions.
CALLED_PARAMETERS = {CallKind.LATER: (1, ("func", "key")), CallKind.SUBSTITUTE: (0, ("repl",))}

# The attributes of a frame, and the ones that give a frame.  A frame holds the
# globals and the locals of any function.
FRAME_NAMES = frozenset({"f_back", "f_builtins", "f_globals", "f_locals", "tb_frame", "gi_frame", "cr_frame", "ag_frame"})
# The names that give the whole __dict__ of an object, or any name of it.
WHOLE_NAMES = frozenset({"__dict__", "__getattribute__", "__getstate__", "__reduce__", "__reduce_ex__", "__dir__"})
# The functions that take each entry of a mapping, which they ask for keys, items or get, by the id.  This table and _KINDS
# hold the functions, so no later object gets an id of them, also when a program drops one from its module.
_ASKS_KEYS = {id(function): function for function in (
    dict, collections.OrderedDict, collections.defaultdict, types.MappingProxyType, types.SimpleNamespace,
    _collections._count_elements,
    *(vars(cls)[name] for cls in (dict, collections.OrderedDict, collections.defaultdict)
      for name in ("__init__", "__ior__", "__or__", "__ror__", "update") if name in vars(cls)))}
_MAPPING_NAMES = frozenset({"get", "items", "keys"})

# The kind of each function of the groups with the function itself, by the id.
_KINDS = {id(vars(group.owner)[name]): (group.kind, vars(group.owner)[name]) for group in GROUPS for name in group.names.split()}

# The methods of C that a methodcaller can call with plain arguments and with an unknown object.  A name of the whole state
# is none, and each function of C has a __call__.
METHODS_FOR_PLAIN = frozenset(name for group in GROUPS if isinstance(group.owner, type)
                              for name in group.names.split()) - WHOLE_NAMES - {"__call__"}


@functools.cache
def _calls_of_torch() -> frozenset[str]:
    """The name of each function of C of torch that a forward can call."""
    listed = (name for names in CALLS_OF_TORCH.values() for name in names.split())
    return known_functions() | known_tensor_names() | frozenset(listed)


def kind_of(function: Any) -> CallKind | None:
    """The kind of a function, a descriptor or a class of C that the table holds, or None for another one."""
    return _KINDS.get(id(function), (None, None))[0]


# The function and the method of torch that make a tensor from data of Python and end the make with a detach_ of their
# own.  No op writes these bytes, so the plan holds them, and the judge looks at the data.
#
# as_tensor, asarray, Tensor.new and the classes of tensors end no make, and a later detach_ of the program ends none
# either (storage_of_new_tensor of crucible_fallback.cpp).  So the plan holds none of their tensors, and the prepare
# refuses a forward whose ops read one.
MAKERS_OF_TENSORS = frozenset({"tensor", "new_tensor"})


def kind_in_torch(name: str) -> CallKind | None:
    """The kind of a function of C of torch with a name, or None for one that the table does not hold."""
    if name in MAKERS_OF_TENSORS:
        return CallKind.MAKER
    return CallKind.QUIET if name in _calls_of_torch() else None


def is_array(value: Any) -> bool:
    """True for an array of numpy of exactly that class."""
    return _NUMPY is not None and type(value) is _NUMPY.ndarray


# The classes of the numbers of numpy, whose objects hold nothing else.
NUMBERS_OF_NUMPY = () if _NUMPY is None else tuple(
    {cls for cls in _NUMPY.sctypeDict.values() if issubclass(cls, (_NUMPY.number, _NUMPY.bool_))})


def is_class_of_numbers(cls: type) -> bool:
    """True for a class that derives from a number of Python or from one of numpy."""
    return issubclass(cls, (int, float, complex)) or (_NUMPY is not None and issubclass(cls, _NUMPY.generic))


def names_asked(function: Any) -> frozenset[str]:
    """The names with no two underscores that a function of the table asks of an object: the ones of a mapping."""
    return _MAPPING_NAMES if id(function) in _ASKS_KEYS else frozenset()
