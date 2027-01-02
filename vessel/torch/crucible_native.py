"""Crucible native vessel controller — C++ dispatch via DispatchKey::Crucible.

Activates the C++ boxed fallback (crucible_fallback.cpp) so that EVERY ATen
op — forward, backward, optimizer — is intercepted at ~100ns/op and fed to
the Vigil runtime (TraceRing -> BackgroundThread -> MerkleDag).

Requires:
  - PyTorch fork with DispatchKey::Crucible + CrucibleState TLS
    (built from patches/pytorch-crucible-integration.patch)
  - libcrucible_vessel.so  (C API to Vigil lifecycle)
  - libcrucible_dispatch.so (C++ fallback + TLS accessors)
  - libcrucible_level.so   (on x86_64: the level probe, which picks the
    x86-64 level of the two libraries; the level of a library below)

Usage:
    from crucible_native import attach

    model = torchvision.models.resnet18()
    x = torch.randn(4, 3, 224, 224)

    with attach(model, optimizer, device="cuda:0") as ctx:
        for i in range(3):  # 1 warmup + 2 for iteration detection
            optimizer.zero_grad()
            out = model(x)
            loss = criterion(out, labels)
            loss.backward()
            optimizer.step()
        ctx.export_trace("resnet18.crtrace")

attach() takes over what a caller used to do by hand: it enables the dispatch
key, installs the module scope hooks for the recording phase and takes them off
again at activation, keeps torch.compile off the attached model, and wraps
Tensor.backward so that the runtime can see where a backward pass starts and
ends.  The phase of an operation is derived from that, not declared:

  BACKWARD   inside the extent of the Tensor.backward wrapper
  OPTIMIZER  a fused `_foreach_` kernel with gradients off
  FORWARD    anything else

The derivation lives in vessel/torch/record_kernel.h, which is the one copy
both recording paths read.
"""

import contextlib
import copyreg
import ctypes
import enum
import dataclasses
import functools
import gc
import importlib.machinery
import importlib.util
import logging
import os
import platform
import sys
import threading
import time
import types
import weakref
from collections.abc import Callable, Iterable, Iterator, Mapping
from pathlib import Path
from typing import TYPE_CHECKING, Any, BinaryIO, NamedTuple

import torch
from torch.optim.optimizer import register_optimizer_step_post_hook

from call_form import MOST_FORMS, CallForm, CallForms
from replay_pins import (STEPS_OF_CALL, ForwardTrace, LargeWalkError, NameRecorder, Refusal, RefusalReach, ReplayPins, StateLog,
                         Told, is_error_of_session, library_code_of, place_of, place_of_name, touches)
from result_form import NoFormError, ResultForm, read_result

if TYPE_CHECKING:
    import torch.nn as nn
    import torch.optim as optim


log = logging.getLogger(__name__)


# =====================================================================
# FNV-1a 64-bit: the scope hash of a module path
#
# The fold is the FNV-1a of fnv1a_step in vessel/torch/entry_slots.h.  The
# dispatch library takes the scope hash from the CrucibleState of the thread
# as it is, and no C++ code folds a module path again.
# =====================================================================

_FNV_OFFSET = 0xCBF29CE484222325
_FNV_PRIME  = 0x100000001B3
_MASK64     = (1 << 64) - 1


class SchemaNameResult(enum.IntEnum):
    """The result of crucible_register_schema_name (CRUCIBLE_SCHEMA_NAME_* of vessel_api.h)."""

    # The table holds the name for the hash.
    REGISTERED = 0
    # The call gave no name to register.
    REFUSED = 1
    # The table holds a different name for the hash, or an operator of the generated table has the hash and a
    # different name.  The tables keep each name that they hold.
    COLLISION = 2
    # The table holds the most names that it can hold, and the hash is not one of them.
    FULL = 3


# The top bit of the word of a storage generation (crucible::StorageGeneration
# in include/crucible/Types.h).  A word with the bit is the unknown generation
# of a foreign storage with no StorageImpl.  Zero is no generation, and each
# other word is the known generation of a data block of a StorageImpl.
STORAGE_GENERATION_UNKNOWN_BIT = 1 << 31

# The version of the storage generation of the patched PyTorch that the
# dispatch library reads (kStorageGenerationAbi of storage_generation.h).
EXPECTED_STORAGE_GENERATION_ABI = 1

# The bytes of the buffer of _DispatchLib.last_error_text: more than the 208
# bytes of text that the dispatch library keeps for one thread, and its zero.
FOREIGN_ERROR_BUFFER_BYTES = 256


class AbiStamp(NamedTuple):
    """The ABI stamp of the level probe, and the version that this module reads.

    The two vessel libraries carry a layout note in place of a stamp (the
    layout of a library).  The probe keeps its stamp, because the test
    launcher of the gate reads it too (utils/assay/core/x86level.py).
    """

    library: str  # the file name of the library, for the message
    symbol: str  # the C function that gives the stamp
    expected: int
    rebuild: str  # the build command that the message names


class CrucibleSlot(ctypes.Structure):
    """One slot of the memory plan of the active region, in the layout of CrucibleSlot of vessel_api.h."""

    _fields_ = [
        ("offset_bytes", ctypes.c_uint64),
        ("nbytes", ctypes.c_uint64),
        ("birth_op", ctypes.c_uint32),
        ("death_op", ctypes.c_uint32),
        ("slot_id", ctypes.c_uint32),
        ("dtype", ctypes.c_int8),
        ("device_type", ctypes.c_int8),
        ("device_idx", ctypes.c_int8),
        ("layout", ctypes.c_int8),
        ("is_external", ctypes.c_uint8),
        ("pad0", ctypes.c_uint8),
        ("pad1", ctypes.c_uint16),
        ("pad2", ctypes.c_uint32),
    ]


# The words of each array of the first call of _VesselLib.op_addresses.  An op
# with more positions on a side takes a second call with arrays of its counts.
OP_ADDRESS_CAPACITY = 16


class OpAddresses(NamedTuple):
    """The slot address of each input and each output of the current op of the replay, 0 for no slot."""

    inputs: list[int]
    outputs: list[int]


class RegionSlot(NamedTuple):
    """One slot of the memory plan of the active region (crucible::TensorSlot).

    An op index is the position of the op in the region, in the order of
    export_trace.  An external slot keeps the storage that it had before the
    region, so it takes no bytes of the pool.
    """

    slot_id: int
    offset_bytes: int
    nbytes: int
    birth_op: int
    death_op: int
    dtype: int
    is_external: bool


class CrucibleBoundScalar(ctypes.Structure):
    """One data slot of the replayed region, in the layout of CrucibleBoundScalar of vessel_api.h."""

    _fields_ = [
        ("op_index", ctypes.c_uint32),
        ("slot", ctypes.c_uint32),
        ("value", ctypes.c_int64),
    ]


class BoundScalar(NamedTuple):
    """One data slot of the region of the last activation or switch (crucible::Vigil::BoundScalar).

    A data slot holds a scalar of the type Scalar, float or double, and the
    replay binds the value of the live op at each iteration.  An op index is
    the position of the op in the region, in the order of export_trace.  The
    slot is the position of the scalar among the scalar arguments of the op,
    an inline slot or a scalar of the tail of the op.  The value is the bits of
    the scalar, as a slot of a trace holds them.
    """

    op_index: int
    slot: int
    bits: int


class CrucibleMeta(ctypes.Structure):
    """The record of one tensor of an op, in the layout of CrucibleMeta of vessel_api.h."""

    _fields_ = [
        ("sizes", ctypes.c_int64 * 8),
        ("strides", ctypes.c_int64 * 8),
        ("data_ptr", ctypes.c_void_p),
        ("ndim", ctypes.c_uint8),
        ("dtype", ctypes.c_int8),
        ("device_type", ctypes.c_int8),
        ("device_idx", ctypes.c_int8),
        ("layout", ctypes.c_int8),
        ("requires_grad", ctypes.c_uint8),
        ("flags", ctypes.c_uint8),
        ("output_nr", ctypes.c_uint8),
        ("storage_offset", ctypes.c_int64),
        ("version", ctypes.c_uint32),
        ("pad0", ctypes.c_uint32),
        ("storage_nbytes", ctypes.c_uint64),
        ("grad_fn_hash", ctypes.c_uint64),
    ]


class CrucibleDispatchResult(ctypes.Structure):
    """The answer of a dispatch, in the layout of CrucibleDispatchResult of vessel_api.h."""

    _fields_ = [
        ("action", ctypes.c_uint8),
        ("status", ctypes.c_uint8),
        ("enters_region", ctypes.c_uint8),
        ("handle_status", ctypes.c_uint8),
        ("op_index", ctypes.c_uint32),
    ]


class CrucibleStatus(ctypes.Structure):
    """The status of a Vigil in one block, in the layout of CrucibleStatus of vessel_api.h.

    vessel_api.h names the owner thread of each field and the load that reads
    it.  The pad byte is zero.
    """

    _fields_ = [
        ("compiled_iterations", ctypes.c_uint64),
        ("diverged_count", ctypes.c_uint64),
        ("active_content_hash", ctypes.c_uint64),
        ("active_pool_bytes", ctypes.c_uint64),
        ("ring_drops", ctypes.c_uint64),
        ("metalog_capacity", ctypes.c_uint64),
        ("metalog_refused_ops", ctypes.c_uint64),
        ("metalog_refused_records", ctypes.c_uint64),
        ("metalog_refused_tails", ctypes.c_uint64),
        ("metalog_late_segments", ctypes.c_uint64),
        ("metalog_populate_refusals", ctypes.c_uint64),
        ("recording_pauses", ctypes.c_uint64),
        ("recording_pause_ns", ctypes.c_uint64),
        ("longest_pause_ns", ctypes.c_uint64),
        ("limited_pauses", ctypes.c_uint64),
        ("iterations_left_out", ctypes.c_uint64),
        ("bg_iterations", ctypes.c_uint32),
        ("ring_size", ctypes.c_uint32),
        ("metalog_size", ctypes.c_uint32),
        ("active_num_ops", ctypes.c_uint32),
        ("is_compiled", ctypes.c_uint8),
        ("last_forward", ctypes.c_uint8),
        ("pad1", ctypes.c_uint16),
        ("periodicity_boundaries", ctypes.c_uint32),
        ("forward_mark_boundaries", ctypes.c_uint32),
        ("step_mark_boundaries", ctypes.c_uint32),
        ("replay_cursor", ctypes.c_uint32),
        ("lost_forwards", ctypes.c_uint32),
        ("iterations_past_log", ctypes.c_uint32),
        ("foreign_ops", ctypes.c_uint32),
    ]


class CrucibleOpAddresses(ctypes.Structure):
    """The addresses of the current op of the replay, in the layout of CrucibleOpAddresses of vessel_api.h.

    The caller gives the two arrays and their capacities, and the entry
    writes the counts of the op and the first addresses of each side.
    """

    _fields_ = [
        ("inputs", ctypes.POINTER(ctypes.c_void_p)),
        ("outputs", ctypes.POINTER(ctypes.c_void_p)),
        ("input_capacity", ctypes.c_uint16),
        ("output_capacity", ctypes.c_uint16),
        ("num_inputs", ctypes.c_uint16),
        ("num_outputs", ctypes.c_uint16),
    ]


class CrucibleSchemaPlan(ctypes.Structure):
    """The plan of the schema of one op name, in the layout of CrucibleSchemaPlan of vessel_api.h.

    The caller gives name.  The entry writes the schema hash, the code of the
    registration of the name, and the bit set of the structural positions.
    """

    _fields_ = [
        ("name", ctypes.c_char_p),
        ("schema_hash", ctypes.c_uint64),
        ("structural_positions", ctypes.c_uint32),
        ("name_result", ctypes.c_uint32),
    ]


class CrucibleModeOpResult(ctypes.Structure):
    """The answer of crucible_dispatch_mode_op, in the layout of CrucibleModeOpResult of vessel_api.h.

    dispatch is the answer of the dispatch of the op, and is_compiled is 1
    when the Vigil replays a compiled region after the op.
    """

    _fields_ = [
        ("dispatch", CrucibleDispatchResult),
        ("is_compiled", ctypes.c_uint8),
        ("pad0", ctypes.c_uint8),
        ("pad1", ctypes.c_uint16),
    ]


class CrucibleDispatchArgs(ctypes.Structure):
    """The arguments of one dispatch in one block, in the layout of CrucibleDispatchArgs of vessel_api.h.

    A caller keeps one block for each shape of an op, with the arrays that
    its pointers name, and writes only the fields that change from call to
    call.  list_lengths holds the n_lists lengths of the list arguments of
    the op.  The pad word stays zero.
    """

    _fields_ = [
        ("handle", ctypes.c_uint64),
        ("schema_hash", ctypes.c_uint64),
        ("metas", ctypes.POINTER(CrucibleMeta)),
        ("scalar_values", ctypes.POINTER(ctypes.c_int64)),
        ("scalar_tags", ctypes.POINTER(ctypes.c_uint8)),
        ("scalar_roles", ctypes.POINTER(ctypes.c_uint8)),
        ("list_lengths", ctypes.POINTER(ctypes.c_uint64)),
        ("n_metas", ctypes.c_uint32),
        ("num_inputs", ctypes.c_uint16),
        ("num_outputs", ctypes.c_uint16),
        ("num_scalars", ctypes.c_uint16),
        ("op_flags", ctypes.c_uint8),
        ("n_lists", ctypes.c_uint8),
        ("pad1", ctypes.c_uint32),
    ]


class CrucibleModeOpArgs(ctypes.Structure):
    """The arguments of one op of CrucibleMode in one block, in the layout of CrucibleModeOpArgs of vessel_api.h.

    tensors holds the TensorImpl address of each tensor of the op
    (Tensor._cdata), or None for a record that the caller wrote.  op_traits
    holds the OpTrait bits.  list_lengths holds the n_lists lengths of the
    list arguments of the op.  CrucibleMode keeps one block for each shape of
    an op.  The pad word stays zero.
    """

    _fields_ = [
        ("handle", ctypes.c_uint64),
        ("schema_hash", ctypes.c_uint64),
        ("tensors", ctypes.POINTER(ctypes.c_void_p)),
        ("metas", ctypes.POINTER(CrucibleMeta)),
        ("scalar_values", ctypes.POINTER(ctypes.c_int64)),
        ("scalar_tags", ctypes.POINTER(ctypes.c_uint8)),
        ("scalar_roles", ctypes.POINTER(ctypes.c_uint8)),
        ("list_lengths", ctypes.POINTER(ctypes.c_uint64)),
        ("n_metas", ctypes.c_uint32),
        ("num_inputs", ctypes.c_uint16),
        ("num_outputs", ctypes.c_uint16),
        ("num_scalars", ctypes.c_uint16),
        ("op_traits", ctypes.c_uint8),
        ("n_lists", ctypes.c_uint8),
        ("pad1", ctypes.c_uint32),
    ]


class OpTrait(enum.IntEnum):
    """The bits of op_traits of CrucibleModeOpArgs (CRUCIBLE_OP_TRAIT_* of vessel_api.h)."""

    # The schema of the op is mutable.
    MUTABLE = 1
    # The op is a fused multi-tensor op, whose name holds _foreach_.
    FOREACH = 2
    # An argument of the op is a tensor subclass with __torch_dispatch__.
    SUBCLASS = 4


class SessionOption(enum.IntEnum):
    """The bits of options of CrucibleSession (CRUCIBLE_SESSION_OPTION_* of vessel_api.h)."""

    # The TLS state of the thread records into the Vigil of the session.
    RECORD = 1


class SessionStep(enum.IntEnum):
    """The step of an open or a close of a session that gave its status (CRUCIBLE_SESSION_STEP_* of vessel_api.h)."""

    # Each step gave LIVE.
    DONE = 0
    # The read of the eager word of the thread.
    EAGER_NUMERICS = 1
    # The create of the Vigil.
    CREATE = 2
    # The set of the TLS mode RECORD.
    TLS_MODE = 3
    # The set of the TLS context.
    TLS_CONTEXT = 4
    # The end of the Vigil.
    DESTROY = 5


class CrucibleSchemaEntry(ctypes.Structure):
    """One entry of a schema table, in the layout of CrucibleSchemaEntry of vessel_api.h."""

    _fields_ = [
        ("hash", ctypes.c_uint64),
        ("name", ctypes.c_char_p),
    ]


class CrucibleExportResult(ctypes.Structure):
    """The result of an export of the trace, in the layout of CrucibleExportResult of vessel_api.h.

    is_flushed tells if the flush of the export completed.  num_ops and
    bg_iterations come after the flush.  is_written tells if the export wrote
    the file.
    """

    _fields_ = [
        ("is_written", ctypes.c_uint32),
        ("is_flushed", ctypes.c_uint32),
        ("num_ops", ctypes.c_uint32),
        ("bg_iterations", ctypes.c_uint32),
    ]


class ConfigurationLayout(enum.IntEnum):
    """The version of the layout of CrucibleConfiguration (CRUCIBLE_CONFIGURATION_* of vessel_api.h)."""

    VERSION = 3


class MemoryHelper(enum.IntEnum):
    """The thread that gives free memory of the library back (CRUCIBLE_MEMORY_HELPER_* of vessel_api.h)."""

    # The library starts no such thread.  Free memory goes back only while a Vigil lives.
    OFF = 0
    # The library starts the thread when its allocator holds more than 10 MiB.  The thread can stay after the last
    # Vigil ended, and os.fork then gives the DeprecationWarning for a process with more than one thread.  PyTorch
    # alone gives it after its first parallel operation, when it has more than one thread.
    ON = 1
    # The library starts the thread at a take of 32 MiB or more, when its allocator holds 256 MiB, in a process with two
    # CPUs or more that had a Vigil or another thread of the library before.  The thread then costs the program at most
    # one part in 1,000 of its time.
    AUTOMATIC = 2


class PerfReports(enum.IntEnum):
    """The lines that a load of the perf layer reports (CRUCIBLE_PERF_REPORTS_* of vessel_api.h)."""

    # No line.
    NONE = 0
    # A line for each facade that does not come up.
    FAILURES = 1
    # The lines of FAILURES, a line for each step of a load, and the log of the verifier.
    EACH_STEP = 2


class TensorMemory(enum.IntEnum):
    """Who gives the memory of the CPU tensors of PyTorch (CRUCIBLE_TENSOR_MEMORY_* of vessel_api.h)."""

    OF_PYTORCH = 0
    # The heap of Crucible, for each tensor after the first session of the process.
    OF_CRUCIBLE = 1


class MemoryPolicy(enum.IntEnum):
    """The memory policy that a session gave its thread (CRUCIBLE_MEMORY_POLICY_* of vessel_api.h)."""

    # The create gave this thread no policy, such as after a release of the Vigil by another thread.
    NOT_JOINED = 0
    # MPOL_LOCAL keeps the scan of the NUMA balancing of the kernel out of the thread.
    LOCAL = 1
    # The program or numactl gave the thread a policy before the session, and it stays.
    OF_PROGRAM = 2
    # The host has one memory node, so the kernel does not scan.
    ONE_NODE = 3
    # The kernel or a filter of system calls refused the policy.
    REFUSED = 4


class CrucibleConfiguration(ctypes.Structure):
    """The configuration of one Vigil, in the layout of CrucibleConfiguration of vessel_api.h.

    configuration_of builds it from the environment of the process at each
    create, because the library reads no environment.  A period of 0 takes
    the period of the event, and a host_profiles of None names no directory
    of the host profiles.  The first session of the process reads
    tensor_memory, and a later one changes nothing.  The first session that
    asks for other memory than the process has writes one line to the
    standard error.
    """

    _fields_ = [
        ("version", ctypes.c_uint32),
        ("size", ctypes.c_uint32),
        ("perf_reports", ctypes.c_uint32),
        ("tensor_memory", ctypes.c_uint32),
        ("memory_helper", ctypes.c_uint32),
        ("pad0", ctypes.c_uint32),
        ("pmu_period_hardware", ctypes.c_uint64),
        ("pmu_period_dynamic", ctypes.c_uint64),
        ("pmu_period_software", ctypes.c_uint64),
        ("recording_pause_ms", ctypes.c_uint64),
        ("host_profiles", ctypes.c_char_p),
    ]


class CrucibleSession(ctypes.Structure):
    """One session of a Vigil, in the layout of CrucibleSession of vessel_api.h.

    The caller gives options and the record of the configuration, and keeps
    the block from the open to the close.  The open writes handle,
    eager_numerics and step, and the close writes step and handle 0 after the
    end of the Vigil.
    """

    _fields_ = [
        ("handle", ctypes.c_uint64),
        ("eager_numerics", ctypes.c_uint32),
        ("options", ctypes.c_uint8),
        ("step", ctypes.c_uint8),
        ("pad0", ctypes.c_uint16),
        ("configuration", ctypes.POINTER(CrucibleConfiguration)),
    ]


# The variables of the environment that give the configuration of a Vigil (configuration_of).
PERF_QUIET_VARIABLE = "CRUCIBLE_PERF_QUIET"
PERF_VERBOSE_VARIABLE = "CRUCIBLE_PERF_VERBOSE"
MEMORY_HELPER_VARIABLE = "CRUCIBLE_MEMORY_HELPER"
PMU_PERIOD_HARDWARE_VARIABLE = "CRUCIBLE_PERF_PMU_PERIOD_HW"
PMU_PERIOD_DYNAMIC_VARIABLE = "CRUCIBLE_PERF_PMU_PERIOD_IBS"
PMU_PERIOD_SOFTWARE_VARIABLE = "CRUCIBLE_PERF_PMU_PERIOD_SW"
TENSOR_MEMORY_VARIABLE = "CRUCIBLE_TENSOR_MEMORY"
RECORDING_PAUSE_VARIABLE = "CRUCIBLE_RECORDING_PAUSE_MS"
HOST_PROFILES_VARIABLE = "CRUCIBLE_HOST_PROFILE_DIR"
CACHE_HOME_VARIABLE = "XDG_CACHE_HOME"
HOME_VARIABLE = "HOME"
# The most characters of the value of a directory variable.
_DIRECTORY_CHARACTERS = 1024
# The largest number that a word of 64 bits of the record holds.
_LARGEST_WORD = (1 << 64) - 1
# The longest pause of the program at a full buffer of the recording with no variable, in milliseconds.
PRESET_RECORDING_PAUSE_MS = 10_000


def directory_of(value: str | None) -> str | None:
    """Return the checked path of the value of a directory variable, or None.

    The path is absolute, holds no ".." part, has at most 1024 characters, and
    loses its trailing slashes, so "/" stays "/".  An empty, relative or
    longer value gives None, as the base directory specification of XDG asks
    for a relative XDG_CACHE_HOME.  Complexity: linear in the value.
    """
    if not value or not value.startswith("/") or len(value) > _DIRECTORY_CHARACTERS:
        return None
    if ".." in value.split("/"):
        return None
    return value.rstrip("/") or "/"


def host_profiles_of(environment: Mapping[str, str]) -> str | None:
    """Return the directory of the host profiles of the environment, or None.

    The directory is CRUCIBLE_HOST_PROFILE_DIR, else crucible/host-profiles
    under XDG_CACHE_HOME, else under HOME/.cache, each a checked path of
    directory_of.  The test launcher gives each test its own
    CRUCIBLE_HOST_PROFILE_DIR, so no test reads the profile of the user.  The
    base computes no path of the cache of a user, so this function is the one
    place that does it for the vessel.
    """
    named = directory_of(environment.get(HOST_PROFILES_VARIABLE))
    if named is not None:
        return named
    cache = directory_of(environment.get(CACHE_HOME_VARIABLE))
    if cache is not None:
        return os.path.join(cache, "crucible", "host-profiles")
    home = directory_of(environment.get(HOME_VARIABLE))
    if home is not None:
        return os.path.join(home, ".cache", "crucible", "host-profiles")
    return None


def period_of(value: str | None) -> int:
    """Return the sample period of the value of a PMU variable, or 0 for the period of the event.

    A period is ASCII decimal digits of a number above zero that fits 64 bits.
    A sign, another character, zero and an empty value give 0.
    """
    if not value or not value.isascii() or not value.isdigit():
        return 0
    period = int(value)
    return period if period <= _LARGEST_WORD else 0


def recording_pause_ms_of(value: str | None) -> int:
    """Return the longest pause of the value of CRUCIBLE_RECORDING_PAUSE_MS, in milliseconds.

    A pause is ASCII decimal digits of a number that fits 64 bits, and 0
    permits no pause.  Each other value gives PRESET_RECORDING_PAUSE_MS.

    With the preset, the program waits for room, and the recording loses no
    op.  With 0, the recording leaves out a whole iteration when it has no
    room for one (iterations_left_out).  It can also lose single ops in some
    cases, which recording_pause_ms of vessel_api.h lists.  A lost iteration
    gives no region, and its ops run eagerly with the right result.
    """
    if not value or not value.isascii() or not value.isdigit():
        return PRESET_RECORDING_PAUSE_MS
    pause = int(value)
    return pause if pause <= _LARGEST_WORD else PRESET_RECORDING_PAUSE_MS


def perf_reports_of(environment: Mapping[str, str]) -> PerfReports:
    """Return the reports of the perf layer of the environment.

    CRUCIBLE_PERF_VERBOSE that starts with 1 gives EACH_STEP, else
    CRUCIBLE_PERF_QUIET that starts with 1 gives NONE, else FAILURES.
    """
    if environment.get(PERF_VERBOSE_VARIABLE, "").startswith("1"):
        return PerfReports.EACH_STEP
    if environment.get(PERF_QUIET_VARIABLE, "").startswith("1"):
        return PerfReports.NONE
    return PerfReports.FAILURES


def tensor_memory_of(environment: Mapping[str, str]) -> TensorMemory:
    """Return who gives the memory of the CPU tensors: PyTorch for CRUCIBLE_TENSOR_MEMORY=0, else Crucible."""
    return TensorMemory.OF_PYTORCH if environment.get(TENSOR_MEMORY_VARIABLE) == "0" else TensorMemory.OF_CRUCIBLE


def memory_helper_of(environment: Mapping[str, str]) -> MemoryHelper:
    """Return the setting of the memory helper of the environment.

    CRUCIBLE_MEMORY_HELPER that starts with 0 gives OFF, one that starts
    with 1 gives ON, and each other value gives AUTOMATIC.
    """
    value = environment.get(MEMORY_HELPER_VARIABLE, "")
    if value.startswith("0"):
        return MemoryHelper.OFF
    return MemoryHelper.ON if value.startswith("1") else MemoryHelper.AUTOMATIC


def configuration_of(environment: Mapping[str, str]) -> CrucibleConfiguration:
    """Return the record of the configuration of a Vigil from the environment (CrucibleConfiguration of vessel_api.h).

    The record holds the reports of the perf layer (perf_reports_of), the
    memory of the tensors (tensor_memory_of), the setting of the memory
    helper (memory_helper_of), the PMU periods (period_of), the longest pause
    of the program (recording_pause_ms_of) and the directory of the host
    profiles (host_profiles_of).  The record keeps the bytes of the path alive.
    """
    profiles = host_profiles_of(environment)
    return CrucibleConfiguration(
        version=ConfigurationLayout.VERSION,
        size=ctypes.sizeof(CrucibleConfiguration),
        perf_reports=perf_reports_of(environment),
        tensor_memory=tensor_memory_of(environment),
        memory_helper=memory_helper_of(environment),
        pmu_period_hardware=period_of(environment.get(PMU_PERIOD_HARDWARE_VARIABLE)),
        pmu_period_dynamic=period_of(environment.get(PMU_PERIOD_DYNAMIC_VARIABLE)),
        pmu_period_software=period_of(environment.get(PMU_PERIOD_SOFTWARE_VARIABLE)),
        recording_pause_ms=recording_pause_ms_of(environment.get(RECORDING_PAUSE_VARIABLE)),
        host_profiles=None if profiles is None else os.fsencode(profiles),
    )


class ReplayOutcome(enum.IntEnum):
    """The outcome of a replay of the replay module (CRUCIBLE_REPLAY_* of vessel_api.h)."""

    # The replay ran each op of the region and gave the output.
    DONE = 0
    # The Vigil replays no region, or its region has no memory plan.
    NO_REGION = 1
    # Grad mode is on, and a replay keeps no autograd graph.
    GRAD_MODE = 2
    # An op of the region has an argument that the record does not hold, changes the view of its own argument, gives a
    # result that is no tensor, reads an input with the negative or the conjugate bit, which its kernel does not
    # apply, or has a tensor on another device than the CPU, whose kernels a replay does not call.
    ARGUMENT_KIND = 3
    # An input that no op of depth zero made binds to no parameter, buffer or argument, an argument is left over, or a
    # bound tensor differs from the record in its storage or its view.  An argument that is a tensor which the forward
    # knows, such as a buffer of the module, gives this outcome too.
    BINDING = 4
    # The verified forward returned something other than one plain tensor that is a known value of the region.
    OUTPUT = 5
    # The cursor of the Vigil is not at the start of its region, so the
    # forward does not start where the region starts.
    PHASE = 6
    # No plan of the Vigil is the plan of its active region.
    STALE = 7
    # A mode, autocast, a transform or a tracer changes the ops of the thread, or
    # inference mode, the default element type, the rounding or the flush of
    # subnormal numbers differs from the prepare.
    DISPATCH_STATE = 8
    # Two tensors of the call hold the storage of one external slot.
    AMBIGUOUS = 9
    # An op of the region reads a tensor value on the host, such as .item().
    HOST_READ = 10
    # An op of the region writes an argument, a parameter, a buffer or a tensor from data of Python in place.
    MUTATES_INPUT = 11
    # An op of the region drew random numbers in the verified forward, or nothing tells that it did not: it takes a
    # generator as an argument, or it ran on a device other than the CPU.
    RANDOM = 12
    # The sizes of an output of an op depend on values, as for nonzero(), and the forward can read one as a number.
    DYNAMIC_SHAPE = 13
    # A kernel of the plan raised an error, and the plan is gone.  The eager forward raises its own error.
    KERNEL_ERROR = 14
    # The plan is new, and the input bytes differ from those of its prepare.  The call runs as a follow.
    UNPROVEN = 15
    # The process holds the most plans that it can hold.
    NO_PLACE = 16
    # An op of the region has more tensors than an op of a plan, or a tensor that no record names: an argument that can
    # hold a tensor, such as a storage.
    HIDDEN_TENSOR = 17
    # Python gives no event for a change of a class that the forward reads.
    SILENT_TYPE = 18
    # An op of the region has no kernel at a key of the dispatcher at which a replay looks for another kernel.
    MISSING_KERNEL = 19


class ForwardMark(enum.IntEnum):
    """The mark that an eager forward gives the Vigil (ForwardMark of replay_api.h)."""

    ENTRY = 0
    # The exit of a forward that returned.
    RETURNED = 1
    # The exit of a forward that raised an error.
    RAISED = 2
    # The end of the wrap of a model, so its number can go to another model.
    FORGOTTEN = 3


# The bit in the word of an exit that says that nobody reads the ops after it (OpsAfterExit of replay_api.h).
OPS_AFTER_EXIT_UNREAD = 4

# The bit in the word of an entry that lets the Vigil compare the storages that the forward reads with those of its
# region (OutputWatch of replay_api.h).
WATCHED_ENTRY = 4

# The most models of a session with a number of their own in the marks, which has eight bits.  Each model past them is
# refused, and all of these share the number after the last one.
MOST_WRAPPED_MODELS = 255


# Each outcome at the index of its value, for the read of an outcome on each
# replayed forward with no enum lookup.  The values run from 0 with no gap.
REPLAY_OUTCOMES: tuple[ReplayOutcome, ...] = tuple(sorted(ReplayOutcome))

# What an op does that a replay cannot repeat, for each outcome of a prepare
# that names an op.  The same op refuses the next prepare for the same input too, so
# the wrap runs the calls with that input eagerly (RefusalReach).
REFUSED_OP_REASONS: dict[ReplayOutcome, str] = {
    ReplayOutcome.ARGUMENT_KIND: "has an argument or a result that a replay cannot give, such as a tensor that is not "
                                 "on the CPU",
    ReplayOutcome.HOST_READ: "reads a tensor value on the host, which can decide a branch or a number of the forward",
    ReplayOutcome.MUTATES_INPUT: "writes an argument, a parameter, a buffer or a tensor from data of Python in place",
    ReplayOutcome.RANDOM: "draws random numbers",
    ReplayOutcome.DYNAMIC_SHAPE: "gives a result whose sizes depend on the values of its input, and the forward can "
                                 "read such a size as a number",
    ReplayOutcome.HIDDEN_TENSOR: "has more than 32 inputs and results, which a replay does not take, or an argument that "
                                 "can hold a tensor that the record does not name, such as a storage",
    ReplayOutcome.MISSING_KERNEL: "has no kernel and no fallback at a key of the dispatcher where PyTorch gives each op "
                                  "one, so a replay cannot see a kernel that a library registers there",
}
# The ones that the ops of a region alone decide, so the session knows them before the forward runs
# (_DispatchLib.replay_scan).  The draws of the forward, the kernels of the process and the tensors of the call have a
# part in the other ones.
OUTCOMES_OF_REGION = frozenset({ReplayOutcome.HOST_READ, ReplayOutcome.MUTATES_INPUT, ReplayOutcome.DYNAMIC_SHAPE})


class PrepareResult(NamedTuple):
    """The result of one prepare of a replay (_DispatchLib.replay_prepare).

    Attributes:
        outcome: The outcome of the prepare
        refused_op: The name of the op that an outcome of REFUSED_OP_REASONS
            refuses, such as "aten::_local_scalar_dense", or None for each
            other outcome and for an op with no name
        op_index: The index of the refused op in the region, or of the class in
            the types of the pins for SILENT_TYPE, or 0
        can_draw: True for a plan with an op that can draw random numbers, such
            as an attention with a dropout of 0
        plan: The plan of the replay module, or None for an outcome other than
            DONE.  The plan ends with this object
    """

    outcome: ReplayOutcome
    refused_op: str | None
    op_index: int
    can_draw: bool
    plan: Any


def run_uncollected(step: Callable[..., Any], *args: Any) -> Any:
    """Run a step of the session with no garbage collection of Python inside of it, and give its result.

    A step such as the walk of the pins makes some ten thousand objects that live on, so Python would collect many times
    inside of one call of the program.  One of these collections can look at each object of the process.  The step frees
    what it drops by its counts, so nothing piles up.  Its bounds hold its memory (ReplayPins).

    The young garbage of the program goes before the step, so its finalizers write no state that the step read.  When the
    step leaves more than a small part of the objects that make a collection due, the end collects the young objects alone.
    Else the trace of the forward after the step makes the other ones, and the collection that starts there can be a full
    one too.  A full one looks at each object of the process, which takes 200 ms beside a library such as transformers.

    The end stands in this function and in no context manager, because a signal handler can raise an error at the start of
    a function.  The collector is on after it only when it was on before.  A finalizer that turns it off finds it off.  A
    thread that turns it off in the time of the step finds it on again, because nothing tells that call.
    """
    if gc.isenabled():
        gc.collect(0)
    is_on, is_due = gc.isenabled(), False
    try:
        gc.disable()
        return step(*args)
    finally:
        try:
            is_due = is_on and gc.get_count()[0] > gc.get_threshold()[0] // 4 > 0
        finally:
            if is_on:
                gc.enable()
        if is_due:
            gc.collect(0)


def read_generator() -> torch.Tensor:
    """Return a copy of the state of the default generator of the CPU.

    PyTorch holds the lock of the generator for the read, and the read runs no
    op, so no session records it.
    """
    return torch.default_generator.get_state()


class GeneratorLoan:
    """The default generator of the CPU across the replay of a follow.

    The end of the loan puts back the state of its start, also after an error.
    So the eager forward of the follow starts from the state of the replay.  A
    loan that is not open does nothing.

    Attributes:
        left: The state in which the body left the generator, or None before
            the end of the loan and for a loan that is not open
    """

    __slots__ = ("_before", "_is_open", "left")

    def __init__(self, is_open: bool) -> None:
        """Keep whether the loan is open."""
        self._is_open = is_open
        self._before: torch.Tensor | None = None
        self.left: torch.Tensor | None = None

    def __enter__(self) -> "GeneratorLoan":
        """Keep the state of the generator."""
        if self._is_open:
            self._before = read_generator()
        return self

    def __exit__(self, *_error: object) -> None:
        """Keep the state that the body left, and put the state of the start back."""
        if self._before is not None:
            self.left = read_generator()
            torch.default_generator.set_state(self._before)


# The sampled follows in a row that diverge before the wrap runs the module
# eagerly for the rest of the session.  Each divergence drops the plan, so a
# module whose forward keeps changing would otherwise run an eager forward, a
# replay and a compare at each call.
FOLLOW_DIVERGENCES_TO_EAGER = 3

# The prepares in a row with the outcome OUTPUT for one input before the wrap runs
# the calls with that input eagerly (InputHistory).  A forward that returns a view of its
# argument returns one at each such call, and each verify of it would cost a traced
# forward.
UNKNOWN_RESULTS_TO_EAGER = 3

# The recorded calls with one input that came alone between two calls with one other
# input, before the session leaves out the next one (InputHistory).  A region needs two
# calls in a row, so an input that comes alone forms none.  Each recorded call of it
# takes the region from the model, and the next usual calls then run eagerly up to a
# new plan.
ROWS_OF_ONE_TO_ALONE = 3

# The most recorded calls of one try of a refused input (InputHistory): two that
# form a region, one that verifies, and one more for a background thread that gives
# the region late.
TRY_CALLS = 4

# The calls in a row before the log names a reason that can pass, such as a
# region that is new, and the calls before it names a session with no region.
# The background thread builds a region some time after the ops of it repeat.
CALLS_TO_REASON = 16
CALLS_TO_NO_REGION = 1024

# The error of a flush whose ops no background thread processes.
FLUSH_NOT_COMPLETE = ("the background thread of the Vigil did not complete the flush: it stopped, the host refused it "
                      "memory, or this process is a child of a fork, where it does not run")

# The end of the reason of a model past the most models or plans.
MODELS_ARE_FULL = "which is the most, so end the wrap of one (disable_region_replay) and wrap this model again"

# The most calls from one verify to the next one (VerifyPace).
CALLS_BETWEEN_VERIFIES = 1024
# The regions of a model that have a count of their own there, and the key of the
# count that the other ones share, which is the content hash of no region.
REGIONS_WITH_A_PACE = 16
OTHER_REGIONS = -1

# The lost walks after which the session keeps no walk of the model (KeptWalk).  One of them can come from a library that
# makes a table at its first use.
LOST_WALKS = 2

# The most calls from one try of a refused input to the next one (InputHistory).
# A try costs a traced forward and a prepare, about as much as 70 calls of a small
# model.  So the tries of a model that is always refused cost less than 1% of its
# time.
CALLS_BETWEEN_TRIES = 16384

# A model with this count of refused inputs and no answer of a plan runs eagerly for
# the rest of the session.  Each refused input cost one traced forward or more, and
# gave nothing, so the next one would likely cost the same.
MOST_REFUSED_INPUTS = 8

# The last inputs of a model that have a record (InputHistory).  A program has few
# shapes that each come back: the usual batch, the last batch of an epoch, one input
# of a check, and some lengths of a sequence.
INPUTS_WITH_A_RECORD = 16
# The most inputs that a model remembers as traced (RegionInputs).  A forgotten one gets one more trace.
INPUTS_WITH_A_TRACE = 1024


class EagerReason(NamedTuple):
    """Why a call runs eagerly: a sentence with no period, and the calls in a row of it before the log names it."""

    text: str
    after: int = 1


# The reasons of EagerReasons.  A name in uppercase letters is an outcome of a
# prepare or of a replay (ReplayOutcome) that names no op.
EAGER_REASONS: dict[str, EagerReason] = {
    "grad mode": EagerReason("grad mode is on, and a replay keeps no autograd graph. A call under torch.no_grad() can "
                             "replay"),
    "other thread": EagerReason("a call runs on another thread than the one that opened the session, and only that "
                                "thread replays"),
    "autocast": EagerReason("autocast is on"),
    "function mode": EagerReason("a mode of the functions of torch is on, such as a default device"),
    "dispatch state": EagerReason("a mode of the dispatcher, a transform such as vmap, a tracer or another default "
                                  "element type is on"),
    "argument": EagerReason(f"an argument is no plain tensor and no constant, such as a list, a named tuple or a tensor of a "
                            f"subclass, or the calls pass another constant each time, or more than {MOST_FORMS} sets of "
                            f"names and constants"),
    "numbers": EagerReason(f"the session replays {MOST_WRAPPED_MODELS} other models and sets of names and constants"),
    "pause": EagerReason("no replay answered the calls before it with the same names"),
    "tensor class": EagerReason("a tensor argument has a subclass of torch.Tensor as its class, or it holds an "
                                "attribute"),
    "subclass": EagerReason("a parameter or a buffer has a subclass of torch.Tensor as its class"),
    "known argument": EagerReason("an argument is a tensor that the forward knows, such as a buffer of the model, and "
                                  "the forward can compare the two"),
    "hooks": EagerReason("a hook runs on the model or on one of its modules, and a replay runs no hook"),
    "recorder": EagerReason("another trace of Python code runs, such as a debugger or a coverage tool, and the forward "
                            "computes a name for getattr", CALLS_TO_REASON),
    "getattr": EagerReason("the forward computes another name for getattr in each call", CALLS_TO_REASON),
    "unknown code": EagerReason("the forward runs other code in each call, and the walk of its Python state takes only the "
                                "code that an earlier call ran", CALLS_TO_REASON),
    "state of a library": EagerReason("the forward runs other code of a library in each call, and that code reads a dict, a "
                                      "list or an object that the library holds. The walk of the Python state takes only "
                                      "what the code of an earlier call read", CALLS_TO_REASON),
    "missed names": EagerReason("a class of tensors came into the process during the forward, or code changed how "
                                "Python reads a tensor, so the session did not see each name that the forward asks of "
                                "its tensors", CALLS_TO_REASON),
    "no region": EagerReason("the session still has no compiled region of this model. A region needs calls that run the "
                             "same ops. The count lost_forwards of the status tells how many calls came too fast one "
                             "after the other while the program could not pause for the recording",
                             CALLS_TO_NO_REGION),
    "too long": EagerReason("the forward runs more ops than a region holds, which is about 262,000. A part of the "
                            "forward, such as the module of one step of a loop, can replay when enable_region_replay "
                            "gets that module", CALLS_TO_REASON),
    "refused ops": EagerReason("the recording had no room for an op of the call, and a region holds each op of a call. "
                               "The program pauses for room, unless CRUCIBLE_RECORDING_PAUSE_MS is 0 or a pause "
                               "reached its limit. The counts ring_drops, metalog_refused_ops and "
                               "metalog_refused_tails of the status name the full buffer, and iterations_left_out "
                               "counts the calls that the recording left out as a whole", CALLS_TO_REASON),
    "past the log": EagerReason("the tensors of the ops of the forward need more records than the recording holds, "
                                "which is about 1,048,000. A part of the forward, such as one module, can replay when "
                                "enable_region_replay gets that module", CALLS_TO_REASON),
    "other ops": EagerReason("one call is not one iteration of the recorded region. The calls have different sizes, "
                             "run different ops or read their tensors in different ways, and a session replays calls "
                             "of one size and one sequence of ops that come in a row",
                             CALLS_TO_REASON),
    # Most of these calls take the short way of the wrap, which counts none of them here.
    "alone": EagerReason("a call has another input than the usual calls and comes alone between them, so it forms no "
                         "region, and the session leaves it out. The usual calls can still replay"),
    "own error": EagerReason("a step of the session itself raised an error, which the log holds", CALLS_TO_REASON),
    "NO_REGION": EagerReason("the compiled region has no memory plan", CALLS_TO_REASON),
    "BINDING": EagerReason("a tensor of the call has other sizes, another storage or another view than the recorded "
                           "one, or the forward reads a tensor that is no parameter, no buffer and no argument",
                           CALLS_TO_REASON),
    "PHASE": EagerReason("the calls are a part of a training loop, whose region holds the ops of each iteration",
                         CALLS_TO_REASON),
    "STALE": EagerReason("the state that the forward reads changes between the calls, such as an attribute of a "
                         "module, a hook or a global", CALLS_TO_REASON),
    "DISPATCH_STATE": EagerReason("inference mode, the default element type, the rounding or the flush of subnormal "
                                  "numbers changes between the calls", CALLS_TO_REASON),
    "AMBIGUOUS": EagerReason("two tensors of the call share one storage", CALLS_TO_REASON),
}


class LastForward(enum.IntEnum):
    """What the recording holds of the last forward with an exit (CRUCIBLE_FORWARD_* of vessel_api.h)."""

    # Each op of the forward.
    WHOLE = 0
    # The forward has more ops than a region holds.
    TOO_LONG = 1
    # The recording refused an op of the forward, or it left the forward out.
    REFUSED_OPS = 2
    # The forward has more records than the log holds for one iteration.
    PAST_LOG = 3


# The name in EAGER_REASONS of each value of LastForward, at the place of the value.  An eager call reads
# one field of the status here, because each read of a ctypes field costs some hundred instructions.
_REASONS_OF_FORWARD: tuple[str | None, ...] = (None, "too long", "refused ops", "past the log")


def reason_of_recording(status: CrucibleStatus) -> str | None:
    """Return the reason why the recording of the last forward gives no region.

    Args:
        status: The status of the Vigil after the exit of the forward

    Returns:
        A name of EAGER_REASONS, or None for a recording that holds each op of a forward that a region can hold
    """
    return _REASONS_OF_FORWARD[status.last_forward]


# The share of the time of a session that the pauses of the recording can take with no line in the log.
QUIET_PAUSE_SHARE = 0.01


def recording_notes_of(status: CrucibleStatus, seconds: float) -> dict[str, str]:
    """Return the lines about the recording that the user of a session must know, each under its name.

    Args:
        status: The status of the Vigil
        seconds: The time since the open of the session

    Returns:
        "pauses" when the pauses took more than QUIET_PAUSE_SHARE of the time, "limit" when a pause ended with no
        room, "past log" when an iteration has more records than the log holds, and "threads" when another thread ran
        ops of the session
    """
    notes: dict[str, str] = {}
    paused = status.recording_pause_ns / 1e9
    if paused > QUIET_PAUSE_SHARE * seconds:
        times = "1 time" if status.recording_pauses == 1 else f"{status.recording_pauses} times"
        notes["pauses"] = (f"The recording paused the program {times}, {paused:.2f} s in total. This ends when the "
                           f"replay starts. {RECORDING_PAUSE_VARIABLE}=0 turns the pauses off.")
    if status.limited_pauses != 0:
        notes["limit"] = (f"The recording found no room in a pause of {status.longest_pause_ns / 1e9:.2f} s, so it "
                          f"lost ops, and their iterations give no region. {RECORDING_PAUSE_VARIABLE} gives the "
                          f"longest pause in milliseconds.")
    if status.iterations_past_log != 0:
        notes["past log"] = ("An iteration has more records than the recording holds, so it gives no region and "
                             "runs eagerly. A part of the iteration, such as one module, can replay when "
                             "enable_region_replay gets that module.")
    if status.foreign_ops != 0:
        notes["threads"] = (f"Another thread ran {status.foreign_ops} ops of the session. They ran eagerly, and the "
                            f"recording does not hold them.")
    return notes


class RecordingNotes:
    """The lines about the recording of one session in the log, each one time (recording_notes_of)."""

    def __init__(self) -> None:
        """Start the time of the session."""
        self._start = time.monotonic()
        self._told: set[str] = set()

    def tell(self, status: CrucibleStatus) -> None:
        """Write each line that the status asks for and that this session did not write."""
        for name, text in recording_notes_of(status, time.monotonic() - self._start).items():
            if name not in self._told:
                self._told.add(name)
                log.warning("[crucible] %s", text)


class EagerReasons:
    """The reasons why the calls of one model run eagerly: a count of each, and one warning for each.

    A model with no replay gives the right results, so only the log can show
    that it runs with no gain.  Each reason writes one warning for a session.

    Attributes:
        counts: The calls that each reason sent to the eager forward, for each name of EAGER_REASONS
    """

    def __init__(self, model_name: str, counts: dict[str, int]) -> None:
        """Count the reasons of the model with the class name model_name in counts."""
        self.counts = counts
        self._model_name = model_name
        # The calls in a row of all the reasons with one count to the warning
        # (EagerReason.after), because a loop can mix two of them.
        self._in_row: dict[int, int] = {}
        self._told: set[str] = set()

    def note(self, name: str, is_verify: bool = True) -> None:
        """Count a call that runs eagerly for the reason with this name of EAGER_REASONS, and write its warning one
        time.

        Args:
            name: The name of the reason
            is_verify: True for a reason that a verify found, so the session looks for it again at the pace of
                VerifyPace.  False for one that each call tests

        Raises:
            KeyError: If EAGER_REASONS has no such name
        """
        reason = EAGER_REASONS[name]
        self.counts[name] = self.counts.get(name, 0) + 1
        in_row = self._in_row.get(reason.after, 0) + 1
        self._in_row[reason.after] = in_row
        if in_row >= reason.after and name not in self._told:
            self._told.add(name)
            pace = (f". While no plan answers a call, the session tries again less and less often, up to one time in "
                    f"{CALLS_BETWEEN_VERIFIES} calls") if is_verify else ""
            log.warning("calls of %s get no replay and run eagerly: %s%s (enable_region_replay)", self._model_name,
                        reason.text, pace)

    def note_answered(self) -> None:
        """Start each count of calls in a row again, after a plan that answered calls."""
        self._in_row.clear()


class VerifyPace:
    """The calls of one model that try to get a plan (the verify of enable_region_replay).

    A verify traces the forward and walks its state, which takes many times
    the time of a small forward.  So after CALLS_TO_REASON verifies in a row
    with no plan that answered a call, each further one waits two times as
    many calls as the last one, up to CALLS_BETWEEN_VERIFIES.

    Each region has a count of its own.  The sizes of a model can take turns,
    and then its regions come back in turn too.  So a region that comes back goes
    on with its count, and a region that the model never had starts one.  The
    regions past REGIONS_WITH_A_PACE share one count.

    The most verifies: a count gives CALLS_TO_REASON + 10 verifies in its first
    2,000 calls, and then one in CALLS_BETWEEN_VERIFIES calls.  So a model with N
    sizes in turn and no plan verifies at most 26 * N + calls / 1024 times, and at
    most 442 + calls / 1024 times for any count of sizes.

    A model whose cause goes away replays again after at most as many calls of
    its region as this region ran without a plan, and after at most
    CALLS_BETWEEN_VERIFIES.  A plan that answers calls is no matter of this pace:
    ReplayFollow bounds the calls up to the next check of it.
    """

    def __init__(self) -> None:
        """Let the first calls verify."""
        # The verifies and the calls to skip of each region, and the key of the last call.
        self._counts: dict[int, tuple[int, int]] = {}
        self._last_key = OTHER_REGIONS

    def _key_of(self, region: int) -> int:
        """The key of the count of a region, which is its own one while there is room."""
        has_own = region in self._counts or len(self._counts) < REGIONS_WITH_A_PACE
        return region if has_own else OTHER_REGIONS

    def should_verify(self, region: int) -> bool:
        """Count a call with no plan under the region with this content hash, and tell whether it verifies."""
        key = self._last_key = self._key_of(region)
        verifies, to_skip = self._counts.get(key, (0, 0))
        if to_skip > 0:
            self._counts[key] = verifies, to_skip - 1
            return False
        # The gap to the next verify: 1 for the first ones, then 2, 4 and so on.
        doublings = min(max(verifies + 1 - CALLS_TO_REASON, 0), CALLS_BETWEEN_VERIFIES.bit_length() - 1)
        self._counts[key] = verifies + 1, 2 ** doublings - 1
        return True

    def note_answered(self, region: int) -> None:
        """Let the next calls under a region verify again, after a plan of it that answered calls."""
        self._counts.pop(self._key_of(region), None)

    def leave_out(self, calls: int) -> None:
        """Take calls to come that this pace does not see from the wait of the region of the last call."""
        verifies, to_skip = self._counts.get(self._last_key, (0, 0))
        if to_skip > 0:
            self._counts[self._last_key] = verifies, max(to_skip - calls, 0)


class RegionInputs:
    """The inputs whose calls ran one iteration of a region, for the last regions of one model.

    The first call of a row comes while the region of the row before stands.  The
    region holds the sizes of its tensors, so a call with another input runs no
    iteration of it, and a verify of that call can only find other ops.  It would
    cost a traced forward, and it would count for a region whose own calls then
    wait longer (VerifyPace).  So such a call runs with no trace.

    But the first call of an input verifies under any region.  Only a trace sees that
    its forward writes a state of the program, and that refuses the input alone.
    With no such trace, the rows of the input would take the region of the other
    inputs again and again.  These first traces count for no region, and they have a
    pace of their own, because each call of a program can have another size.

    The record can also hold two calls with one size side by side when the calls between
    them ran with no record.  They form a region that no row of the program runs.  So under
    a region with no known input, only a call of a row verifies, and a first trace needs a
    row right before it (InputHistory).  A program that gives another size in each call has
    no row, and it never pays for a trace.

    Two inputs can run one region, when only an argument that no op reads
    differs.  The Vigil counts the iterations of each recorded call, so the first
    call of the second input shows that, and the next ones verify.
    """

    def __init__(self) -> None:
        """Start with no region and no traced input."""
        self._inputs: dict[int, set[int]] = {}
        self._traced: dict[int, None] = {}
        self._pace = VerifyPace()

    def can_run(self, region: int, call_input: int, is_in_row: bool) -> bool:
        """True when a call with an input can run one iteration of the region with this content hash, as far as the
        calls before tell.  A region with INPUTS_WITH_A_RECORD inputs keeps no more, so it takes each one.  A region
        with no known input takes only a call of a row (InputHistory.is_in_row)."""
        known = self._inputs.get(region)
        return is_in_row if known is None else call_input in known or len(known) >= INPUTS_WITH_A_RECORD

    def is_known(self, region: int) -> bool:
        """True for a region with a call that ran one iteration of it."""
        return region in self._inputs

    def should_trace(self, call_input: int) -> bool:
        """True when a call with an input verifies although it cannot run the region: no trace saw the input so far."""
        return call_input not in self._traced and self._pace.should_verify(0)

    def note_trace(self, call_input: int) -> None:
        """Keep the input of a call that runs under a trace.  A new input can take the place of the oldest one."""
        if call_input not in self._traced and len(self._traced) >= INPUTS_WITH_A_TRACE:
            del self._traced[next(iter(self._traced))]
        self._traced[call_input] = None

    def note_iteration(self, region: int, call_input: int) -> None:
        """Keep the input of a call that ran one iteration of a region.  A new region can take the place of the
        oldest one."""
        known = self._inputs.get(region)
        if known is None:
            if len(self._inputs) >= REGIONS_WITH_A_PACE:
                del self._inputs[next(iter(self._inputs))]
            known = self._inputs[region] = set()
        if len(known) < INPUTS_WITH_A_RECORD:
            known.add(call_input)


class KeptWalk:
    """The walk of the last try of a plan, for the next try of the same model (ReplayPins.go_on).

    A walk reads the Python state of a model, which takes some 60 ms for a model of a library such as transformers.  A try
    that gives no plan tells what more to read, and a walk with many steps takes more than one call.  So the walk lives on up
    to the next try.  A plan of the replay module that answers no call watches all that the walk read
    (ReplayPins.walked_state), and a write of it ends the walk.

    Each call before a plan is one that the plan could answer.  So a walk takes a call with no trace only in the place of a
    try that would tell one kind of fact and give no plan.  The first forward of a large model tells these kinds at once
    (note_first_forward), and each of them gives one such call (spare_calls).  Each other walk runs to its end in one call.

    This is for the first plan of a model alone.  A later one finds each kind known, so the session keeps no walk after the
    first plan.  The same holds after LOST_WALKS lost walks, for a program that writes the state before each plan.

    The model holds the walk through its forward, and the walk holds the model.  The garbage collector sees this cycle, also
    through the plan.

    Attributes:
        keeps_walks: False once the session keeps no walk of the model any more
        is_split: True when the last call left a part of its walk or its trace for the next call
        spare_calls: The calls that can walk a part of the state with no trace
        library_code: The code of a library that the first forward of a large model ran (Told)
    """

    __slots__ = ("keeps_walks", "is_split", "spare_calls", "library_code", "_lost", "_pins", "_watch")

    def __init__(self) -> None:
        """Start with no walk."""
        self.keeps_walks, self.is_split = True, False
        self.spare_calls, self._lost = 0, 0
        self.library_code: dict[types.CodeType, dict[str, Any]] = {}
        self._pins: ReplayPins | None = None
        self._watch: Any = None

    @property
    def most(self) -> int | None:
        """The most steps of the walk of the next try in one call, or None for a walk up to its end."""
        return STEPS_OF_CALL if self.spare_calls > 0 else None

    def note_first_forward(self, trace: ForwardTrace, has_readers: bool, misses_names: bool) -> None:
        """Take what the first forward of a large model told: whether code of a library read a state that no walk follows yet,
        and whether the forward computes a name for getattr or reads a whole namespace."""
        if self.keeps_walks:
            self.library_code, self.spare_calls = library_code_of(trace), int(has_readers) + int(misses_names)

    def put(self, pins: ReplayPins, state_log: StateLog, module: Any, handle: int, is_split: bool = False) -> None:
        """Keep the walk of pins, when nothing wrote what it read since the start of the log of this try.  The watch starts
        before the end of the log, so no write is without one of the two."""
        if not self.keeps_walks:
            return
        self.spare_calls -= is_split
        state = pins.walked_state()
        watch = None if state is None else module.keep(handle, state)
        has_each = state_log.end()
        if watch is None or not has_each or touches(state_log.writes(), state):
            self._note_loss()
        else:
            self._pins, self._watch, self.is_split = pins, watch, is_split

    def take(self, module: Any, session_hooks: frozenset[int]) -> ReplayPins | None:
        """Give the walk back when what it read is as it was, and keep none.  The caller opened the log of its try before,
        and the log hears each object of the walk after the end of the watch too (release_watch of replay_module.cpp)."""
        pins, watch = self._pins, self._watch
        self.clear()
        if watch is None:
            return None
        if pins.session_hooks == session_hooks and module.holds(watch):
            return pins
        self._note_loss()
        return None

    def end(self) -> None:
        """Keep no walk any more, as after the first plan of the model."""
        self.clear()
        self.keeps_walks, self.spare_calls, self.library_code = False, 0, {}

    def _note_loss(self) -> None:
        """Count a walk that a write ended or that nothing can watch."""
        self._lost += 1
        if self._lost == LOST_WALKS:
            self.end()

    def clear(self) -> None:
        """Keep no walk, and end its watch."""
        self._pins, self._watch, self.is_split = None, None, False


class InputRecord:
    """What the calls with one input showed (InputHistory).

    Attributes:
        unknown_results: The prepares in a row with the outcome OUTPUT
        to_skip: The calls of a refused input up to its next try
        left_out: The calls that the session left out since the last wrong guess
    """

    __slots__ = ("unknown_results", "to_skip", "left_out", "_was_refused", "_distance", "_tried", "_rows_of_one",
                 "_needed")

    def __init__(self) -> None:
        """Start with no refusal and no row."""
        self.unknown_results = 0
        self.to_skip = 0
        self.left_out = 0
        self._was_refused = False
        # The calls from one try to the next one after a refusal, or 0 with no refusal, and the calls that a try took.
        self._distance = 0
        self._tried = 0
        # The rows of one call, one after the other, and the count of them that leaves a call out.
        self._rows_of_one = 0
        self._needed = ROWS_OF_ONE_TO_ALONE

    @property
    def is_refused(self) -> bool:
        """True after a refusal, until a follow finds a good plan for this input."""
        return self._distance != 0

    def refuse(self) -> bool:
        """Put the next try two times as many calls away as the last one, at most CALLS_BETWEEN_TRIES.

        Returns:
            True for the first refusal of this input, also when a good plan lifted an earlier one
        """
        is_first, self._was_refused = not self._was_refused, True
        self._distance = min(max(2 * self._distance, 2), CALLS_BETWEEN_TRIES)
        self.to_skip = self._distance - 1
        self._tried = 0
        return is_first

    def should_try(self, is_next: bool) -> bool:
        """Count a call with a refused input, and tell whether the session records it as a part of a try.

        Only calls in a row form a region, so a try starts at a call whose
        input is the one of the call before.  It ends with the next refusal or
        with a good plan.  With neither, it ends after TRY_CALLS calls, or when
        another input comes between.

        Args:
            is_next: True when the call before had the same input
        """
        if self.to_skip > 0:
            self.to_skip -= 1
            return False
        if is_next and self._tried < TRY_CALLS:
            self._tried += 1
            return True
        if self._tried > 0:
            self.refuse()
        return False

    def note_split(self) -> None:
        """Take a call that walked a part of the state alone (KeptWalk) out of the count of the try."""
        self._tried = max(self._tried - 1, 0)

    def note_row_of_one(self) -> None:
        """Count a recorded call that came alone between two calls with one other input."""
        self._rows_of_one += 1

    def note_row(self) -> None:
        """Start the count again, after two calls in a row."""
        self._rows_of_one = 0

    def comes_alone(self) -> bool:
        """Tell whether the last rows of this input say that the next call comes alone too, and count the call as left
        out then."""
        if self._rows_of_one < self._needed:
            return False
        self.left_out += 1
        return True

    def note_wrong_guess(self) -> None:
        """Start the rows again, after a call that was left out and that began a row.

        A wrong guess costs one call, and a right one saves the calls up to
        the next plan of the model.  When no right one came before, the next
        guess needs two times as many rows, so an order of calls that defeats
        the guess costs few calls.
        """
        if self.left_out < 2:
            self._needed *= 2
        self._rows_of_one = self.left_out = 0

    def note_good_plan(self) -> None:
        """Lift the refusal, after a follow that says nothing against the plan of this input."""
        self._distance = self.to_skip = self._tried = self.unknown_results = 0


class InputHistory:
    """The inputs of the last calls of one model: which ones a replay refused, and which ones come alone.

    The input of a call is the shape and the element type of each argument, as
    one word that input_of of the replay module gives.

    A refused input runs the forward alone, with no record.  A forward can run
    other ops for another input, such as a mask for a short batch, so a refusal
    stops the calls with its input only (RefusalReach).  They try again after 2,
    4, 8 and so on of them, up to CALLS_BETWEEN_TRIES.  A try takes one call when
    the model has a region of these ops, and at most TRY_CALLS.  So an input whose
    reason goes away waits for its next try at most two more calls than it ran
    before, and never more than CALLS_BETWEEN_TRIES calls.

    An input that comes alone between the calls with another one forms no region.
    But the record of such a call takes the region from the model, and the usual
    calls run eagerly up to a new plan.  So after ROWS_OF_ONE_TO_ALONE calls that
    each came alone, the session leaves the next one out, and the plan of the usual
    input stays.  A call counts only when the calls before and after it have one
    input.  In another order no usual input gains from the guess.  A second call in a
    row proves the guess wrong.  It is recorded at once, and the input starts again,
    so the guess cost one call.  The inputs with no record share one count: many
    lengths that each come one time are left out too.

    The last INPUTS_WITH_A_RECORD inputs have a record.  An older one takes the way
    of a new input again: a refused one costs one more verify, at the pace of its
    region (VerifyPace).

    A model whose usual input is refused must cost almost nothing.  So the wrap
    compares the input of each call with alone_input and takes one call from
    alone_record itself, and it calls no function of this class for that.  It does
    the same for a call that the plan of the usual input refuses, when that plan
    answered calls since last_calls.  Such a call is no second one in a row, so it
    starts no try and proves no guess wrong.

    The thread of the session is the one reader and writer.  A call of another
    thread can take one call from alone_record, and then the next try comes one
    call sooner.

    Attributes:
        alone_input: The input of the last call when that call ran alone, or -1.  No input is negative
        alone_record: The record that counts the calls with that input
        last_calls: The calls of the plan before the last call that no plan answered
        follows_row: True when the row before the last one had two calls or more
    """

    def __init__(self) -> None:
        """Start with no call."""
        # The record of each input, the last one that changed at the end, and the one that all other inputs share.
        self._records: dict[int, InputRecord] = {}
        self._strangers = InputRecord()
        self.alone_input = -1
        self.alone_record = self._strangers
        # The last row: the input of the last calls that the session recorded or that a plan answered, whether it is
        # one call so far, and the input of the row before it.
        self._row_input = -1
        self._is_row_of_one = True
        self._input_before = -1
        self.follows_row = False
        # True from a pause with no row up to the next recorded call (leave_out).
        self._waits_for_row = False
        # The input of the last call that no plan answered.
        self._last_input = -1
        self.last_calls = 0
        self._refused_inputs = 0
        self._has_answered = False

    def record_of(self, call_input: int) -> InputRecord:
        """The record of an input as the last one that changed, a new one for an input with none.  A new one can take the
        place of the oldest."""
        record = self._records.pop(call_input, None)
        if record is None:
            record = InputRecord()
            if len(self._records) >= INPUTS_WITH_A_RECORD:
                del self._records[next(iter(self._records))]
        self._records[call_input] = record
        return record

    def should_run_alone(self, call_input: int, calls: int) -> bool:
        """Take a call that no plan answers, and tell whether the forward runs alone, with no record.

        Args:
            call_input: The input of the call
            calls: The calls since the prepare of the plan, which tell whether a plan answered calls in between
        """
        is_next = call_input == (self._last_input if calls == self.last_calls else self._row_input)
        self._last_input, self.last_calls = call_input, calls
        self.alone_input = -1
        record = self._records.get(call_input)
        if record is not None and record.is_refused:
            if not record.should_try(is_next):
                self.alone_input, self.alone_record = call_input, record
                return True
        elif self._waits_for_row:
            if not is_next:
                self.alone_record = self._strangers
                return True
        elif call_input != self._row_input:
            guess = self._strangers if record is None else record
            if is_next:
                # The call before was left out.
                guess.note_wrong_guess()
            elif guess.comes_alone():
                self.alone_input, self.alone_record = call_input, guess
                return True
        self._note_recorded(call_input, is_next)
        # The verify of a recorded call starts the count of the calls again.
        self.last_calls = 0
        return False

    def leave_out(self, calls: int) -> bool:
        """Take calls to come that the history does not see from the wait of the last input that ran alone.

        A row of two calls or more goes on after them.  With no such row, the program
        gives another input in each call.  Then the next call runs alone, and the session
        records again from the first call on that has the input of the one before.

        Returns:
            True when no row goes on
        """
        self.alone_record.to_skip = max(self.alone_record.to_skip - calls, 0)
        if self._is_row_of_one:
            self._row_input = self._last_input = -1
            self._waits_for_row = True
        return self._is_row_of_one

    def _note_recorded(self, call_input: int, is_next: bool) -> None:
        """Take a call that the session records into the last row, or start a row with it."""
        self._waits_for_row = False
        if call_input == self._row_input:
            is_next = True
        else:
            if self._is_row_of_one and call_input == self._input_before:
                if self._row_input not in self._records:
                    self._strangers.note_row_of_one()
                self.record_of(self._row_input).note_row_of_one()
            self.follows_row = not self._is_row_of_one
            self._input_before, self._row_input, self._is_row_of_one = self._row_input, call_input, True
        if is_next and self._is_row_of_one:
            self._is_row_of_one = False
            self._records.get(call_input, self._strangers).note_row()

    def is_in_row(self, call_input: int) -> bool:
        """True when the last recorded or answered calls, with the one that runs now, are two or more with this input."""
        return call_input == self._row_input and not self._is_row_of_one

    def is_refused(self, call_input: int) -> bool:
        """True for an input with a refusal, whose recorded calls are the ones of a try."""
        record = self._records.get(call_input)
        return record is not None and record.is_refused

    def refuse(self, call_input: int) -> bool:
        """Refuse an input, and tell whether the log names it: at the first refusal of an input, and for the first
        MOST_REFUSED_INPUTS ones."""
        is_first = self.record_of(call_input).refuse()
        self._refused_inputs += is_first
        return is_first and self._refused_inputs <= MOST_REFUSED_INPUTS

    def note_split(self, call_input: int) -> None:
        """Let the try of a refused input take one more call, after one that walked a part of the state alone."""
        record = self._records.get(call_input)
        if record is not None:
            record.note_split()

    def note_answered(self) -> None:
        """Keep the model for good, after a plan that answered calls."""
        self._has_answered = True

    def note_known_result(self, call_input: int) -> None:
        """Start the count of the unknown results of an input again, after a prepare that knew the result."""
        record = self._records.get(call_input)
        if record is not None:
            record.unknown_results = 0

    def note_good_follow(self, call_input: int) -> None:
        """Keep an input as a good one, after a follow that says nothing against its plan."""
        self.record_of(call_input).note_good_plan()

    def ends_model(self) -> bool:
        """True after MOST_REFUSED_INPUTS refused inputs when no plan of the model ever answered a call."""
        return not self._has_answered and self._refused_inputs >= MOST_REFUSED_INPUTS


def sizes_of(args: tuple[Any, ...]) -> str:
    """The sizes of the tensor arguments of a call, for a text of the log.

    A nested tensor has no plain shape, and PyTorch raises an error for a read of it.
    """
    texts = []
    for argument in args:
        try:
            texts.append(str(list(argument.shape)))
        except RuntimeError:
            texts.append("of a tensor with no plain shape")
    return ", ".join(texts) or "of no argument"


def reason_of_mode() -> str:
    """The name of the reason why the ops of the thread are not plain, for EagerReasons.note."""
    if torch.is_autocast_enabled("cpu"):
        return "autocast"
    return "function mode" if torch._C._len_torch_function_stack() > 0 else "dispatch state"


def reason_of_arguments(args: tuple[Any, ...]) -> str:
    """The name of the reason why an argument is not plain, for EagerReasons.note.  Linear in the arguments."""
    are_tensors = all(issubclass(type(argument), torch.Tensor) for argument in args)
    return "tensor class" if are_tensors else "argument"


class SessionForward:
    """The forward that a session puts into the __dict__ of a model, over the forward that the model had.

    A copy of the model takes over the __dict__, and the entry of the session
    must not go with it, because it runs the original.  copy.copy,
    copy.deepcopy, pickle and torch.save ask copyreg for the parts of an object
    of a class.  So the class of the model has reduce_model there while a
    session forward stands on a model of it, and a copy gets the forward that
    the model has outside each session.

    A class with a __deepcopy__ of its own does not ask copyreg.  For a model of
    such a class the entry is a bound method, which copy.deepcopy binds to the
    copy.  So the function of the method knows the module that the program
    calls, and it gives a copy to run_copy.  Each other model gets the function
    itself, because PyTorch calls a function faster than a bound method.  A
    __copy__ that takes over the __dict__ as it is keeps the entry, and such a
    copy runs the original.

    nn.DataParallel takes over the __dict__ of the model as it is for each
    replica, through a method of the model.  So the model has an entry in the
    place of that method too, which gives the replica the forward of outside a
    session (replicate).

    One thread of the process holds each live session (crucible_create), so the
    table of the classes needs no lock.

    The model owns its session forward, through the two entries in its
    __dict__, and the session holds it weakly.  So a model that the program
    drops goes at the next garbage collection, with its weights and its plan,
    and the count of its class goes down then.

    Attributes:
        planned: The cell of the pins of the plan of a model of enable_region_replay, None with no plan, or None for a
            forward that replays nothing
        has_ended: The cell of True after the end of the wrap, which a kept forward of the session reads
        number: The number of a model of enable_region_replay in the marks of its forwards, or None
        is_of_form: True for the entry of the replay of a form (CallForm), which never stands in the model
        history: The inputs that a replay refused, and the ones that come alone
        pace: The calls that try to get a plan
        kept_walk: The walk of the last of these calls
    """

    # Each class with a session forward on a model of it: the count of these
    # forwards, and the function that the program gave copyreg for the class,
    # or None.
    _classes: dict[type, tuple[int, Callable[..., Any] | None]] = {}

    # The names of the entries of a session in the __dict__ of a model: the
    # forward, and the method that nn.DataParallel calls for a replica.
    _FORWARD = "forward"
    _REPLICATE = "_replicate_for_data_parallel"

    def __init__(self, model: "nn.Module", planned: "list[ReplayPins | None] | None" = None) -> None:
        """Keep the forward that the model has now."""
        self._model = weakref.ref(model)
        self.planned = planned
        self.has_ended: list[bool] = [False]
        self.number: int | None = None
        self._class = type(model)
        self._prior: Any = model.__dict__.get(self._FORWARD)
        self._prior_replicate: Any = model.__dict__.get(self._REPLICATE)
        self._entry: Any = None
        self._class_leave: Any = None
        self._forget: Any = None
        self._end_use: Callable[[], Any] = lambda: None
        self.is_of_form = False
        self.history, self.pace, self.kept_walk = InputHistory(), VerifyPace(), KeptWalk()

    def leave_out(self, calls: int) -> None:
        """Take calls that the replay does not see (CallForms.note_unanswered) from the wait up to its next try.

        The Vigil does not see them either.  With no row, a new use of the number keeps it
        from a region of one call before them and one after them, which the program never runs.
        """
        self.pace.leave_out(calls)
        if self.history.leave_out(calls):
            self._end_use()

    @property
    def model(self) -> "nn.Module | None":
        """The model of the session, or None after its end."""
        return self._model()

    def install(self, model: "nn.Module", forward: Any) -> None:
        """Make the function forward the forward of the model."""
        count, reduce_by_program = self._classes.get(self._class, (0, copyreg.dispatch_table.get(self._class)))
        self._classes[self._class] = (count + 1, reduce_by_program)
        copyreg.dispatch_table[self._class] = self.reduce_model
        self._class_leave = weakref.finalize(model, self._leave_class, self._class)
        self._class_leave.atexit = False

        def run(module: "nn.Module", /, *args: Any, **kwargs: Any) -> Any:
            """Run forward for the model, and the forward of outside a session for a copy of it."""
            return forward(*args, **kwargs) if module is model else self.run_copy(module, *args, **kwargs)

        def replicate(module: "nn.Module") -> Any:
            """A replica of module (replicate)."""
            return self.replicate(module)

        run.session_forward = forward.session_forward = self
        self._entry = forward if getattr(model, "__deepcopy__", None) is None else types.MethodType(run, model)
        model.__dict__[self._FORWARD] = self._entry
        model.__dict__[self._REPLICATE] = types.MethodType(replicate, model)

    def take_number(self, number: int, forget: Callable[[], Any]) -> None:
        """Keep the number of the model, and call forget at the end of the wrap or of the model, and at each pause
        (leave_out).

        forget holds no model.  The garbage collector can run it on any
        thread, so the Vigil can refuse it.  The next model with the number
        forgets the one before it for that reason (enable_region_replay).
        """
        self.number, self._end_use = number, forget
        self._forget = weakref.finalize(self.model, forget)
        self._forget.atexit = False

    def remove(self) -> None:
        """Give the model its forward back.  A forward that the program put over the entry of the session stays."""
        if self._forget is not None:
            self._forget()
        model = self.model
        if model is None or self.is_of_form:
            return
        entries = model.__dict__
        above = None
        entry = entries.get(self._FORWARD)
        while entry is not self._entry and (owner := getattr(entry, "session_forward", None)) is not None:
            above, entry = owner, owner._prior
        if entry is self._entry and above is not None:
            # Another session on the model began later and still runs.
            above._prior = self._prior
        elif entry is self._entry:
            self._set_forward(entries, self._prior)
        if getattr(entries.get(self._FORWARD), "session_forward", None) is None:
            entries.pop(self._REPLICATE, None)
        # The call runs the finalizer now, and the end of the model runs it no
        # second time.
        self._class_leave()

    @classmethod
    def _leave_class(cls, model_class: type) -> None:
        """Take one session forward off the count of a class, and take the class out of copyreg after the last one."""
        count, reduce_by_program = cls._classes.pop(model_class)
        if count > 1:
            cls._classes[model_class] = (count - 1, reduce_by_program)
        elif copyreg.dispatch_table.get(model_class) is cls.reduce_model:
            del copyreg.dispatch_table[model_class]
            if reduce_by_program is not None:
                copyreg.dispatch_table[model_class] = reduce_by_program

    @classmethod
    def _set_forward(cls, entries: dict[str, Any], forward: Any) -> None:
        """Put forward into the __dict__ of a module, or take the entry away for None."""
        entries.pop(cls._FORWARD, None)
        if forward is not None:
            entries[cls._FORWARD] = forward

    @classmethod
    def forward_outside(cls, model: "nn.Module") -> Any:
        """The forward in the __dict__ of the model outside each session, or None when the class gives it."""
        entry = model.__dict__.get(cls._FORWARD)
        while (owner := getattr(entry, "session_forward", None)) is not None:
            entry = owner._prior
        return entry

    @staticmethod
    def reduce_model(model: "nn.Module") -> Any:
        """The parts of the model for a copy and for a pickle (__reduce_ex__), with the forward of outside a session."""
        reduce_by_program = SessionForward._classes.get(type(model), (0, None))[1]
        parts = model.__reduce_ex__(4) if reduce_by_program is None else reduce_by_program(model)
        if not isinstance(parts, tuple) or len(parts) < 3 or not isinstance(parts[2], dict):
            return parts
        state = parts[2]
        if state.get(SessionForward._FORWARD) is not model.__dict__.get(SessionForward._FORWARD):
            return parts
        kept = {name: value for name, value in state.items() if name != SessionForward._REPLICATE}
        SessionForward._set_forward(kept, SessionForward.forward_outside(model))
        return *parts[:2], kept, *parts[3:]

    @staticmethod
    def replicate(model: "nn.Module") -> Any:
        """A replica of the model for nn.DataParallel, with the forward of outside a session."""
        replica = type(model)._replicate_for_data_parallel(model)
        replica.__dict__.pop(SessionForward._REPLICATE, None)
        SessionForward._set_forward(replica.__dict__, SessionForward.forward_outside(model))
        return replica

    def run_copy(self, module: "nn.Module", /, *args: Any, **kwargs: Any) -> Any:
        """Run module, a copy of the model by a __deepcopy__ of its class, with the forward of outside a session.

        Raises:
            RuntimeError: If the program put a forward on the model that belongs to no module, so no copy of it is known
        """
        outside = self.forward_outside(self.model)
        if outside is None:
            return type(module).forward(module, *args, **kwargs)
        if isinstance(outside, types.MethodType) and outside.__self__ is self.model:
            return outside.__func__(module, *args, **kwargs)
        raise RuntimeError(f"a copy of a model of the class {type(module).__name__} has no forward of its own: the "
                           f"program put a forward on the model, and the class copies itself. Put the forward on the "
                           f"copy, or copy the model outside the session")


@dataclasses.dataclass(frozen=True, slots=True)
class ReplayFollow:
    """The schedule of the sampled follow of a region replay (enable_region_replay).

    A follow replays the call through the plan, then runs it eagerly, and
    compares the two outputs bit for bit.  The eager result is the result of
    the call.  The pins watch each Python value that the forward reads, or
    they refuse the region (replay_pins.py), so a follow is a net under them
    and not a part of the contract.  A follow that diverges found a gap of the
    pins: the session counts it and logs it as an error, and the gap is a
    defect to report.
    A follow runs at each of the first `first` calls after a plan is built, and
    then at each call whose count since the build is a multiple of `every`.
    The schedule is a counter, so it is the same on each run.

    The proof of a plan: the first follows can all run on one input, and an
    input such as zeros can give equal bits for a wrong plan.  So the first
    call whose input bytes differ from those of the prepare is a follow too,
    whatever its place in the schedule (UNPROVEN).  Until then, each replay
    answers a call with the input bytes that the first follows compared.  Such
    a call compares its input bytes with a copy, up to the first difference.
    A proven plan holds no copy and compares no input.

    The window: a change that the pins miss gives a wrong replay result for at
    most every - 1 calls, until the next follow sees it.  The head of
    replay_module.cpp names the known gaps.  The follow then drops the plan,
    and no replay result returns until `first` follows of a new plan pass.

    The cost: a follow costs one replay, one eager forward with its record and
    one compare.  The REPLAY arm of mlp_infer in bench_e2e measured 0.8 % more
    for the mean of a call at an every of 256, 3.2 % at 64 and 13 % at 16,
    against no follow.  The p50 of a call does not change.

    The tail: at the preset every of 128, 0.8 % of the calls are follows, and
    they are the slowest calls of a loop.  In an evaluation loop with a small
    model, a follow took 4 to 5 times the p50 of a call.  So the p99 stands
    right beside the follows, and the p99.9 is the time of one.  A larger every
    makes them rarer and the window longer.  Give the schedule at the opt-in:
    ctx.enable_region_replay(model, ReplayFollow(every=1024)).

    Attributes:
        first: The follows after each build of a plan, at least 1
        every: The calls between two follows after the first ones, at least 1

    Raises:
        ValueError: If first or every is less than 1
    """

    first: int = 2
    every: int = 128

    def __post_init__(self) -> None:
        """Refuse a schedule with no follow."""
        if self.first < 1 or self.every < 1:
            raise ValueError(f"a replay follow needs first and every of at least 1, not {self.first} and {self.every}")

    def is_follow(self, calls: int) -> bool:
        """True when the call with the count calls since the build of the plan is a follow."""
        return calls < self.first or calls % self.every == 0


def same_bits(left: torch.Tensor, right: torch.Tensor,
              same_bytes: Callable[[Any, Any], bool | None] | None = None) -> bool:
    """True when two tensors have one element type, one shape and the same bytes, so a NaN compares by its bits.

    The bytes are the bytes of the values: a tensor with the negative or the
    conjugate bit applies it first, because its storage holds the values
    without the bit.

    Args:
        left: One tensor
        right: The other tensor
        same_bytes: The compare of the replay module, which runs no op and judges most pairs, or None to compare with the
            ops of PyTorch alone
    """
    is_same = None if same_bytes is None else same_bytes(left, right)
    if is_same is not None:
        return is_same
    if left.dtype != right.dtype or left.shape != right.shape:
        return False
    return torch.equal(*(tensor.resolve_neg().resolve_conj().contiguous().reshape(-1).view(torch.uint8)
                         for tensor in (left, right)))


def is_view_of_other_mode(result: Any) -> bool:
    """True for a view that a forward made in another mode than no_grad, such as under torch.enable_grad.

    A replay makes each view under the no_grad of its caller, and a write of a tensor with a gradient into such a view
    raises an error.  Eager permits that write into a view that a forward made with grad mode on.
    """
    if not isinstance(result, torch.Tensor) or not result._is_view():
        return False
    return torch._C._autograd._get_creation_meta(result) != torch._C._autograd.CreationMeta.NO_GRAD_MODE


def has_same_kind(result: torch.Tensor, replayed: torch.Tensor) -> bool:
    """True when a later use of the result of an eager forward and of its replay raises the same errors.

    Both require a gradient or not, both are tensors of an inference mode or not, and both are views of the mode of the
    caller or no views.  A forward that returns its argument gives one object for both.
    """
    return result is replayed or (
        result.requires_grad == replayed.requires_grad and result.is_inference() == replayed.is_inference()
        and result._is_view() == replayed._is_view() and not is_view_of_other_mode(result))


def bases_of(tensors: tuple[torch.Tensor, ...]) -> tuple[torch.Tensor, ...]:
    """The base of each view, and each other tensor itself."""
    return tuple(tensor if tensor._base is None else tensor._base for tensor in tensors)


def link_tensors(tensors: tuple[torch.Tensor, ...]) -> tuple[int, ...]:
    """The number of the base of each tensor of a result, where each other tensor or base gets the next number.

    Two results with equal numbers have the same views of the same tensors.  So a write into one tensor of a result
    shows in the version counter of the same others.  Linear in the tensors.
    """
    numbers: dict[int, int] = {}
    # The tuple holds each base, so no other object gets its id.
    bases = bases_of(tensors)
    return tuple(numbers.setdefault(id(part), len(numbers))
                 for pair in zip(tensors, bases, strict=True) for part in pair)


def splits_storage(tensors: tuple[torch.Tensor, ...]) -> bool:
    """True when two tensors of a result share their bytes and have different bases, as h and h.detach()[:2] do.

    A region holds one value for h and for h.detach(), so a replay would give both one base.  Then autograd would see a
    write that eager hides, or miss one that eager sees.  Only plain tensors with strides count, because the prepare
    refuses the others.  Linear in the tensors.
    """
    if len(tensors) < 2 or any(type(tensor) is not torch.Tensor or tensor.layout is not torch.strided
                               for tensor in tensors):
        return False
    bases = bases_of(tensors)
    owners: dict[int, int] = {}
    return any(owners.setdefault(tensor.untyped_storage()._cdata, id(base)) != id(base)
               for tensor, base in zip(tensors, bases, strict=True))


def take_returned(result: Any, pins: ReplayPins,
                  args: tuple[Any, ...]) -> tuple[ResultForm | None, tuple[Any, ...], str]:
    """The form of what a forward returned, its tensors for the prepare, and what stands in the way of a replay for a
    person.  The pins get the containers with no tensor for the first follow (ReplayPins.loose).

    A None in the tensors stands for one that no replay gives, such as a view of another mode.  A result with no form,
    with a list, a dict or an object that the program holds, or with two tensors that share their bytes and no base
    (splits_storage), gives no form and one None.  Linear in the parts of the result.
    """
    try:
        taken = read_result(result)
    except NoFormError as error:
        return None, (None,), str(error)
    if pins.holds_container(taken.containers):
        return None, (None,), "a list, a dict or an object that the program holds"
    if splits_storage(taken.tensors):
        return None, (None,), "two tensors that share their bytes and have different bases, as h and h.detach()[:2] do"
    pins.loose = taken.loose
    # A replay gives an argument back as the same object, so its mode does not matter.
    given = set(map(id, args))
    tensors = tuple(None if id(tensor) not in given and is_view_of_other_mode(tensor) else tensor
                    for tensor in taken.tensors)
    return taken.form, tensors, f"an object of {type(result).__name__}"


def gives_again(result: Any, loose: tuple[Any, ...]) -> bool:
    """True when a forward gives one of the containers that an earlier forward gave (ReplayPins.loose), so it was there
    before the call.  Linear in the parts of the result."""
    try:
        found = read_result(result).loose if loose else ()
    except NoFormError:
        return False
    known = set(map(id, loose))
    return any(id(container) in known for container in found)


def is_same_result(result: Any, form: ResultForm, replayed: Any,
                   same_bytes: Callable[[Any, Any], bool | None] | None = None) -> bool:
    """True when what an eager forward returned has the form of a plan, each of its tensors has the kind and the bits of
    the one of the replay (has_same_kind), and the tensors are views of the same ones of them (link_tensors).

    replayed is what the replay module gave: the tensor for one, else a tuple of them.  same_bytes is the one of
    same_bits.  Linear in the parts of the result and in the bytes of the tensors.
    """
    if form.is_one_tensor and type(result) is torch.Tensor and type(replayed) is torch.Tensor:
        # Most forwards end here, with no reader of the result and no list of its views.
        return (has_same_kind(result, replayed) and (result._base is None) == (replayed._base is None)
                and same_bits(replayed, result, same_bytes))
    try:
        taken = read_result(result)
    except NoFormError:
        return False
    replays = replayed if type(replayed) is tuple else (replayed,)
    return (taken.form.is_same(form) and all(map(has_same_kind, taken.tensors, replays))
            and link_tensors(taken.tensors) == link_tensors(replays)
            and all(same_bits(mine, given, same_bytes) for mine, given in zip(replays, taken.tensors)))


# The library names of the two vessel libraries, and their build commands.
VESSEL_LIBRARY = "libcrucible_vessel.so"
DISPATCH_LIBRARY = "libcrucible_dispatch.so"


class DispatchAction(enum.IntEnum):
    """The action of a CrucibleDispatchResult (CRUCIBLE_ACTION_* of vessel_api.h)."""

    # The C entry refused the op, and the Vigil holds the opaque op in its place.
    REFUSED = 0
    # The Vigil recorded the op.
    RECORD = 1
    # The Vigil replays a region and checked the guard of the op.
    COMPILED = 2


class DispatchStatus(enum.IntEnum):
    """The status of a CrucibleDispatchResult with the action COMPILED (CRUCIBLE_STATUS_*)."""

    MATCH = 0
    DIVERGED = 1
    COMPLETE = 2


class DispatchLimit(enum.IntEnum):
    """The bounds of the arguments of a dispatch entry (CRUCIBLE_MAX_* of vessel_api.h)."""

    # The most scalars of one op that crucible_dispatch_op_ex reads.  A count past it gives the action REFUSED.
    FFI_SCALARS = 4096
    # The most list arguments of one op that crucible_dispatch_op_ex reads.  A count past it gives the action
    # REFUSED.
    FFI_LISTS = 32


class HandleStatus(enum.IntEnum):
    """The status of a C entry that takes or gives the handle of a Vigil (CRUCIBLE_HANDLE_* of vessel_api.h)."""

    # The entry ran on the live Vigil of the handle.
    LIVE = 0
    # No live Vigil has the handle: it ended, no create gave it, or it is 0 or forged.
    STALE = 1
    # Another thread holds the Vigil, or holds the producer role of another live Vigil.
    WRONG_THREAD = 2
    # An op of the Vigil runs on this thread, so the Vigil cannot end or let its thread go.
    BUSY = 3
    # The process holds the most live Vigils (CRUCIBLE_VIGIL_SLOTS), so the create makes no Vigil.
    FULL = 4
    # An argument other than the handle breaks its rule: an eager word that EagerNumerics does not name, an out
    # pointer that is null or not aligned, or a read of op_addresses that the replay cannot answer (no op matched since
    # the start of the replay of a region).
    REFUSED = 5
    # The Vigil records and replays no compiled region, so it has no address of an output or an input.
    NOT_REPLAYING = 6
    # PyTorch raised an error in an entry of the dispatch library, and crucible_dispatch_last_error gives its text.
    FOREIGN_ERROR = 7
    # The host refused a thread of the background pipeline, so the create makes no Vigil.
    NO_THREAD = 8
    # The host refused memory: that of the ring, of the Vigil or of one of its tables, so the create makes no Vigil, or
    # that of the pool of the active region, so op_addresses has no address and the replay goes on.
    NO_MEMORY = 9


# The status LIVE as a plain int, which a hot caller compares with no enum lookup.
HANDLE_LIVE = int(HandleStatus.LIVE)


class TlsMode(enum.IntEnum):
    """The mode of the TLS state of a thread, the enumerators of c10::CrucibleMode of the PyTorch fork patch.

    The loader of the dispatch library compares these names and values with
    the enumerators that the library reads from the patched enum
    (check_tls_modes), so a change of the enum in the patch stops the load.
    """

    # The fallback runs each op with no record.
    INACTIVE = 0
    # The ops run eagerly, and the Vigil records them.
    RECORD = 1
    # The Vigil replays a region and checks the guard of each op.
    COMPILED = 2
    # A guard failed, and the Vigil goes back to RECORD.
    DIVERGED = 3


class CrucibleAbiMismatchError(RuntimeError):
    """Raised before the load of a Crucible library whose layout is not the layout of the build.

    The layout note of a vessel library differs from the layout table of its
    build, or the library has no note, or a ctypes Structure of this package
    differs from the table (the layout of a library).  The level probe has an
    ABI stamp, and a probe whose stamp is not AbiStamp.expected raises it
    too.  The message names the library and the build command.
    """


class CrucibleHandleError(RuntimeError):
    """Raised when a C entry of the vessel library refuses the handle of a Vigil (HandleStatus).

    The handle is outside data, so the library checks it and gives a status,
    and the process continues.  A subclass names each status.
    """


class CrucibleStaleHandleError(CrucibleHandleError):
    """No live Vigil has the handle: the session ended, the handle was destroyed, or it is 0 or forged."""


class CrucibleWrongThreadError(CrucibleHandleError):
    """Another thread holds the Vigil, or holds the producer role of another live Vigil of the process."""


class CrucibleBusyHandleError(CrucibleHandleError):
    """An op of the Vigil runs on this thread, so the Vigil cannot end or let its thread go."""


class CrucibleFullError(CrucibleHandleError):
    """The process holds the most live Vigils that the vessel library admits (CRUCIBLE_VIGIL_SLOTS)."""


class CrucibleNotReplayingError(RuntimeError):
    """The Vigil records and replays no compiled region, so it gives no address of an output or an input.

    The handle is live, and the Vigil stays as it is.
    """


class CrucibleNoThreadError(RuntimeError):
    """The host refused a thread of the background pipeline, so no session starts.

    The process or its user has no thread left, or the process has no mapping left.  The program goes on with no
    session, and a later session can start.
    """


class CrucibleNoMemoryError(MemoryError):
    """The host refused memory of a session, so the call changed nothing.

    The process is at a limit of its address space, of its mappings or of the committed memory of the host.  An open
    then starts no session, the program goes on, and a later session can start.  A read of the addresses of the replay
    then gives none, the session replays on, and a later read asks the host again.

    The error covers the ring, the metadata log, the Vigil with its tables, the scratch of its build stage, the probe of
    the host in the first open, the store of a configured root, and the pool of a region.  A refusal of one small table of
    the metadata log still ends the process, so a process near its limit can end in an open.  After the open, a refusal
    costs a part of the recording and gives no error.
    """


# The error of each status of a handle other than LIVE and REFUSED.  REFUSED
# names an argument other than the handle, so each caller gives its own error.
_HANDLE_ERRORS: dict[HandleStatus, type[CrucibleHandleError]] = {
    HandleStatus.STALE: CrucibleStaleHandleError,
    HandleStatus.WRONG_THREAD: CrucibleWrongThreadError,
    HandleStatus.BUSY: CrucibleBusyHandleError,
    HandleStatus.FULL: CrucibleFullError,
}


def check_handle_status(status: int, entry: str) -> None:
    """Raise the error of the status that the C entry ENTRY gave, and return for LIVE.

    Raises:
        CrucibleHandleError: A subclass for STALE, WRONG_THREAD, BUSY and FULL
        CrucibleNotReplayingError: For NOT_REPLAYING, from a read of an address of the replay while the Vigil records
        CrucibleNoThreadError: For NO_THREAD, from a create for which the host refused a thread
        CrucibleNoMemoryError: For NO_MEMORY, from a create or a read of the addresses for which the host refused
            memory
        ValueError: For REFUSED, which names an argument other than the handle, and for a status that HandleStatus
            does not name
    """
    if status == HandleStatus.LIVE:
        return
    try:
        named = HandleStatus(status)
    except ValueError:
        raise ValueError(f"{entry} gave the status {status}, which HandleStatus does not name") from None
    if named == HandleStatus.REFUSED:
        raise ValueError(f"{entry} refused an argument other than the handle: an eager word that EagerNumerics "
                         f"does not name, an out pointer that is null or not aligned, or a position past the inputs "
                         f"or the outputs of the current op of the replay (or no op matched yet)")
    if named == HandleStatus.NOT_REPLAYING:
        raise CrucibleNotReplayingError(f"{entry} gives an address only while the Vigil replays a compiled "
                                        f"region, and the Vigil records.  Call it after a dispatch that gave "
                                        f"COMPILED")
    if named == HandleStatus.FOREIGN_ERROR:
        raise RuntimeError(f"{entry}: PyTorch raised an error.  _DispatchLib.last_error_text gives its text")
    if named == HandleStatus.NO_THREAD:
        raise CrucibleNoThreadError(f"{entry} started no session, because the host refused a thread of the background "
                                    f"pipeline.  Raise the limit of the threads of the user (ulimit -u), the limit of "
                                    f"the control group (pids.max) or vm.max_map_count, or end other threads")
    if named == HandleStatus.NO_MEMORY:
        raise CrucibleNoMemoryError(f"{entry} changed nothing, because the host refused its memory.  Raise the "
                                    f"limit of the address space (ulimit -v), vm.max_map_count or the limit of the "
                                    f"committed memory (vm.overcommit_memory), or give memory of the process back")
    raise _HANDLE_ERRORS[named](f"{entry} refused the handle of the Vigil: {named.name}")


def _fnv1a(data: bytes) -> int:
    """FNV-1a 64-bit hash, the fold of fnv1a_step in vessel/torch/entry_slots.h."""
    h = _FNV_OFFSET
    for b in data:
        h = ((h ^ b) * _FNV_PRIME) & _MASK64
    return h


# =====================================================================
# Library locator
# =====================================================================

# Python loads the libraries of the release preset.  The sanitizer presets
# put ASan or ThreadSanitizer on every target, and a library built under one
# of them loads only when its runtime is already in the process: preloaded,
# and so first in the load order.
RELEASE_BUILD = "  cmake --preset release && cmake --build --preset release"
# Only a build with the patched PyTorch has the dispatch library.
VESSEL_BUILD = ("  cmake --preset vessel && cmake --build --preset vessel\n"
                "and set CRUCIBLE_BUILD_DIR=build-vessel")

class SanitizerRuntime(NamedTuple):
    """The runtime that an instrumented library needs in the process."""

    start: str  # the runtime-start symbol that the library imports
    sanitizer: str
    library: str  # the runtime library to preload
    option: str  # the runtime option that a run inside Python needs


# LeakSanitizer reports the objects that CPython and PyTorch keep until exit,
# and then ends the process with status 1, so an AddressSanitizer run turns
# leak detection off.  PyTorch carries no ThreadSanitizer instrumentation, and
# the runtime asks to ignore such modules.
_SANITIZER_RUNTIMES = (
    SanitizerRuntime("__asan_init", "AddressSanitizer", "libasan.so", "ASAN_OPTIONS=detect_leaks=0"),
    SanitizerRuntime("__tsan_init", "ThreadSanitizer", "libtsan.so", "TSAN_OPTIONS=ignore_noninstrumented_modules=1"),
)
_SANITIZER_START = {runtime.start.encode(): runtime for runtime in _SANITIZER_RUNTIMES}

_SHT_NOTE = 7
_SHT_DYNSYM = 11
_ELF64_HEADER = 64
_ELF64_SYMBOL = 24


class ElfSection(NamedTuple):
    """The words of one section header of an ELF library that the loader needs."""

    kind: int
    offset: int
    size: int
    link: int
    alignment: int

    def read_from(self, image: BinaryIO) -> bytes:
        """Read the bytes of the section from the open library."""
        image.seek(self.offset)
        return image.read(self.size)


def _elf_sections(image: BinaryIO, path: str) -> list[ElfSection]:
    """Read the section headers of the open ELF library, and no other byte after the ELF header.

    Raises:
        RuntimeError: If the file is not a 64-bit little-endian ELF object
    """
    header = image.read(_ELF64_HEADER)
    if header[:4] != b"\x7fELF" or header[4] != 2 or header[5] != 1:
        raise RuntimeError(f"{path} is not a 64-bit little-endian ELF library")
    entry_size = int.from_bytes(header[0x3A:0x3C], "little")
    count = int.from_bytes(header[0x3C:0x3E], "little")
    image.seek(int.from_bytes(header[0x28:0x30], "little"))
    table = image.read(entry_size * count)
    return [ElfSection(kind=int.from_bytes(table[at + 4:at + 8], "little"),
                       offset=int.from_bytes(table[at + 24:at + 32], "little"),
                       size=int.from_bytes(table[at + 32:at + 40], "little"),
                       link=int.from_bytes(table[at + 40:at + 44], "little"),
                       alignment=int.from_bytes(table[at + 48:at + 56], "little"))
            for at in range(0, entry_size * count, entry_size)]


def _find_lib(name: str) -> str | None:
    """Return the path of one Crucible library in the release build, or None.

    CRUCIBLE_BUILD_DIR names one directory to search before build-release.
    It exists because several agents share one worktree and each builds
    into its own directory. The value is a path, absolute or relative to
    the repository root.
    """
    base = Path(__file__).resolve().parent.parent.parent
    searched = []
    override = os.environ.get("CRUCIBLE_BUILD_DIR")
    if override:
        searched.append(Path(override) if Path(override).is_absolute() else base / override)
    searched.append(base / "build-release")
    for d in searched:
        p = d / "lib" / name
        if p.exists():
            return str(p)
    return None


def sanitizer_runtime(path: str) -> SanitizerRuntime | None:
    """Name the sanitizer runtime that the ELF library at path imports.

    Returns the runtime for a library built under ASan or ThreadSanitizer,
    and None for a library that needs neither.  The read takes the section
    headers and the table of the dynamic symbols with their names.  A library
    with debug information has hundreds of megabytes, and each start of a
    session makes this check.  Complexity: O(bytes of the names), and
    O(dynamic symbols) for a library that holds the name of a runtime.

    Raises:
        RuntimeError: If the file is not a 64-bit little-endian ELF object
    """
    with open(path, "rb") as image:
        sections = _elf_sections(image, path)
        for section in sections:
            if section.kind != _SHT_DYNSYM:
                continue
            names = sections[section.link].read_from(image)
            # The name of a runtime can also be the end of a longer name, so a hit asks for the symbols.
            if not any(start in names for start in _SANITIZER_START):
                continue
            symbols = section.read_from(image)
            for at in range(0, len(symbols), _ELF64_SYMBOL):
                start = int.from_bytes(symbols[at:at + 4], "little")
                symbol = names[start:names.index(b"\0", start)]
                if symbol in _SANITIZER_START:
                    return _SANITIZER_START[symbol]
    return None


def checked_lib_path(name: str, lib_path: str | None, missing: str) -> str:
    """Find one Crucible library and return its path once it is safe to load.

    missing is the build command to name when no library is found. A
    library built under ASan or ThreadSanitizer loads only when its runtime
    is already in the process, which a preload does.  Without the runtime,
    dlopen of such a library ends the process, so the library is refused
    before it is loaded.

    On x86_64 the level of the library must suit the host (the level of a
    library).  With no lib_path and with CRUCIBLE_LEVEL_ROOT, the library
    comes from the directory of the picked level of that root.  A library of
    lib_path gets the level probe of named_probe().

    Raises:
        RuntimeError: If no library is found, or if it needs a sanitizer
            runtime that the process does not hold
        CrucibleLevelError: If the level of the library does not suit the
            host or the picked level (check_level)
    """
    root = os.environ.get(LEVEL_ROOT_VARIABLE, "") if lib_path is None else ""
    source = LevelSource.ROOT if root and _is_x86_64() else LevelSource.BUILD
    if source is LevelSource.ROOT:
        path: str | None = level_root_path(name, Path(root))
    else:
        path = lib_path or _find_lib(name)
    if path is None:
        raise RuntimeError(f"Cannot find {name}. Build it with:\n{missing}")
    _refuse_missing_runtime(path)
    if _is_x86_64():
        probe = Path(root) / PROBE_STAMP.library if source is LevelSource.ROOT else named_probe(Path(path))
        check_level(path, probe, source)
    return path


def _refuse_missing_runtime(path: str) -> None:
    """Refuse the library at path when it needs a sanitizer runtime that the process does not hold."""
    runtime = sanitizer_runtime(path)
    if runtime is not None and not _is_runtime_loaded(runtime):
        raise RuntimeError(
            f"{path} is built with {runtime.sanitizer}, and the "
            f"{runtime.sanitizer} runtime is not in this process.\n"
            f"Build the libraries that Python loads with the release preset:\n"
            f"{RELEASE_BUILD}\n"
            f"or preload the runtime of the same compiler:\n"
            f"  {runtime.option} LD_PRELOAD=$(g++-16p -print-file-name={runtime.library}) python ...")


# =====================================================================
# The level of a library
# =====================================================================
#
# The level of a library.  The engine builds one time for each x86-64 level,
# v1 to v4 (the x86 levels of include/foundation/os/X86Level.h).  Each
# vessel library carries an ELF note with the level of its flags (the note of
# vessel/torch/level_note.h).  The loader reads the note from the file before
# dlopen, because the global constructors of a library of a level above the
# host can fault before any check after the load.  The level probe
# libcrucible_level.so compiles at x86-64 (v1), so it runs on each host, and
# it gives the level of the host.
#
# A level root (CRUCIBLE_LEVEL_ROOT) holds the probe and one directory of the
# two vessel libraries for each level, x86-64-v1 to x86-64-v4 (the level root
# of vessel/torch/CMakeLists.txt).  The loader picks the highest level of the
# host, and takes only exact libraries of that level.  CRUCIBLE_ISA_LEVEL (v1
# to v4) asks for a level at or below the level of the host, so a test runs
# each level on one host.  The probe ends the process for a level above the
# host and for a text that is no level, and its message names the missing
# feature or the text.
#
# With no level root, the loader takes the libraries of one build directory
# (_find_lib), with the probe of that directory.  A library that a caller
# names gets the probe beside it, or the probe of the root for a library of a
# level directory of a root (named_probe).  The level of each such library
# must be at or below the picked level, so a build for -march=native loads on
# its own host.  The two vessel libraries of one directory must have the same
# note, because they share live objects and inline code.

LEVEL_ROOT_VARIABLE = "CRUCIBLE_LEVEL_ROOT"
LEVEL_REQUEST_VARIABLE = "CRUCIBLE_ISA_LEVEL"

# Mirrors kLevelProbeAbiVersion of vessel/torch/level_probe.cpp.
EXPECTED_LEVEL_ABI_VERSION = 1
PROBE_STAMP = AbiStamp("libcrucible_level.so", "crucible_level_abi_version", EXPECTED_LEVEL_ABI_VERSION,
                       RELEASE_BUILD)

_NOTE_OWNER = b"Crucible\0"
_NOTE_TYPE_LEVEL = 1
_NOTE_DESCRIPTOR_SIZE = 4
_LEVELS = (1, 2, 3, 4)
_LEVEL_DIRECTORIES = frozenset(f"x86-64-v{level}" for level in _LEVELS)
_PAIR = ("libcrucible_vessel.so", "libcrucible_dispatch.so")


class LevelKind(enum.IntEnum):
    """The kind of the level of a library (the note of vessel/torch/level_note.h)."""

    # The flags give each feature of the level and no feature above it.
    EXACT = 1
    # The flags can give features above the level, as -march=native does.
    HOST = 2


_KINDS = tuple(item.value for item in LevelKind)


class LevelSource(enum.Enum):
    """The place that a library comes from, which sets the rule for its level."""

    # A directory of a level root: an exact library of the picked level.
    ROOT = "root"
    # A build directory or a given path: a library at or below the picked level.
    BUILD = "build"


class LevelNote(NamedTuple):
    """The level note of one library, and the offset of its descriptor in the file."""

    level: int  # 1 to 4
    kind: LevelKind
    offset: int


class CrucibleLevelError(RuntimeError):
    """Raised before the load of a Crucible library whose level does not suit the host or the picked level.

    The message names the library, its level and kind, and the picked level.
    """


def _is_x86_64() -> bool:
    """Say whether this host is x86_64, the one architecture whose libraries carry a level note."""
    return platform.machine() in ("x86_64", "AMD64")


class CrucibleNote(NamedTuple):
    """One note of the owner Crucible in an ELF library: its type, its descriptor, and the offset of the descriptor."""

    note_type: int
    descriptor: bytes
    offset: int


def crucible_notes(path: str) -> list[CrucibleNote]:
    """Read each note of the owner Crucible of the ELF library at path, in the order of the file.

    The read takes the ELF header, the section headers and each note
    section, and no other byte of the file.  Complexity: O(sections + bytes
    of the note sections).

    Raises:
        RuntimeError: If the file is not a 64-bit little-endian ELF object,
            or if a note runs past the end of its section
    """
    found: list[CrucibleNote] = []
    with open(path, "rb") as image:
        for section in _elf_sections(image, path):
            if section.kind == _SHT_NOTE:
                notes = section.read_from(image)
                found.extend(_notes_of_section(notes, section.offset, max(4, section.alignment), path))
    return found


def _notes_of_section(notes: bytes, base: int, alignment: int, path: str) -> list[CrucibleNote]:
    """Give the notes of the owner Crucible among the notes of one section.

    base is the offset of the section in the file, and alignment is the
    alignment of its notes, 4 or 8.

    Raises:
        RuntimeError: If a note runs past the end of the section
    """
    def aligned(offset: int) -> int:
        """Round the offset in the section up to the alignment of the notes.

        The header of a note has 12 bytes, so a note of the alignment 8 has
        padding after the name also when the name has 4 bytes.
        """
        return (offset + alignment - 1) // alignment * alignment

    found: list[CrucibleNote] = []
    at = 0
    while at + 12 <= len(notes):
        name_size = int.from_bytes(notes[at:at + 4], "little")
        descriptor_size = int.from_bytes(notes[at + 4:at + 8], "little")
        note_type = int.from_bytes(notes[at + 8:at + 12], "little")
        descriptor_at = aligned(at + 12 + name_size)
        end = aligned(descriptor_at + descriptor_size)
        if end > len(notes):
            raise RuntimeError(f"{path} holds a note that runs past the end of its section")
        if notes[at + 12:at + 12 + name_size] == _NOTE_OWNER:
            found.append(CrucibleNote(note_type, notes[descriptor_at:descriptor_at + descriptor_size],
                                      base + descriptor_at))
        at = end
    return found


def level_note(path: str) -> LevelNote | None:
    """Read the level note of the ELF library at path, or give None for a library with no note.

    Raises:
        RuntimeError: If the file is not a 64-bit little-endian ELF object,
            or if it holds a malformed note, or a level note with a size, a
            level or a kind that the note does not give
    """
    for note in crucible_notes(path):
        if note.note_type != _NOTE_TYPE_LEVEL:
            continue
        level, kind = (note.descriptor[0], note.descriptor[1]) if len(note.descriptor) >= 2 else (0, 0)
        if len(note.descriptor) != _NOTE_DESCRIPTOR_SIZE or level not in _LEVELS or kind not in _KINDS:
            raise RuntimeError(f"{path} holds a level note with the size {len(note.descriptor)}, the level {level} "
                               f"and the kind {kind}, and THE NOTE of vessel/torch/level_note.h gives none of them")
        return LevelNote(level, LevelKind(kind), note.offset)
    return None


# The picked level of each probe and request of the process.  The host and
# the request do not change while the process runs.
_PICKS: dict[tuple[str, bytes], int] = {}


def picked_level(probe: Path) -> int:
    """Give the level that the probe at probe picks: the level of the host, or the level of CRUCIBLE_ISA_LEVEL.

    One load and one call for each probe and request of the process.  The
    probe ends the process when CRUCIBLE_ISA_LEVEL names a level above the
    host or is no level.

    Raises:
        CrucibleLevelError: If no probe is at probe, or if its note does not
            say exact v1
        RuntimeError: If the probe needs a sanitizer runtime that the process
            does not hold
        CrucibleAbiMismatchError: If the ABI stamp of the probe is not
            EXPECTED_LEVEL_ABI_VERSION
    """
    request = os.environ.get(LEVEL_REQUEST_VARIABLE, "").encode()
    key = (str(probe), request)
    if key in _PICKS:
        return _PICKS[key]
    if not probe.exists():
        raise CrucibleLevelError(f"{probe} does not exist, and the loader needs the level probe to pick the level of "
                                 f"the host.  Build it with:\n{RELEASE_BUILD}")
    note = level_note(str(probe))
    if note is None or note.level != 1 or note.kind is not LevelKind.EXACT:
        raise CrucibleLevelError(f"{probe} is no level probe: its note is {note}, and a probe is exact v1")
    _refuse_missing_runtime(str(probe))
    library = ctypes.CDLL(str(probe))
    check_abi_stamp(library, str(probe), PROBE_STAMP)
    pick = library.crucible_level_pick
    pick.restype = ctypes.c_uint32
    pick.argtypes = [ctypes.c_char_p, ctypes.c_uint64]
    level = int(pick(request, len(request)))
    _PICKS[key] = level
    return level


def level_root_path(name: str, root: Path) -> str:
    """Give the path of the library name in the directory of the picked level of the level root root.

    Raises:
        CrucibleLevelError: If root holds no probe, or no library name at the
            picked level
    """
    level = picked_level(root / PROBE_STAMP.library)
    path = root / f"x86-64-v{level}" / name
    if not path.exists():
        raise CrucibleLevelError(f"the level root {root} has no {name} at the picked level v{level}: {path} does not "
                                 f"exist.  Install a build of the level into the root:\n"
                                 f"  cmake --install BUILD --component vessel --prefix PREFIX")
    return str(path)


def named_probe(path: Path) -> Path:
    """Give the level probe of the library at path that a caller names.

    The probe of a build directory is beside its libraries.  A level
    directory x86-64-vN of a level root holds no probe, and the probe of the
    root is in its parent (the level root of vessel/torch/CMakeLists.txt).
    So a path that came from a root, such as a path of checked_lib_path()
    under CRUCIBLE_LEVEL_ROOT, loads again.  Only a level directory sends
    the read to its parent, and the rule of the level stays the rule of a
    build: the library is at or below the picked level.
    """
    beside = path.parent / PROBE_STAMP.library
    if beside.exists() or path.parent.name not in _LEVEL_DIRECTORIES:
        return beside
    return path.parent.parent / PROBE_STAMP.library


def check_level(path: str, probe: Path, source: LevelSource) -> None:
    """Refuse the library at path before its load when its level note does not suit the picked level.

    probe is the level probe that picks the level, and source gives the rule:
    a library of a level root is exact and of the picked level, and each
    other library is at or below the picked level.  The two vessel libraries
    of one directory must hold the same note.

    Raises:
        CrucibleLevelError: If the library has no note, or a note that breaks
            the rule of source, or a note that differs from the note of the
            other vessel library of its directory
    """
    note = level_note(path)
    if note is None:
        raise CrucibleLevelError(f"{path} has no level note (THE NOTE of vessel/torch/level_note.h).  Rebuild it:\n"
                                 f"{RELEASE_BUILD}")
    picked = picked_level(probe)
    where = f"{path} has the level v{note.level} of the kind {note.kind.name.lower()}"
    if source is LevelSource.ROOT and (note.kind is not LevelKind.EXACT or note.level != picked):
        raise CrucibleLevelError(f"{where}, and a level root takes only an exact library of the picked level "
                                 f"v{picked}")
    if source is LevelSource.BUILD and note.level > picked:
        raise CrucibleLevelError(f"{where}, and the picked level is v{picked}: the host or {LEVEL_REQUEST_VARIABLE} "
                                 f"gives no level above v{picked}.  Load a library of a level root with "
                                 f"{LEVEL_ROOT_VARIABLE}")
    folder = Path(path).parent
    for other in _PAIR:
        sibling = folder / other
        if other == Path(path).name or not sibling.exists():
            continue
        sibling_note = level_note(str(sibling))
        if sibling_note is None or (sibling_note.level, sibling_note.kind) != (note.level, note.kind):
            raise CrucibleLevelError(f"{where}, and {sibling} beside it has the note {sibling_note}.  The two vessel "
                                     f"libraries of one directory share live objects, so they must have one level")


def _is_runtime_loaded(runtime: SanitizerRuntime) -> bool:
    """Say whether a sanitizer runtime is already in the process.

    A preloaded runtime is in the global scope, so its start symbol resolves
    from the handle of the process itself.
    """
    return hasattr(ctypes.CDLL(None), runtime.start)


def check_abi_stamp(library: Any, path: str, stamp: AbiStamp) -> None:
    """Refuse a loaded Crucible library whose ABI stamp is not stamp.expected.

    library is the loaded library, and path is the file that it came from,
    for the message.  A library from before the stamp has no stamp.symbol,
    and the check refuses it too.  The check runs before a caller declares
    any other symbol, so a stale library gives this message and not the
    error of a missing symbol.

    Raises:
        CrucibleAbiMismatchError: If the stamp is missing or names a
            different version.  The message names the two versions.
    """
    try:
        reader = getattr(library, stamp.symbol)
    except AttributeError:
        raise CrucibleAbiMismatchError(
            f"{stamp.library} has no ABI stamp:\n"
            f"  loaded from   : {path}\n"
            f"  observed ABI  : none (no {stamp.symbol} symbol)\n"
            f"  expected ABI  : {stamp.expected}\n"
            f"Rebuild Crucible after a change of the C ABI of the library:\n"
            f"{stamp.rebuild}") from None
    reader.restype = ctypes.c_uint64
    reader.argtypes = []
    observed = int(reader())
    if observed != stamp.expected:
        raise CrucibleAbiMismatchError(
            f"{stamp.library} ABI mismatch:\n"
            f"  loaded from   : {path}\n"
            f"  observed ABI  : {observed}\n"
            f"  expected ABI  : {stamp.expected}\n"
            f"Rebuild Crucible after a change of the C ABI of the library:\n"
            f"{stamp.rebuild}")


# =====================================================================
# The layout of a library
# =====================================================================
#
# The layout of a library.  The two vessel libraries compile the header-only
# Vigil, and each one reads values that the other one made.  Each vessel
# library carries an ELF note with the layout digest of the types and the C
# entries that the two share (the note of vessel/torch/layout_note.h).  The
# build writes the layout table beside the libraries (the table of
# vessel/torch/layout_table.cpp): the digest of the build, and the size and
# the member offsets of each struct of the C ABI that a ctypes Structure of
# this package mirrors (MIRRORS).
#
# The loader reads the table and the note from the file before dlopen.  So a
# refused library runs no global constructor and registers no kernel, and the
# process can load a rebuilt library after the refusal.  It refuses a library
# with no note, or with a note that differs from the table of its directory,
# and a mirror whose size or field offsets differ from the table.  After the
# load, the library gives its digest through its C entry, and the loader
# compares it with the table again, as the second guard.

LAYOUT_TABLE = "crucible_layout_digest.txt"
_NOTE_TYPE_LAYOUT = 2
_LAYOUT_DESCRIPTOR_SIZE = 8

# The ctypes Structures of this package, by the name of the C struct that
# each one mirrors.
MIRRORS: dict[str, type[ctypes.Structure]] = {
    "CrucibleMeta": CrucibleMeta,
    "CrucibleDispatchResult": CrucibleDispatchResult,
    "CrucibleDispatchArgs": CrucibleDispatchArgs,
    "CrucibleModeOpArgs": CrucibleModeOpArgs,
    "CrucibleModeOpResult": CrucibleModeOpResult,
    "CrucibleStatus": CrucibleStatus,
    "CrucibleOpAddresses": CrucibleOpAddresses,
    "CrucibleSchemaPlan": CrucibleSchemaPlan,
    "CrucibleConfiguration": CrucibleConfiguration,
    "CrucibleSession": CrucibleSession,
    "CrucibleExportResult": CrucibleExportResult,
    "CrucibleSchemaEntry": CrucibleSchemaEntry,
    "CrucibleSlot": CrucibleSlot,
    "CrucibleBoundScalar": CrucibleBoundScalar,
}

# The enums of this package, by the prefix of the C constants of vessel_api.h
# that each one mirrors: the member REFUSED of DispatchAction mirrors
# CRUCIBLE_ACTION_REFUSED.
MIRRORED_CONSTANTS: dict[str, type[enum.IntEnum]] = {
    "CRUCIBLE_ACTION_": DispatchAction,
    "CRUCIBLE_STATUS_": DispatchStatus,
    "CRUCIBLE_SCHEMA_NAME_": SchemaNameResult,
    "CRUCIBLE_HANDLE_": HandleStatus,
    "CRUCIBLE_MAX_": DispatchLimit,
    "CRUCIBLE_OP_TRAIT_": OpTrait,
    "CRUCIBLE_SESSION_OPTION_": SessionOption,
    "CRUCIBLE_SESSION_STEP_": SessionStep,
    "CRUCIBLE_REPLAY_": ReplayOutcome,
    "CRUCIBLE_CONFIGURATION_": ConfigurationLayout,
    "CRUCIBLE_PERF_REPORTS_": PerfReports,
    "CRUCIBLE_TENSOR_MEMORY_": TensorMemory,
    "CRUCIBLE_MEMORY_POLICY_": MemoryPolicy,
    "CRUCIBLE_FORWARD_": LastForward,
    "CRUCIBLE_MEMORY_HELPER_": MemoryHelper,
}

# The library of an entry line of the layout table: an entry of vessel_api.h,
# or an entry of dispatch_api.h.
VESSEL_ENTRIES = "vessel"
DISPATCH_ENTRIES = "dispatch"
ENTRY_LIBRARIES = (VESSEL_ENTRIES, DISPATCH_ENTRIES)

# The ctypes type of each base word of the type words of the layout table.
# void is the return of no value.
_BASE_WORDS: dict[str, Any] = {
    "void": None,
    "b8": ctypes.c_bool,
    "c8": ctypes.c_char,
    "u8": ctypes.c_uint8,
    "u16": ctypes.c_uint16,
    "u32": ctypes.c_uint32,
    "u64": ctypes.c_uint64,
    "i8": ctypes.c_int8,
    "i16": ctypes.c_int16,
    "i32": ctypes.c_int32,
    "i64": ctypes.c_int64,
    "f32": ctypes.c_float,
    "f64": ctypes.c_double,
}
# The base word of each ctypes type.  ctypes gives one class to each pair of
# names of one C type, such as c_uint64 and c_ulong, so each class has one word.
_WORD_OF_BASE: dict[Any, str] = {kind: word for word, kind in _BASE_WORDS.items() if kind is not None}
_POINTER_MARK = "*"
_CONST_MARK = "const:"


def _base_type_of_word(word: str) -> Any:
    """Return the ctypes type of a base word: a scalar word, the name of a mirrored struct, or ELEMENT[COUNT].

    Raises:
        CrucibleAbiMismatchError: If the word names no type that this package mirrors
    """
    element, bracket, count = word.partition("[")
    if bracket:
        return _base_type_of_word(element) * int(count.rstrip("]"))
    if word in _BASE_WORDS:
        return _BASE_WORDS[word]
    if word in MIRRORS:
        return MIRRORS[word]
    raise CrucibleAbiMismatchError(f"the layout table gives the type word {word!r}, which no ctypes type of "
                                   f"crucible_native.py mirrors.  Add the struct to MIRRORS.")


def ctypes_of_word(word: str) -> Any:
    """Return the ctypes type of a type word of the layout table (the type words of vessel/torch/layout_table.cpp).

    A pointer to a const char is c_char_p, which takes a bytes object, and a
    pointer to void is c_void_p.  Each other pointer is ctypes.POINTER of its
    pointee.  Complexity: linear in the length of the word.

    Raises:
        CrucibleAbiMismatchError: If the word names no type that this package mirrors
    """
    pointers = 0
    is_const_base = False
    rest = word
    while rest.startswith((_POINTER_MARK, _CONST_MARK)):
        if rest.startswith(_POINTER_MARK):
            pointers += 1
            is_const_base = False
            rest = rest[len(_POINTER_MARK):]
        else:
            is_const_base = True
            rest = rest[len(_CONST_MARK):]
    base = _base_type_of_word(rest)
    if pointers == 0:
        return base
    if rest == "c8" and is_const_base:
        pointee = ctypes.c_char_p
    elif rest == "void":
        pointee = ctypes.c_void_p
    else:
        pointee = ctypes.POINTER(base)
    for _ in range(pointers - 1):
        pointee = ctypes.POINTER(pointee)
    return pointee


def word_of_ctypes(kind: Any) -> str:
    """Return the type word of a ctypes type of a field, as the layout table writes the type of a C member.

    Complexity: linear in the levels of the type.
    """
    if kind is ctypes.c_void_p:
        return "*void"
    if kind is ctypes.c_char_p:
        return "*const:c8"
    if isinstance(kind, type) and issubclass(kind, ctypes.Array):
        return f"{word_of_ctypes(kind._type_)}[{kind._length_}]"
    if isinstance(kind, type) and issubclass(kind, ctypes._Pointer):
        return _POINTER_MARK + word_of_ctypes(kind._type_)
    if kind in _WORD_OF_BASE:
        return _WORD_OF_BASE[kind]
    for name, mirror in MIRRORS.items():
        if kind is mirror:
            return name
    return repr(kind)


class EntryLine(NamedTuple):
    """The entry line of one C entry of the layout table: its library, and the type words of its return and parameters."""

    library: str
    result: str
    parameters: tuple[str, ...]


class LayoutTable(NamedTuple):
    """The layout table of a build: the digest, the layout of each mirrored struct, the C constants and the C entries.

    field_types holds the type word of each member of a struct, and entries
    the entry line of each C entry, by its name (the type words of
    vessel/torch/layout_table.cpp).  torch_version is the version of the PyTorch
    of the build, or None for a build with no PyTorch.
    """

    digest: int
    sizes: dict[str, int]
    offsets: dict[str, dict[str, int]]
    field_types: dict[str, dict[str, str]]
    constants: dict[str, int]
    entries: dict[str, EntryLine]
    torch_version: str | None


class LayoutNote(NamedTuple):
    """The layout note of one library, and the offset of its descriptor in the file."""

    digest: int
    offset: int


def read_layout_table(folder: Path) -> LayoutTable:
    """Read the layout table of the build of the libraries in folder.

    Raises:
        CrucibleAbiMismatchError: If folder holds no table, or a line of the
            table is no line of the table
    """
    path = folder / LAYOUT_TABLE
    if not path.exists():
        raise CrucibleAbiMismatchError(f"{folder} holds no layout table {LAYOUT_TABLE}, and the loader compares the "
                                       f"layout note of each vessel library with it.  Build the libraries with:\n"
                                       f"{VESSEL_BUILD}")
    digest: int | None = None
    sizes: dict[str, int] = {}
    offsets: dict[str, dict[str, int]] = {}
    field_types: dict[str, dict[str, str]] = {}
    constants: dict[str, int] = {}
    entries: dict[str, EntryLine] = {}
    torch_version: str | None = None
    for line in path.read_text(encoding="ascii").splitlines():
        words = line.split()
        if len(words) == 2 and words[0] == "digest":
            digest = int(words[1])
        elif len(words) == 2 and words[0] == "torch":
            torch_version = words[1]
        elif len(words) == 3 and words[0] == "struct":
            sizes[words[1]] = int(words[2])
            offsets.setdefault(words[1], {})
            field_types.setdefault(words[1], {})
        elif len(words) == 5 and words[0] == "field":
            offsets.setdefault(words[1], {})[words[2]] = int(words[3])
            field_types.setdefault(words[1], {})[words[2]] = words[4]
        elif len(words) == 3 and words[0] == "constant":
            constants[words[1]] = int(words[2])
        elif len(words) >= 4 and words[0] == "entry" and words[1] in ENTRY_LIBRARIES:
            entries[words[2]] = EntryLine(words[1], words[3], tuple(words[4:]))
        else:
            raise CrucibleAbiMismatchError(f"{path} holds the line {line!r}, which is no line of the table of "
                                           f"vessel/torch/layout_table.cpp")
    if digest is None:
        raise CrucibleAbiMismatchError(f"{path} holds no digest line")
    return LayoutTable(digest, sizes, offsets, field_types, constants, entries, torch_version)


def layout_note(path: str) -> LayoutNote | None:
    """Read the layout note of the ELF library at PATH, or give None for a library with no note.

    Raises:
        RuntimeError: If the file is not a 64-bit little-endian ELF object,
            or if it holds a malformed note, or a layout note of a size other
            than 8 bytes
    """
    for note in crucible_notes(path):
        if note.note_type != _NOTE_TYPE_LAYOUT:
            continue
        if len(note.descriptor) != _LAYOUT_DESCRIPTOR_SIZE:
            raise RuntimeError(f"{path} holds a layout note of {len(note.descriptor)} bytes, and THE NOTE of "
                               f"vessel/torch/layout_note.h gives 8")
        return LayoutNote(int.from_bytes(note.descriptor, "little"), note.offset)
    return None


def check_layout(path: str, rebuild: str) -> LayoutTable:
    """Refuse the library at path before its load when its layout is not the layout of its build.

    The table comes from the directory of the library.  rebuild is the build
    command that the message names.  Gives the table, for the second guard
    after the load.

    Raises:
        CrucibleAbiMismatchError: If the directory holds no table, if the
            library has no layout note or a note that differs from the
            table, or if a mirror differs from the table (check_mirrors)
    """
    table = read_layout_table(Path(path).parent)
    note = layout_note(path)
    if note is None or note.digest != table.digest:
        observed = "none" if note is None else str(note.digest)
        raise CrucibleAbiMismatchError(
            f"{Path(path).name} has a layout that is not the layout of its build:\n"
            f"  library       : {path}\n"
            f"  layout note   : {observed}\n"
            f"  layout table  : {table.digest} ({Path(path).parent / LAYOUT_TABLE})\n"
            f"The two vessel libraries share the layout of the Vigil and of the C ABI.  Rebuild the libraries:\n"
            f"{rebuild}")
    if _pair_layout.digest is not None and note.digest != _pair_layout.digest:
        raise CrucibleAbiMismatchError(
            f"{Path(path).name} has a layout other than the vessel library that this process loaded first:\n"
            f"  library        : {path}\n"
            f"  layout note    : {note.digest}\n"
            f"  first library  : {_pair_layout.path} ({_pair_layout.digest})\n"
            f"The two vessel libraries read one Vigil, so they come from one build.  Give CRUCIBLE_BUILD_DIR the "
            f"build of the two libraries, or rebuild them:\n{rebuild}")
    check_mirrors(table)
    return table


class PairLayout:
    """The layout of the pair of vessel libraries of this process: the digest and the path of the first library.

    The two libraries read one Vigil, so each library that loads after the
    first must have its digest (check_layout).  The first load of the process
    fixes the digest (fix_pair_layout), and a library that a check refuses
    fixes nothing.  The loads run on the thread that starts a session.
    """

    def __init__(self) -> None:
        """Start with no library."""
        self.digest: int | None = None
        self.path = ""


_pair_layout = PairLayout()


def fix_pair_layout(path: str, table: LayoutTable) -> None:
    """Fix the digest of the pair at the digest of the library at path, when no library loaded before it."""
    if _pair_layout.digest is None:
        _pair_layout.digest = table.digest
        _pair_layout.path = path


class DeclaredEntries:
    """The C entries of one loaded library, each declared from its entry line of the layout table.

    Each entry of the library that the table names is an attribute, with the
    restype and the argtypes of the type words of its line (ctypes_of_word).
    A name that the table does not give is no attribute, so its read raises
    AttributeError, and no call reaches an entry with the default int return
    of ctypes.  path is the file of the library, and table the layout table
    of its build.  Complexity: linear in the entry lines of the table.
    """

    def __init__(self, library: Any, kind: str, path: str, table: LayoutTable,
                 names: Iterable[str] | None = None) -> None:
        """Declare each entry of the library kind of table, or only the entries of names.

        Raises:
            CrucibleAbiMismatchError: If the library exports no entry of a line
                of kind, or if the table has no line of kind for a name of names
        """
        self.path = path
        self.table = table
        wanted = None if names is None else tuple(names)
        lines = {name: line for name, line in table.entries.items()
                 if line.library == kind and (wanted is None or name in wanted)}
        missing = [name for name in wanted or () if name not in lines]
        for name, line in lines.items():
            try:
                function = getattr(library, name)
            except AttributeError:
                missing.append(name)
                continue
            function.restype = ctypes_of_word(line.result)
            function.argtypes = [ctypes_of_word(word) for word in line.parameters]
            setattr(self, name, function)
        if missing:
            raise CrucibleAbiMismatchError(
                f"{path} exports no entry {', '.join(missing)} of the {kind} entries of its layout table.  "
                f"Build the library again:\n{VESSEL_BUILD}")


def check_mirrors(table: LayoutTable) -> None:
    """Refuse each ctypes Structure of MIRRORS whose size, field offsets or field types differ from the layout table.

    A field type is the type word of its ctypes type (word_of_ctypes), so a
    field of int8 against a member of uint8 is refused, although its size and
    its offset are the same.  ctypes has no const, so the check compares the
    two words with no const mark: a POINTER field mirrors a member that points
    to a const element.  Complexity: O(fields of the mirrors).

    Raises:
        CrucibleAbiMismatchError: If the table names no such struct, or if
            the size, the names, the offsets or the types of the fields differ
    """
    for name, mirror in MIRRORS.items():
        if name not in table.sizes:
            raise CrucibleAbiMismatchError(f"the layout table names no struct {name}, which {mirror.__name__} of "
                                           f"crucible_native.py mirrors.  Rebuild the libraries:\n{VESSEL_BUILD}")
        expected = {field: (offset, table.field_types[name][field].replace(_CONST_MARK, ""))
                    for field, offset in table.offsets[name].items()}
        observed = {field: (getattr(mirror, field).offset, word_of_ctypes(kind).replace(_CONST_MARK, ""))
                    for field, kind, *_ in mirror._fields_}
        if ctypes.sizeof(mirror) != table.sizes[name] or observed != expected:
            raise CrucibleAbiMismatchError(
                f"{mirror.__name__} of crucible_native.py does not mirror {name} of vessel_api.h:\n"
                f"  ctypes size, offsets and types : {ctypes.sizeof(mirror)} {observed}\n"
                f"  C size, offsets and types      : {table.sizes[name]} {expected}\n"
                f"Make the fields of the Structure the fields of the struct, in their order and types.")
    for prefix, mirror_enum in MIRRORED_CONSTANTS.items():
        expected_values = {name[len(prefix):]: value for name, value in table.constants.items()
                           if name.startswith(prefix)}
        observed_values = {member.name: int(member.value) for member in mirror_enum}
        if observed_values != expected_values:
            raise CrucibleAbiMismatchError(
                f"{mirror_enum.__name__} of crucible_native.py does not mirror the constants {prefix}* of "
                f"vessel_api.h:\n"
                f"  Python values : {observed_values}\n"
                f"  C values      : {expected_values}\n"
                f"Give the enum the names and the values of the C constants.")


def check_loaded_layout(digest_entry: Any, path: str, table: LayoutTable) -> None:
    """Refuse a loaded library whose layout entry gives a digest other than the digest of the table.

    The second guard of the layout of a library, after the check of the note.
    digest_entry is the declared entry that gives the digest of the library.

    Raises:
        CrucibleAbiMismatchError: If the entry gives a different digest
    """
    observed = int(digest_entry())
    if observed != table.digest:
        raise CrucibleAbiMismatchError(f"{path} gives the layout digest {observed} after the load, and its layout "
                                       f"table holds {table.digest}.  Rebuild the libraries:\n{VESSEL_BUILD}")


def load_vessel_library(lib_path: str | None = None) -> DeclaredEntries:
    """Load libcrucible_vessel.so, and return its declared entries once its layout is the layout of its build.

    lib_path names the library, or None to search the build directories
    (_find_lib).  Each wrapper of the vessel library loads it through this
    function, so no wrapper reads a library of a different layout, and each
    entry has the declaration of its line of the layout table.

    Raises:
        RuntimeError: If no library is found, or if it needs a sanitizer
            runtime that the process does not hold (checked_lib_path).
        CrucibleAbiMismatchError: If the layout of the library or of a
            mirror is not the layout of the build, or if it is not the layout
            of the library that the process loaded first (check_layout)
    """
    path = checked_lib_path(VESSEL_LIBRARY, lib_path, RELEASE_BUILD)
    table = check_layout(path, RELEASE_BUILD)
    entries = DeclaredEntries(ctypes.CDLL(path), VESSEL_ENTRIES, path, table)
    check_loaded_layout(entries.crucible_layout_digest, path, table)
    fix_pair_layout(path, table)
    return entries


# The most enumerators that read_tls_modes reads: one for each value of the
# uint8_t base of c10::CrucibleMode.
_MAX_TLS_MODES = 256


def read_tls_modes(entries: DeclaredEntries) -> dict[str, int]:
    """Read the name and the value of each enumerator of c10::CrucibleMode from the loaded dispatch library.

    The library reads them from the patched enum by reflection, and gives
    them through crucible_dispatch_mode_entry.  Complexity: one call for each
    enumerator.
    """
    entry = entries.crucible_dispatch_mode_entry
    modes: dict[str, int] = {}
    for index in range(_MAX_TLS_MODES):
        value = ctypes.c_uint8(0)
        name = ctypes.c_char_p(None)
        if entry(ctypes.c_uint32(index), ctypes.byref(value), ctypes.byref(name)) != 1:
            break
        if name.value is not None:
            modes[name.value.decode("ascii")] = int(value.value)
    return modes


def check_tls_modes(observed: dict[str, int], path: str) -> None:
    """Refuse a dispatch library whose enumerators of c10::CrucibleMode differ from TlsMode.

    Raises:
        CrucibleAbiMismatchError: If a name or a value differs
    """
    expected = {member.name: int(member.value) for member in TlsMode}
    if observed != expected:
        raise CrucibleAbiMismatchError(
            f"TlsMode of crucible_native.py does not mirror c10::CrucibleMode of the dispatch library {path}:\n"
            f"  Python values : {expected}\n"
            f"  C values      : {observed}\n"
            f"Give TlsMode the names and the values of c10::CrucibleMode of "
            f"patches/pytorch-crucible-integration.patch.")


def check_torch_version(table: LayoutTable, path: str) -> None:
    """Refuse the dispatch library at path when the process holds another PyTorch than the one of the build.

    The library reads objects of PyTorch by the layout of the headers of its
    build.  So a PyTorch of another version can lack a symbol of the library, or
    move a field that the library reads.

    Raises:
        CrucibleAbiMismatchError: If torch.__version__ differs from the version in the layout table
    """
    if table.torch_version != torch.__version__:
        raise CrucibleAbiMismatchError(
            f"{Path(path).name} needs the PyTorch of its build, and this process holds another one:\n"
            f"  library             : {path}\n"
            f"  PyTorch of the build: {table.torch_version}\n"
            f"  PyTorch here        : {torch.__version__} ({Path(torch.__file__).parent})\n"
            f"Run the program with the Python of the environment that TORCH_DIR of the build names, or build the "
            f"vessel with the PyTorch of this process, which needs the two patches of patches/:\n{VESSEL_BUILD}")


def load_dispatch_library(lib_path: str | None = None) -> DeclaredEntries:
    """Load libcrucible_dispatch.so, and return its declared entries once its layout is the layout of its build.

    lib_path names the library, or None to search the build directories
    (_find_lib).  The wrapper of the dispatch library loads it through this
    function.  The load runs the global constructors of the library, and
    they register its kernels and its fallback for DispatchKey::Crucible.
    The checks of the layout and of the version of PyTorch read files before
    the load, so a refused library registers no kernel, and the process can
    load a rebuilt library.  After the load, the modes of the library must be
    the modes of TlsMode (check_tls_modes).  A refused library gets no mode
    from this package, so its fallback records nothing.

    Raises:
        RuntimeError: If no library is found, or if it needs a sanitizer
            runtime that the process does not hold (checked_lib_path).
        CrucibleAbiMismatchError: If the layout of the library or of a
            mirror is not the layout of the build, or if it is not the layout
            of the library that the process loaded first (check_layout), or
            if the process holds another PyTorch (check_torch_version), or if
            its modes differ from TlsMode (check_tls_modes)
    """
    path = checked_lib_path(DISPATCH_LIBRARY, lib_path, VESSEL_BUILD)
    table = check_layout(path, VESSEL_BUILD)
    check_torch_version(table, path)
    entries = DeclaredEntries(ctypes.CDLL(path), DISPATCH_ENTRIES, path, table)
    check_loaded_layout(entries.crucible_dispatch_layout_digest, path, table)
    fix_pair_layout(path, table)
    check_tls_modes(read_tls_modes(entries), path)
    return entries


# The entries of the dispatch library that read a PyTorch object by its
# address.  Each one reads the object only while the calling thread holds the
# GIL (gil_held.h), and it gives its refusal and reads nothing with no GIL.
GIL_ENTRIES: tuple[str, ...] = ("crucible_dispatch_storage_generation", "crucible_dispatch_mode_op")


def is_gil_enabled() -> bool:
    """Tell if the interpreter runs with a GIL, which a GIL entry needs.

    A free-threaded interpreter runs Python threads at the same time, so the
    GIL that a call holds keeps no other thread out of a read.
    """
    return getattr(sys, "_is_gil_enabled", lambda: True)()


def load_gil_entries(entries: DeclaredEntries) -> DeclaredEntries:
    """Load the dispatch library of entries a second time through ctypes.PyDLL, for the entries of GIL_ENTRIES.

    The dynamic loader gives the same library, so the two objects call the
    same code and the same globals.  A call through the PyDLL object keeps the
    GIL, and a call through the CDLL object releases it.  So the wrapper calls
    each entry of GIL_ENTRIES only through the entries that this function
    returns.

    Raises:
        CrucibleAbiMismatchError: If the library or its layout table has no
            entry of a name of GIL_ENTRIES
    """
    return DeclaredEntries(ctypes.PyDLL(entries.path), DISPATCH_ENTRIES, entries.path, entries.table, GIL_ENTRIES)


# =====================================================================
# Vessel C API wrapper (Vigil lifecycle + trace export)
# =====================================================================

class _VesselLib:
    """Ctypes wrapper for libcrucible_vessel.so — Vigil lifecycle + queries."""

    def __init__(self, lib_path: str | None = None) -> None:
        """Load the vessel library once its layout is the layout of its build (load_vessel_library).

        Each entry has the declaration of its line of the layout table.  Each
        entry that takes a handle gives a HandleStatus, and it writes its value
        through its last argument, a pointer, only with the status LIVE.
        """
        self._lib = load_vessel_library(lib_path)
        # The block and the arrays of op_addresses, kept for each thread.  The
        # library is a CDLL, so a call drops the GIL, and one instance can
        # serve two threads.  Arrays of one thread are thus never the target
        # of a call of another thread.
        self._address_blocks = threading.local()

    def _address_block(self) -> tuple[Any, Any, Any, Any]:
        """The arrays, the block and its pointer that op_addresses keeps for the calling thread."""
        kept = getattr(self._address_blocks, "kept", None)
        if kept is None:
            kept = self._address_blocks.kept = self._make_address_block(OP_ADDRESS_CAPACITY)
        return kept

    @staticmethod
    def _make_address_block(capacity: int) -> tuple[Any, Any, Any, Any]:
        """Make the arrays of CAPACITY words of each side, their CrucibleOpAddresses block, and a pointer to it."""
        inputs = (ctypes.c_void_p * capacity)()
        outputs = (ctypes.c_void_p * capacity)()
        block = CrucibleOpAddresses(inputs=ctypes.cast(inputs, ctypes.POINTER(ctypes.c_void_p)),
                                    outputs=ctypes.cast(outputs, ctypes.POINTER(ctypes.c_void_p)),
                                    input_capacity=capacity, output_capacity=capacity)
        return inputs, outputs, block, ctypes.pointer(block)

    def _read(self, name: str, h: int, value_type: type[Any]) -> Any:
        """The value that the query NAME of the vessel library writes for the handle H.

        Raises:
            CrucibleHandleError: If the library refuses the handle (check_handle_status)
        """
        value = value_type(0)
        check_handle_status(getattr(self._lib, name)(h, ctypes.byref(value)), name)
        return value.value

    def create(self, eager_numerics: int) -> int:
        """Create a Vigil under the eager word of the attach, and return its handle.

        The calling thread holds the Vigil.  The Vigil takes the configuration
        of the environment of the process at this call (configuration_of).

        Args:
            eager_numerics: The eager word, as crucible_dispatch_eager_numerics gives it

        Returns:
            The handle of the Vigil, a word that is not 0

        Raises:
            ValueError: If the library refuses the word, which names a bit that EagerNumerics does not name, or the
                record of the configuration
            CrucibleWrongThreadError: If another thread holds a live Vigil of the process
            CrucibleFullError: If the process holds the most live Vigils
            CrucibleNoThreadError: If the host refuses a thread of the background pipeline
            CrucibleNoMemoryError: If the host refuses memory of a part that the error names.  Other refused memory ends
                the process
        """
        handle = ctypes.c_uint64(0)
        configuration = configuration_of(os.environ)
        result = self._lib.crucible_create(eager_numerics, ctypes.byref(configuration), ctypes.byref(handle))
        if result == HandleStatus.REFUSED:
            raise ValueError(f"crucible_create refuses the eager word {eager_numerics:#x} or the record of the "
                             f"configuration: the word names a bit that EagerNumerics of crucible/NumericalRecipe.h "
                             f"does not name, or the record breaks the rule of CrucibleConfiguration of vessel_api.h")
        check_handle_status(result, "crucible_create")
        return handle.value

    def observe_eager_numerics(self, h: int, eager_numerics: int) -> bool:
        """Give the Vigil the eager word of a region entry, and give False when the library refuses the word.

        Raises:
            CrucibleHandleError: If the library refuses the handle
        """
        result = self._lib.crucible_observe_eager_numerics(h, eager_numerics)
        if result == HandleStatus.REFUSED:
            return False
        check_handle_status(result, "crucible_observe_eager_numerics")
        return True

    def active_content_hash(self, h: int) -> int:
        """The content hash of the active region, or 0 when the Vigil has no region."""
        return self.status(h).active_content_hash

    def destroy(self, h: int) -> None:
        """Destroy the Vigil behind one handle.  The handle is then stale.

        Raises:
            CrucibleStaleHandleError: If no live Vigil has the handle, such as for a second destroy
            CrucibleWrongThreadError: If another thread holds the Vigil
            CrucibleBusyHandleError: If an op of the Vigil runs on this thread
        """
        check_handle_status(self._lib.crucible_destroy(h), "crucible_destroy")

    def release_claim(self, h: int) -> None:
        """Give up the hold of this thread on the Vigil, so the next call on any thread holds it.

        Raises:
            CrucibleHandleError: If the library refuses the handle
        """
        check_handle_status(self._lib.crucible_release_claim(h), "crucible_release_claim")

    def flush(self, h: int) -> None:
        """Wait until the background thread of the Vigil processed each recorded op and the exit of each forward.

        So the region of a forward that ended before the call is there after it.

        crucible_flush writes 1 when the work is complete, and 0 when the
        background thread stopped first.  The ops after the stop stay
        unprocessed, so a stop is an error, as in crucible_mode.  In a child of
        a fork no background thread runs, so an op of the child gives that error.
        A host that refuses the background thread memory for the next op gives it
        too, and a later flush can complete.

        Raises:
            RuntimeError: If the background thread stopped before the flush completed, got no memory for an op, or runs
                only in the parent
            CrucibleHandleError: If the library refuses the handle
        """
        if self._read("crucible_flush", h, ctypes.c_uint32) == 0:
            raise RuntimeError(FLUSH_NOT_COMPLETE)

    def status(self, h: int) -> CrucibleStatus:
        """The status of the Vigil behind the handle H in one block (crucible_read_status).

        One call reads each field, so a caller that needs two or more fields
        reads this block once.  Each method below reads one field of it.

        Raises:
            CrucibleHandleError: If the library refuses the handle (check_handle_status)
        """
        block = CrucibleStatus()
        check_handle_status(self._lib.crucible_read_status(h, ctypes.byref(block)), "crucible_read_status")
        return block

    def memory_policy(self, h: int) -> MemoryPolicy:
        """The memory policy that the create of the Vigil gave this thread (crucible_read_memory_policy).

        Raises:
            CrucibleHandleError: If the library refuses the handle (check_handle_status)
        """
        return MemoryPolicy(self._read("crucible_read_memory_policy", h, ctypes.c_uint32))

    def is_compiled(self, h: int) -> bool:
        """True once the Vigil replays a region instead of recording one."""
        return bool(self.status(h).is_compiled)

    def compiled_iterations(self, h: int) -> int:
        """The number of iterations the Vigil has replayed."""
        return self.status(h).compiled_iterations

    def diverged_count(self, h: int) -> int:
        """The number of times a replayed operation failed its guard."""
        return self.status(h).diverged_count

    def bg_iterations(self, h: int) -> int:
        """The number of iteration boundaries the background thread found."""
        return self.status(h).bg_iterations

    def ring_size(self, h: int) -> int:
        """The number of entries waiting in the TraceRing."""
        return self.status(h).ring_size

    def metalog_size(self, h: int) -> int:
        """The number of entries waiting in the MetaLog."""
        return self.status(h).metalog_size

    def export_crtrace(self, h: int, path: str) -> CrucibleExportResult:
        """Flush, then write the active region to one .crtrace file, in one call, and give the result.

        The result tells if the flush completed and if the library wrote the
        file, and it gives the ops of the active region and the iterations of
        the background after the flush.  The library takes only an absolute
        path, so a relative path of the user becomes absolute here, from the
        current directory of the call.  The join keeps each part of the path
        as the user wrote it.  Thus the library still sees and refuses a ".."
        part, and the join follows no symbolic link.

        The library writes only beneath the vessel root and beneath the
        temporary directory of the host.  The vessel root is the directory of
        CRUCIBLE_VESSEL_ROOT in the environment of the call, made absolute in
        the same way, or no root when the variable is absent or empty.

        Raises:
            CrucibleHandleError: If the library refuses the handle
        """
        result = CrucibleExportResult()
        absolute = os.path.join(os.getcwd(), os.fspath(path))
        named_root = os.environ.get("CRUCIBLE_VESSEL_ROOT", "")
        vessel_root = os.path.join(os.getcwd(), named_root).encode() if named_root else None
        check_handle_status(
            self._lib.crucible_export_crtrace(h, absolute.encode(), vessel_root, ctypes.byref(result)),
            "crucible_export_crtrace")
        return result

    def active_num_ops(self, h: int) -> int:
        """The number of operations in the active region."""
        return self.status(h).active_num_ops

    def op_addresses(self, h: int) -> OpAddresses:
        """The slot address of each input and each output of the current op of the replay (crucible_op_addresses).

        An address is 0 for a slot with none.  One call reads both sides into
        the arrays that the wrapper keeps for the calling thread.  An op with
        more positions than the arrays grows them, and takes a second call.
        Complexity: O(the positions of the op).

        Raises:
            CrucibleNotReplayingError: If the Vigil records, so it has no address
            CrucibleNoMemoryError: If the host refuses the pool, which the first call of a replay takes
            CrucibleHandleError: If the library refuses the handle (check_handle_status)
            ValueError: If no op matched since the start of the replay
        """
        inputs, outputs, block, pointer = self._address_block()
        while True:
            check_handle_status(self._lib.crucible_op_addresses(h, pointer), "crucible_op_addresses")
            if block.num_inputs <= len(inputs) and block.num_outputs <= len(outputs):
                return OpAddresses([address or 0 for address in inputs[:block.num_inputs]],
                                   [address or 0 for address in outputs[:block.num_outputs]])
            inputs, outputs, block, pointer = self._address_blocks.kept = self._make_address_block(
                max(block.num_inputs, block.num_outputs))

    def _count_into(self, name: str, h: int, buffer: Any, capacity: int) -> int:
        """The count that the array query NAME writes for the handle H, with at most CAPACITY items into BUFFER."""
        count = ctypes.c_uint32(0)
        check_handle_status(getattr(self._lib, name)(h, buffer, capacity, ctypes.byref(count)), name)
        return count.value

    def active_region_slots(self, h: int) -> list[RegionSlot]:
        """The slots of the memory plan of the active region, in the order of the plan.  O(n) in the slots.

        Raises:
            RuntimeError: If the count of the slots changes between the read of the count and the read of the slots
        """
        count = self._count_into("crucible_active_region_slots", h, None, 0)
        slots = (CrucibleSlot * count)()
        written = self._count_into("crucible_active_region_slots", h, slots, count)
        if written != count:
            raise RuntimeError(f"the plan of the active region went from {count} to {written} slots between two reads.  "
                               f"Read the slots on the thread of the session, between two ops")
        return [RegionSlot(slot.slot_id, slot.offset_bytes, slot.nbytes, slot.birth_op, slot.death_op, slot.dtype,
                           bool(slot.is_external)) for slot in slots]

    def active_pool_bytes(self, h: int) -> int:
        """The bytes of the pool of the plan of the active region, or 0 when the Vigil has no region or no plan."""
        return self.status(h).active_pool_bytes

    def bound_scalars(self, h: int) -> list[BoundScalar]:
        """The data slots of the region of the last activation or switch, in the order of the ops.  O(n) in the slots.

        Raises:
            RuntimeError: If the count of the slots changes between the read of the count and the read of the slots
        """
        count = self._count_into("crucible_bound_scalars", h, None, 0)
        bound = (CrucibleBoundScalar * count)()
        written = self._count_into("crucible_bound_scalars", h, bound, count)
        if written != count:
            raise RuntimeError(f"the region went from {count} to {written} data slots between two reads.  "
                               f"Read the slots on the thread of the session, between two ops")
        return [BoundScalar(item.op_index, item.slot, item.value) for item in bound]


# The replay module of each path, loaded one time for the process.  Each exec
# of the module takes the dict watcher of its library, and an interpreter
# gives only a few watcher ids, so a session never execs the module again.
_REPLAY_MODULES: dict[Path, Any] = {}


def load_replay_module(path: Path) -> Any:
    """Give the replay module _crucible_replay at path, which the first call for the path loads (replay_module.cpp).

    The module links the dispatch library, so the loader binds it to the copy
    of the library that this process holds already.  The loaded module stays
    for the process.

    Raises:
        CrucibleAbiMismatchError: If no replay module exists at path
    """
    module = _REPLAY_MODULES.get(path)
    if module is not None:
        return module
    spec = importlib.util.spec_from_file_location("_crucible_replay", path)
    if spec is None or spec.loader is None or not path.is_file():
        raise CrucibleAbiMismatchError(
            f"the build holds no replay module at {path}.  Build the vessel again:\n{VESSEL_BUILD}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    _REPLAY_MODULES[path] = module
    return module


# The writes of torch.Tensor by the sessions of this process since the last call of give_back_tensor_tags, and the count
# with which a session that wraps no model gives the tags back too.
_TENSOR_WRITES = [0]
_MOST_TENSOR_WRITES = 500


def give_back_tensor_tags(module: Any) -> None:
    """Give torch.Tensor and each class below it the version tags back that the sessions of this process took.

    A class gets 1000 version tags in its life.  After a write of the class, the next read of an attribute takes one, also
    for each class below it.  Each session writes torch.Tensor.backward two times.  With no tag left, CPython caches no
    attribute of the class for any code, and it gives no event for a change, so no model gets a plan.

    One write takes one tag at most.  So a class can get more tags back than the sessions took, and it then has more than
    1000 for the writes of the program.  Linear in the classes.
    """
    writes, _TENSOR_WRITES[0] = _TENSOR_WRITES[0], 0
    waiting, seen = [torch.Tensor], set()
    while waiting:
        cls = waiting.pop()
        if id(cls) not in seen:
            seen.add(id(cls))
            module.give_back_tags(cls, writes)
            waiting.extend(type.__subclasses__(cls))


# =====================================================================
# Dispatch library wrapper (TLS accessors from crucible_fallback.cpp)
# =====================================================================

class _DispatchLib:
    """Ctypes wrapper for libcrucible_dispatch.so — TLS state + scope."""

    def __init__(self, lib_path: str | None = None) -> None:
        """Load the dispatch library once its layout is the layout of its build (load_dispatch_library)."""
        # Ensure torch._C is loaded first (provides libc10 symbols).
        import torch._C  # noqa: F401
        # The load registers the C++ fallback (load_dispatch_library).  Each
        # entry has the declaration of its line of the layout table.
        self._lib = load_dispatch_library(lib_path)
        # The entries that read a PyTorch object, which keep the GIL.  The
        # wrapper calls them only through these entries.
        self._gil_lib = load_gil_entries(self._lib)
        # The library reads the generation of a storage from the StorageImpl
        # of the patched PyTorch.  A libc10 with no generation fails the load
        # above, and a libc10 of another version fails here.
        abi = self._lib.crucible_dispatch_storage_generation_abi()
        if abi != EXPECTED_STORAGE_GENERATION_ABI:
            raise CrucibleAbiMismatchError(
                f"the libc10 of this PyTorch gives the storage generation version {abi}, and the dispatch library "
                f"reads the version {EXPECTED_STORAGE_GENERATION_ABI}.  Install the wheel of the PyTorch with "
                f"patches/pytorch-crucible-storage-generation.patch, and build the vessel again:\n{VESSEL_BUILD}")
        # The replay module, from the first replay_module() on.
        self._replay_module: Any = None

    def eager_numerics(self) -> int:
        """The eager word of this thread, which the Vigil folds into the hash of each region."""
        bits = ctypes.c_uint32(0)
        self._check(self._lib.crucible_dispatch_eager_numerics(ctypes.byref(bits)), "crucible_dispatch_eager_numerics")
        return bits.value

    def tensor_refusals(self) -> dict[str, int]:
        """The count of the tensors of each kind that the record path refused in the process, by the name of the kind.

        The names are the enumerators of TensorKind of tensor_kind.h, which the library gives with each count
        (crucible_dispatch_tensor_refusal_entry).  A supported kind counts 0.  Complexity: one call for each kind.
        """
        counts: dict[str, int] = {}
        index = 0
        while True:
            count = ctypes.c_uint64(0)
            name = ctypes.c_char_p(None)
            if self._lib.crucible_dispatch_tensor_refusal_entry(ctypes.c_uint32(index), ctypes.byref(count),
                                                                 ctypes.byref(name)) != 1:
                return counts
            counts[(name.value or b"").decode("ascii")] = count.value
            index += 1

    def last_error_text(self) -> str:
        """The text of the last error of PyTorch on this thread, which an entry of the library gave as FOREIGN_ERROR.

        The library keeps at most 208 bytes of the text.  A longer text ends with a cut mark that gives the full
        length of the text of PyTorch.
        """
        buffer = ctypes.create_string_buffer(FOREIGN_ERROR_BUFFER_BYTES)
        length = ctypes.c_uint32(0)
        status = self._lib.crucible_dispatch_last_error(buffer, FOREIGN_ERROR_BUFFER_BYTES, ctypes.byref(length))
        check_handle_status(status, "crucible_dispatch_last_error")
        kept = buffer.value
        text = kept.decode("utf-8", errors="replace")
        if length.value > len(kept):
            text += f" [cut: {len(kept)} of {length.value} bytes]"
        return text

    def _check(self, status: int, entry: str) -> None:
        """Raise the error of the status that the entry ENTRY of this library gave, and return for LIVE.

        Raises:
            RuntimeError: For FOREIGN_ERROR, with the text of the error of PyTorch
            CrucibleHandleError, ValueError: For the other statuses, as check_handle_status gives them
        """
        if status == HandleStatus.FOREIGN_ERROR:
            raise RuntimeError(f"{entry}: PyTorch raised an error: {self.last_error_text()}")
        check_handle_status(status, entry)

    def open_session(self, options: int) -> CrucibleSession:
        """Open a session of a new Vigil in one call (crucible_dispatch_open_session), and give its block.

        The open reads the eager word of this thread and creates the Vigil
        under it.  The option RECORD sets the TLS mode RECORD and the TLS
        context of this thread to the Vigil.  A failed open undoes each step
        before the step that failed, so it leaves no live Vigil and no TLS
        state.  An error of a signal handler after the call closes the session
        again, because no caller has its block.

        Raises:
            CrucibleHandleError: If the create of the Vigil or a step after it
                refuses, such as CrucibleWrongThreadError while another thread
                holds the live Vigils of the process
            CrucibleNoThreadError: If the host refuses a thread of the background pipeline
            CrucibleNoMemoryError: If the host refuses memory of a part that the error names.  Other refused memory ends
                the process
        """
        # The block keeps a reference to the record, so the record lives as long as the block.
        session = CrucibleSession(options=options, configuration=ctypes.pointer(configuration_of(os.environ)))
        try:
            status = self._lib.crucible_dispatch_open_session(ctypes.byref(session))
            self._check(status, f"crucible_dispatch_open_session (the step {SessionStep(session.step).name})")
        except BaseException:
            if session.handle:
                self.close_session(session)
            raise
        return session

    def close_session(self, session: CrucibleSession) -> None:
        """Close the session of the block of its open in one call (crucible_dispatch_close_session).

        The close clears the TLS mode, context and scope of this thread (the
        option RECORD), and ends the Vigil.  A close that stopped at the end
        of the Vigil only ends it when it runs again.

        Raises:
            CrucibleHandleError: If the end of the Vigil refuses, such as
                CrucibleWrongThreadError on a thread that does not hold the
                live Vigils of the process
        """
        status = self._lib.crucible_dispatch_close_session(ctypes.byref(session))
        check_handle_status(status, f"crucible_dispatch_close_session (the step {SessionStep(session.step).name})")

    def storage_generation(self, tensor: Any) -> int:
        """The word of the generation of the storage of tensor that fill_meta gives it at this time.

        The known generation of the data block of the StorageImpl of the
        tensor (storage_generation.h).  The call keeps the GIL (GIL_ENTRIES),
        so no other Python thread drops the storage during the read.  The word
        0 tells that the entry read nothing.

        Raises:
            RuntimeError: If the interpreter runs with no GIL, because then no
                GIL keeps the other threads out of the read
        """
        if not is_gil_enabled():
            raise RuntimeError("the interpreter runs with no GIL, so the dispatch library reads no PyTorch "
                               "object by its address.  Use an interpreter with the GIL")
        return self._gil_lib.crucible_dispatch_storage_generation(ctypes.c_void_p(tensor.untyped_storage()._cdata))

    def generation_at(self, address: int) -> int:
        """The word of the generation of the StorageImpl at an address (storage_generation).  The caller holds the
        storage."""
        return self._gil_lib.crucible_dispatch_storage_generation(address)

    @property
    def mode_op(self) -> Any:
        """The entry crucible_dispatch_mode_op, which takes a pointer to a CrucibleModeOpArgs block.

        One call fills the record of each tensor of the op, reads the op flags
        from the thread, dispatches the op, and gives a CrucibleModeOpResult:
        the result of the dispatch and the compiled state.  On region entry it
        gives the Vigil the eager
        word of the thread.  The call keeps the GIL (GIL_ENTRIES), so no other
        Python thread drops a tensor during the read.  The caller makes sure
        that the interpreter has the GIL (is_gil_enabled), and it reads the
        handle status of the result (check_handle_status).
        """
        return self._gil_lib.crucible_dispatch_mode_op

    def replay_module(self) -> Any:
        """The replay module _crucible_replay beside this library, loaded one time for the process (load_replay_module).

        Raises:
            CrucibleAbiMismatchError: If the build holds no replay module
        """
        if self._replay_module is None:
            # The first suffix names this version of Python, as EXT_SUFFIX of sysconfig.  sysconfig reads a file of some
            # hundred values for it, which takes 2 ms of the first call of enable_region_replay.
            path = Path(self._gil_lib.path).parent / ("_crucible_replay" + importlib.machinery.EXTENSION_SUFFIXES[0])
            self._replay_module = load_replay_module(path)
        return self._replay_module

    def replay_prepare(self, handle: int, pins: ReplayPins, args: tuple[Any, ...], returned: tuple[Any, ...],
                       has_drawn: bool) -> PrepareResult:
        """Build the plan of the replayed region for the bound tensors of pins and args, and watch the state of pins.
        Each replay compares the facts of the tensors that the forward asked (pins.asked_tensors), such as their sizes.

        The Vigil followed the last forward eagerly between arm and disarm of
        the module, so each external slot of its region holds the storage of
        that forward, and the watch of the outputs holds each storage that an
        op gave.  returned holds the tensors that this forward returned, each
        one time.  The plan gives the tensors of the same values, and an object
        that no op gave has the outcome OUTPUT.  has_drawn tells whether that
        forward changed the state of the default generator of the CPU.  The
        module watches the
        dicts, the globals, the types and the functions of pins, and each
        replay compares the references of its cells and its objects.  Each
        outcome other than DONE gives no plan and no watch.  The plan is an
        object of Python that the garbage collector sees, and the weights that
        it holds go with it.

        Raises:
            RuntimeError: If PyTorch raised an error in the build of the plan
            CrucibleHandleError: If the library refuses the handle
        """
        module = self.replay_module()
        try:
            code, name, index, can_draw, plan = module.prepare(handle, pins.pinned_state(), tuple(pins.bound),
                                                               pins.asked_tensors, args, returned, has_drawn)
        except module.HandleStatusError as error:
            check_handle_status(error.args[0], "_crucible_replay.prepare")
            raise
        return PrepareResult(REPLAY_OUTCOMES[code], name, index, can_draw, plan)

    def replay_scan(self, handle: int, model: int) -> PrepareResult:
        """Look for a refused op in the region that the next forward of the model with a number replays.

        The result is the one of a prepare with no plan.  The scan needs no trace of the forward, and it knows nothing of
        the draws of the forward and of its tensors, so only OUTCOMES_OF_REGION refuse the region.

        Raises:
            CrucibleHandleError: If the library refuses the handle
        """
        module = self.replay_module()
        try:
            code, name, index, can_draw, plan = module.scan(handle, model)
        except module.HandleStatusError as error:
            check_handle_status(error.args[0], "_crucible_replay.scan")
            raise
        return PrepareResult(REPLAY_OUTCOMES[code], name, index, can_draw, plan)

    def replay_drop(self, plan: Any) -> None:
        """End a plan and its watch now, also while something still holds its object.

        The call also drops the plans of this thread that another thread ended,
        such as the garbage collection of a server.  With None for the plan, it
        does this alone.
        """
        if self._replay_module is not None:
            self._replay_module.drop(plan)

    def replay_counts(self) -> dict[str, int]:
        """The counts of the replay module: watched_writes, stale_calls and plans, or zeros with no module.

        plans counts the plans of the process, over each session.
        """
        if self._replay_module is None:
            return {"watched_writes": 0, "stale_calls": 0, "plans": 0}
        return self._replay_module.counts()

    def mark_iteration_entry(self, handle: int) -> bool:
        """Mark the end of the step of an optimizer on the Vigil of handle (crucible_dispatch_mark_iteration_entry).

        The next op that reaches the Vigil is the first op of an iteration: it
        takes the mark into its guard word, and the detector of iterations
        cuts the iterations at these marks first.  A step on a thread that
        holds no Vigil of the handle marks nothing, because that step is no
        step of the loop that the Vigil records.

        Returns:
            True when the Vigil took the mark, and False for WRONG_THREAD

        Raises:
            CrucibleHandleError: If the library refuses the handle for another reason
        """
        status = self._lib.crucible_dispatch_mark_iteration_entry(ctypes.c_uint64(handle))
        if status == HandleStatus.WRONG_THREAD:
            return False
        self._check(status, "crucible_dispatch_mark_iteration_entry")
        return True

    def set_mode(self, mode: TlsMode) -> None:
        """Set the CrucibleState TLS mode for this thread.

        Raises:
            ValueError: If the library refuses the value, because it names no
                enumerator of c10::CrucibleMode.  The mode of the thread stays
        """
        if self._lib.crucible_dispatch_set_tls_mode(ctypes.c_uint8(int(mode))) != 1:
            raise ValueError(f"the dispatch library refuses the TLS mode {int(mode)}, which names no enumerator of "
                             f"c10::CrucibleMode.  Give a member of TlsMode")

    def set_context(self, handle: int) -> None:
        """Set the handle of the Vigil of the CrucibleState TLS of this thread.  The handle 0 clears it.

        Raises:
            CrucibleHandleError: If no live Vigil has the handle, or another thread holds it.  The TLS keeps its handle
        """
        check_handle_status(self._lib.crucible_dispatch_set_tls_context(ctypes.c_uint64(handle)),
                            "crucible_dispatch_set_tls_context")

    def set_scope(self, scope_hash: int) -> None:
        """Set the scope hash the next recorded operations carry."""
        self._lib.crucible_dispatch_set_tls_scope(ctypes.c_uint64(scope_hash))

    def get_mode(self) -> TlsMode:
        """The CrucibleState TLS mode of this thread."""
        return TlsMode(self._lib.crucible_dispatch_get_tls_mode())

    def get_scope(self) -> int:
        """The scope hash of this thread."""
        return self._lib.crucible_dispatch_get_tls_scope()

    def schema_entries(self, handle: int) -> list[tuple[int, str]]:
        """Return all (schema_hash, name) pairs from the two schema tables of the process.

        This thread holds the Vigil of HANDLE for the read, so no other thread
        writes the tables during it.  One call reads each entry into an array
        of the count of the last call (crucible_dispatch_schema_entries).  When
        the tables hold more entries, the entry writes none and gives the
        count, and a second call reads them into an array of that count.  A
        hash registered before the seal and again after it comes two times.
        Complexity: O(entries).

        Raises:
            CrucibleHandleError: If the library refuses the handle, such as
                CrucibleWrongThreadError on a thread that does not hold it
            ValueError: If the library refuses the array
        """
        count = ctypes.c_uint32(0)
        while True:
            capacity = max(count.value, 1)
            entries = (CrucibleSchemaEntry * capacity)()
            status = self._lib.crucible_dispatch_schema_entries(handle, entries, capacity, ctypes.byref(count))
            if status == HandleStatus.REFUSED and count.value > capacity:
                continue
            check_handle_status(status, "crucible_dispatch_schema_entries")
            return [(entry.hash, entry.name.decode("utf-8")) for entry in entries[:count.value]]


# =====================================================================
# DispatchKey::Crucible accessor
# =====================================================================

def _get_crucible_dispatch_key() -> Any:
    """Get DispatchKey::Crucible from the PyTorch fork, or None.

    The fork exposes the key on the Python enum, which is the first branch.
    The string lookup behind it serves a fork that carries the key in C++
    without the enum entry.
    """
    import torch._C as _C
    try:
        return _C.DispatchKey.Crucible
    except AttributeError:
        pass
    # String-based lookup (key exists in C++ but Python enum not updated)
    for fn_name in ("_parse_dispatch_key", "_dispatch_key_parse"):
        fn = getattr(_C, fn_name, None)
        if fn is not None:
            try:
                key = fn("Crucible")
                if key is not None:
                    return key
            except Exception:
                pass
    return None


# =====================================================================
# CrucibleNative — the vessel controller
# =====================================================================

class CrucibleNative:
    """Context manager for native C++ Crucible dispatch.

    attach() is the way in.  Constructing this class directly gives the same
    controller without a model bound to it, which is what a session that only
    wants the dispatch key does.

    On activation:
      1. Load libcrucible_dispatch.so (registers TORCH_LIBRARY_IMPL fallback)
      2. Open the session in one C call (crucible_dispatch_open_session):
         create the Vigil, and set the CrucibleState TLS: mode=RECORD,
         context=the handle of the Vigil
      3. Enable DispatchKey::Crucible in this thread's TLS
      4. Wrap Tensor.backward
      5. Register a global step post hook of the optimizers of PyTorch, which
         marks the end of each step on the Vigil (mark_iteration_entry), so
         the detector cuts each training iteration at the step

    While active:
      - Every ATen op goes through the recording kernels or crucibleFallback()
      - Scope hooks carry the module hierarchy, until the Vigil activates
      - Vigil records to TraceRing, bg thread builds DAG
      - The Tensor.backward wrapper holds the autograd engine on this thread,
        so that the whole backward window reaches the ring.  The C++ side
        reads the phase from the engine itself

    On deactivation:
      6. Disable DispatchKey::Crucible
      7. Give the autograd engine its worker threads back
      8. Restore Tensor.backward and the attached model
      9. Remove scope hooks and the step hook of this session
      10. Close the session in one C call (crucible_dispatch_close_session):
          clear the TLS state, then destroy the Vigil

    The TLS mode is a two-state gate for the C++ side: INACTIVE or not.  RECORD
    is what activation sets and the Vigil owns the move from recording a region
    to replaying one, which is_compiled() reports.

    The sessions of a process run on one thread.  A session writes structures
    of the process with no lock, such as the wrap of Tensor.backward.  The create of the
    Vigil claims the thread of the session, and each live Vigil of the process
    has one producer thread.  So a session on a second thread, while a session
    of another thread lives, raises CrucibleWrongThreadError at the create of
    its Vigil, before it writes a structure of the process.

    The handle of the Vigil is a word that the vessel library checks at each
    call.  After the end of the session, each query raises
    CrucibleStaleHandleError.
    """

    def __init__(self, *, vessel_lib_path: str | None = None,
                 dispatch_lib_path: str | None = None,
                 verbose: bool = False) -> None:
        """Prepare a controller.  Nothing is loaded until it is activated."""
        self._vessel_lib_path = vessel_lib_path
        self._dispatch_lib_path = dispatch_lib_path
        self._verbose = verbose

        self._vessel: _VesselLib | None = None
        self._dispatch: _DispatchLib | None = None
        self._handle: int = 0
        self._dispatch_key: Any = None
        self._active: bool = False
        # The thread that opened the session.  Each other thread records
        # nothing, and the Vigil refuses it.
        self._thread: int = 0

        # Scope tracking state
        self._hook_handles: list[Any] = []
        # The handle of the global step post hook of this session, or None.
        # Each session removes only its own handle.
        self._step_hook: Any = None
        self._scope_names: dict[int, str] = {}  # hash -> module path

        # What attach() bound, and what has to be given back on the way out.
        # The scope model is held apart from the bound one: the hooks follow
        # whichever hierarchy track_modules was given, and only the bound
        # model's forward carries the compile mark to take off again.
        # The session holds the scope model and the optimizer weakly, because the
        # optimizer holds each weight too.  So a dropped model goes.
        self._is_attached = False
        self._scope_model: "weakref.ref[nn.Module] | None" = None
        self._optimizer: "weakref.ref[optim.Optimizer] | None" = None
        self._loader: Iterable[Any] | None = None
        self._device: torch.device | None = None
        self._tensor_backward: Callable[..., Any] | None = None

        # The forwards that the session put on models: the compile mark of the
        # attached model, and the wrap of each model of enable_region_replay.
        # Each model owns its own (SessionForward), so a dropped model leaves an
        # empty reference here.
        self._session_forwards: list[weakref.ref[SessionForward]] = []
        # One element: True while an eager forward of a wrapped model runs.  A
        # forward can reach the session through a global of the script, and the
        # watch of its pins sees each write to the __dict__ of the session.  So
        # the forward changes the element and binds no attribute.
        self._inside_forward: list[bool] = [False]
        # The counts of the replays of the session, over each wrapped model:
        # each outcome of the replays and of the prepares, and the calls that
        # each reason of EAGER_REASONS sent to the eager path.  Then the reason
        # of the last refusal of an input or of a model, or None.
        self.replay_outcomes: dict[ReplayOutcome, int] = {outcome: 0 for outcome in ReplayOutcome}
        self.prepare_outcomes: dict[ReplayOutcome, int] = {outcome: 0 for outcome in ReplayOutcome}
        self.replay_refusals: dict[str, int] = {}
        self.replay_refusal: str | None = None
        # The sampled follows of the replay of the session, and the follows
        # that diverged (ReplayFollow).
        self.follow_counts: dict[str, int] = {"follow_calls": 0, "follow_divergences": 0}

        # The live autograd-serialisation guard, or None when the engine
        # keeps its worker threads.  One slot, so arming twice is a no-op
        # and no path restores the flag twice.
        self._mt_guard: Any = None

        # How many backward windows ran with the engine on this thread.  The
        # count is the evidence that the guard armed for each one, which no
        # later query can recover: by the time a loop asks, the guard of every
        # window it ran is already released.
        self._serialised_windows: int = 0

        # The block of the open of the session (CrucibleSession), which the
        # close reads, or None before the open and after the close.
        self._session: CrucibleSession | None = None

        # The lines about the recording of the session in the log, and the
        # steps of an optimizer that _mark_step saw in it.
        self._notes = RecordingNotes()
        self._steps: int = 0

    def __enter__(self) -> "CrucibleNative":
        """Activate the controller, or return it unchanged if already active.

        attach() hands back an active controller, so `with attach(model) as ctx`
        reaches an already-active one here.  Returning it rather than loading a
        second Vigil is what makes the two spellings one thing.
        """
        if self._active:
            return self

        self._dispatch_key = _get_crucible_dispatch_key()
        if self._dispatch_key is None:
            raise RuntimeError(
                "PyTorch fork with DispatchKey::Crucible required.\n"
                "Build from ~/Downloads/pytorch with the crucible patch applied.")

        # Load the dispatch lib (C++ fallback + TLS accessors) first, because
        # it reads the eager word that the Vigil records its regions under.
        # The load is the step that fails in practice: the build makes the
        # library only when it was given a PyTorch tree, so a session against
        # a partial build stops here, before any Vigil exists.
        self._dispatch = _DispatchLib(self._dispatch_lib_path)

        # Load vessel lib (Vigil lifecycle)
        self._vessel = _VesselLib(self._vessel_lib_path)

        # One call reads the eager word, creates the Vigil under it and sets
        # the TLS state RECORD with the handle of the Vigil.  A failed open
        # leaves nothing behind.
        self._session = self._dispatch.open_session(SessionOption.RECORD)
        self._handle = self._session.handle
        self._notes = RecordingNotes()
        self._steps = 0

        # From here the Vigil exists and owns a background thread, so every
        # later step that can fail has to give it back.  A signal handler can
        # raise an error after each call, so no call stands before the try.
        try:
            # Enable DispatchKey::Crucible in this thread
            torch._C._dispatch_tls_set_dispatch_key_included(self._dispatch_key, True)

            self._wrap_tensor_backward()
            if _TENSOR_WRITES[0] >= _MOST_TENSOR_WRITES:
                # The first such session loads the replay module.  A build with no such module has no plan to lose.
                with contextlib.suppress(CrucibleAbiMismatchError):
                    give_back_tensor_tags(self._dispatch.replay_module())
            self._step_hook = register_optimizer_step_post_hook(self._mark_step)
            self._thread = threading.get_ident()
            self._active = True

            if self._verbose:
                log.info("[crucible] native dispatch active, vigil=%#x", self._handle)
        except BaseException:
            self._active = False
            self._teardown()
            raise

        return self

    def __exit__(self, *exc: Any) -> None:
        """Deactivate the controller and give the runtime back as it was."""
        self.detach()

    def detach(self) -> None:
        """Take the recorder off the runtime.  Safe to call more than once.

        A signal handler can raise an error in each step of the teardown, such
        as KeyboardInterrupt.  The teardown then runs again from its first step
        before the error goes on, so the session leaves nothing behind.  An
        error before the first step leaves the session active, and the next
        call ends it.
        """
        if not self._active:
            return
        try:
            self._teardown()
        except BaseException:
            self._teardown()
            raise
        finally:
            self._active = False

    def _teardown(self) -> None:
        """Undo each step of the activation, in the reverse order.

        A process that attached and detached is left as it was found.  Every
        step is written to be safe on a half-built controller, because the
        activation calls this when one of its own steps fails.  Every step is
        safe to run again too, and it drops its note of a change only after it
        gave the change back.
        """
        self._release_python_state()
        self._end_recording()
        self._close_session()

    def _end_recording(self) -> None:
        """Wait until the background processed each recorded op, and write what the user must know of the recording.

        The end of the Vigil stops the background, which leaves the ops of a
        full buffer unprocessed.  So the wait comes first, and it is as long
        as the background needs for the ops of one full buffer.  A child of a
        fork has no background, and another thread can hold no Vigil of this
        one, so there the close goes on and gives its own error.
        """
        if self._vessel is None or self._handle == 0:
            return
        try:
            self._vessel.flush(self._handle)
            self._notes.tell(self._vessel.status(self._handle))
        except RuntimeError as error:
            log.debug("[crucible] the session ends with no flush: %s", error)

    def _release_python_state(self) -> None:
        """Turn the dispatch key off, then give back each Python object that the session changed.

        The first step turns DispatchKey::Crucible off on this thread, so no op
        reaches the fallback or a recording kernel after it.  The TLS state of
        the session stays until _close_session, and no code reads it while the
        key is off.
        """
        # Disable dispatch key (stops fallback from firing)
        if self._dispatch_key is not None:
            torch._C._dispatch_tls_set_dispatch_key_included(self._dispatch_key, False)

        # Restore the engine before anything else can observe it.  A
        # session that left the guard armed would change the backward
        # behavior of code that is no longer being recorded.
        self._disarm_backward_serialisation()

        # Give back Tensor.backward and the model's own forward.  Both are
        # process-wide or caller-visible, so leaving either in place would
        # change code this session no longer records.
        self._restore_tensor_backward()
        self._restore_forwards()

        # Remove scope hooks, and the step hook of this session alone
        self._remove_hooks()
        if self._step_hook is not None:
            self._step_hook.remove()
            self._step_hook = None

    def _close_session(self) -> None:
        """Close the session of the open in one call: clear the TLS state and end the Vigil.

        The clear of the TLS state runs after the Python steps of the
        teardown.  _release_python_state turned the dispatch key off first, so
        no op reaches a kernel that reads the TLS state, and no op records into
        the Vigil between the two.  After the end of the Vigil the handle is
        stale, so each later query of this controller raises
        CrucibleStaleHandleError.
        """
        if self._dispatch is not None and self._session is not None:
            self._dispatch.close_session(self._session)
            self._session = None
            self._handle = 0

        if self._verbose:
            log.info("[crucible] native dispatch deactivated")

    # ── What attach() binds ──────────────────────────────────────────

    def bind(self, model: "nn.Module",
             optimizer: "optim.Optimizer | None" = None,
             loader: Iterable[Any] | None = None,
             device: "torch.device | str | None" = None) -> None:
        """Bind one training loop's parts to this controller.

        The model is moved to the device when one is named, kept out of the
        reach of torch.compile, and tracked for module scope.  The session holds
        the model and the optimizer weakly.

        Call this on an active controller.  attach() does it for the caller.
        """
        if not self._active:
            raise RuntimeError("bind() requires an active CrucibleNative")

        self._is_attached = True
        self._optimizer = None if optimizer is None else weakref.ref(optimizer)
        self._loader = loader

        if device is not None:
            self._device = torch.device(device)
            model.to(self._device)

        # The user asks for the record of the whole program from here on, so
        # the gate opens that an exit of a forward can have closed
        # (enable_region_replay).  A plan notes the gate of its prepare, and
        # each of its replays puts the gate there, so each plan ends too.
        torch._C._dispatch_tls_set_dispatch_key_included(self._dispatch_key, True)
        for entry in self._live_forwards():
            if entry.planned is not None:
                entry.planned[0] = None
        self._disable_model_compile(model)
        self.track_modules(model)
        self._warn_if_optimizer_phase_is_invisible(optimizer)

    def _disable_model_compile(self, model: "nn.Module") -> None:
        """Keep torch.compile off the attached model.

        Crucible is the compiler for this model: it records the operations the
        model dispatches and replays them from a region of its own.  A dynamo
        graph would capture those operations before the dispatcher sees them,
        so the recorder would be handed a compiled artifact instead of the
        model, and the region would describe the artifact.

        The mark goes on the model's own forward rather than on a returned
        wrapper, so it holds for the caller's object.  torch.compile() applied
        to this model later then finds a forward it must not trace.

        torch.compiler.disable loads torch._dynamo, about 130k objects that
        the garbage collector of Python walks in each full collection.  A
        process that never loads dynamo cannot compile the model, so the mark
        waits for dynamo: with dynamo loaded, the forward takes the mark now.
        Else the forward checks for dynamo at each call (one dict lookup), and
        takes the mark at the first call that finds it.
        """
        entry = SessionForward(model)
        self._session_forwards.append(weakref.ref(entry))
        original = model.forward
        modules = sys.modules
        marked: list[Callable[..., Any] | None] = [None]

        def forward(*args: Any, **kwargs: Any) -> Any:
            """Run the forward, with the mark of torch.compiler.disable once torch._dynamo is loaded."""
            disabled = marked[0]
            if disabled is None:
                if "torch._dynamo" not in modules:
                    return original(*args, **kwargs)
                disabled = marked[0] = torch.compiler.disable(original)
            return disabled(*args, **kwargs)

        entry.install(model, torch.compiler.disable(forward) if "torch._dynamo" in modules else forward)

    def enable_region_replay(self, model: "nn.Module", follow: ReplayFollow = ReplayFollow()) -> None:
        """Opt model in to replays, which can return a wrong tensor with no error if the forward reads unwatched state.

        A replay runs no Python of the forward.  It runs the ops of a region
        that an earlier forward recorded, with the Python numbers and the
        branches of that forward.  So the contract of the opt-in is: the
        forward of model is a pure function of its parameters, its buffers,
        its tensor arguments and the watched state below.  The wrap closes
        each road around the contract that it can see.  A forward that breaks
        the contract gets a refusal: each call gives the eager result and
        raises no error, and one warning in the log names the op or the read,
        and the line of the program that ran it.  replay_refusal holds the text
        of the last refusal for a program that asks, or None.

        A refusal stops the calls that its reason says something about
        (RefusalReach).  Most reasons say something about the input of the call,
        which is the shape and the element type of each argument.  A forward can
        run other ops for a short batch, and the usual batch still replays.  The
        calls with a refused input run eagerly.  They try again after 2, 4, 8 and
        so on of them, up to one time in CALLS_BETWEEN_TRIES, and the session
        records no other one of them under no_grad (InputHistory).  A model with
        MOST_REFUSED_INPUTS refused inputs and no answer of a plan runs eagerly
        for the rest of the session, and so does a model with a reason that no
        input changes.  A call that comes alone between the usual ones is no
        reason for a refusal.  After some of them, the session leaves the next one
        out, so the usual input keeps its plan.  The wrap refuses:

        - a branch or a Python number from a tensor value, which needs a read
          of the value on the host.  The prepare finds a read that runs an op,
          and the trace of the forward finds a read that runs none, such as
          Tensor.tolist()
        - an op that writes an argument, a parameter or a buffer, that draws
          random numbers, whose sizes depend on values, or with an argument or
          a result that a replay cannot give (REFUSED_OP_REASONS).  An op that
          can draw replays when the verified forward drew nothing, such as an
          attention with a dropout of 0
        - a call to a function that gives another value at each call, such as
          time.time(), and a read of a flag of torch that no watch sees
        - a call of the program to a function of the standard library, of numpy
          or of a C extension that can read a state, such as
          sys.getrecursionlimit(), a read of the gradient of a tensor, and an
          import of a module by a name that the code does not hold
        - a read of a value that no watch sees, such as a deque or a list with
          objects, and code that ran in the forward and that the pins did not
          reach
        - a write of the forward to a watched dict, such as self.calls += 1, to
          a global, to a class or to a closure variable

        Two parts hold the rest of the contract:

        - the module watches each Python value that the code of the forward
          reads by a name (replay_pins.py): the modules, the classes, the
          functions, the globals, each dict and each object with a __dict__,
          such as the config object of the model.  A change of one of them
          makes the plan stale, and the call that follows runs eagerly
        - a sampled follow (follow) compares an eager forward with a replay
          of the same call.  A change that the pins miss gives a wrong result
          for at most follow.every - 1 calls (ReplayFollow), and the follow
          that finds it logs an error, because it is a defect of the pins.
          These calls are the slowest ones of a loop, with 4 to 5 times the
          p50 for a small model.  ReplayFollow tells how to change their count

        No module replays without this call.

        Call it before the forward first runs in the session.  Each eager
        forward of model marks its entry and its exit on the Vigil
        (ForwardMark), so a region is one forward.  No region can hold the ops
        that the program runs between two forwards, such as a loss or an
        argmax.  So the session does not record them, and they run as in a
        program with no session.  Two things keep their record: a model that
        the program attached, and the first step of an optimizer in the
        session, because a region is then a whole iteration.  A model that no
        call of this function wrapped can start to train after such a forward.
        The session then records it from the end of its first step on.

        A replay runs no Python and calls each kernel at the CPU key.  So a
        call runs eagerly when Python or PyTorch would run other code around
        the ops: under a mode of __torch_function__ or of __torch_dispatch__,
        such as the default device of torch.set_default_device, under
        autocast, a transform of functorch or a tracer, and with an argument
        of a subclass of torch.Tensor (input_of of the replay module).
        So does a call with an argument that holds an attribute of Python
        code, such as mask.is_causal = True, because no watch sees it.  Such
        a call keeps the plan, so the next plain call replays.
        A call whose argument is a tensor that the forward knows, such as a
        buffer of model, runs eagerly too, because the forward can compare the
        two with "is".  It drops the plan, so the next plain call prepares a
        plan again.

        A call of model with tensor arguments only, under no_grad, while the
        Vigil replays a region, goes as follows:

        1. With no plan, the call runs eagerly and verifies the region: the
           call must pass through exactly one iteration of it, with no
           divergence.  A forward that runs other ops than the last one fails,
           and the call then runs eagerly.  The wrap
           pins the Python state of model (ReplayPins) before a verify, and
           the verify runs under a trace (ForwardTrace).  When the pins hold
           each value that the traced forward read, the replay module builds
           the plan from the storages of that forward, and watches the state
           of the pins.  The first plan of a session writes a warning to the
           log, which says what a replay skips.
        2. With a plan, the call goes to the replay module, which checks that
           no watched dict and no watched type changed, the content of each
           closure cell, the class and the __dict__ of each object, the
           storage and the layout of each tensor, grad mode, inference mode,
           the default element type, autocast, the rounding and the flush of
           subnormal numbers, and gives the output tensor.  A call
           that the schedule of follow names, and the first call with other
           input bytes than the prepare, runs as a follow: a replay, then an
           eager forward that must give the same bits.  A follow
           that diverges drops the plan, so no replay result returns until
           follow.first follows of a new plan pass.  After
           FOLLOW_DIVERGENCES_TO_EAGER divergent follows in a row, the module
           runs eagerly for the rest of the session.

        A write to a watched dict gives STALE, and an outcome other than DONE
        (replay_outcomes) runs the call eagerly as the verify of the next
        plan.  replay_counts() gives the watched writes, the stale calls, the
        follows and the divergent follows.
        A call inside an iteration of a training loop, such as one of a
        teacher, has the outcome PHASE.  It runs eagerly, because the region of
        the iteration holds its ops, and it keeps the plan for the next
        evaluation loop.
        A call can pass its tensors by position or by name, with constants
        beside them, such as use_cache=True or attention_mask=None.  Each set
        of names and constants has a replay of its own (call_form.py), with a
        plan and a place among the 256 plans of the process.  An argument that
        is no tensor and no constant, such as a list, and grad mode run the
        forward eagerly.  prepare_outcomes counts the outcome of each
        prepare.  A replay returns the values of the region that the verified
        forward returned, in new containers of the same form: tuples, lists,
        dicts and objects of classes of Python, such as a dataclass, with
        constants beside the tensors (result_form.py).  So a forward that
        returns an object of a class of C, one that the program holds, a
        parameter or a tensor that no op of the forward gave has the outcome
        OUTPUT and no plan, and after UNKNOWN_RESULTS_TO_EAGER of them in a
        row the calls with that input run eagerly.  So do the calls of one
        that returns a tensor that requires a gradient, or a view of a weight
        or of an argument, because a replay gives a tensor with no link to
        autograd.  So does one that makes its result under an inference mode of
        its own, or returns a view that it made with grad mode on, because a
        replay makes each tensor in the mode of the caller.  A forward that
        returns the argument itself replays, and gives the same object back.
        The end of the session gives model its forward back and drops the
        plan.

        Each reason why a call runs eagerly writes one warning to the log for
        a session, and replay_refusals counts its calls (EAGER_REASONS).  A
        reason that can pass, such as a region that is new, writes it after
        some calls in a row.

        A session can wrap more than one model, with one call for each.  Each
        model has a plan of its own, so models that take turns replay.  When
        many models take turns from their first call on, the background pipeline
        finds the region of each one after two calls, and each later round lets
        8 models more replay.  A session wraps at most
        MOST_WRAPPED_MODELS models at one time, and a process holds at most
        256 plans.  A model past them is a refused model.  To replay it, end
        the wrap of another model, and call this function for it again.  A
        model that the program dropped does not count, so a session can wrap any
        count of models one after the other.  A copy of model runs its own
        forward eagerly (SessionForward).

        The session holds model weakly.  A model that the program drops goes at
        the next garbage collection, with its weights and its plan.
        disable_region_replay ends the replay of one model at once.

        A few facts have no check, such as the locale of a format, or a call of
        print.  The head of
        replay_module.cpp lists them under "What a replay does not see".
        Read that list before you call this function.

        Raises:
            RuntimeError: If the session has no dispatch library
            CrucibleAbiMismatchError: If the build holds no replay module
        """
        vessel = self._live_vessel()
        dispatch = self._dispatch
        if dispatch is None:
            raise RuntimeError("enable_region_replay needs the dispatch library of the session")
        give_back_tensor_tags(dispatch.replay_module())
        # A second call for one model starts its replay again.
        self.disable_region_replay(model)
        self.replay_refusal = None
        original = model.forward
        code = getattr(getattr(original, "__func__", original), "__code__", None)
        forms = CallForms(self._end_form, self.replay_refusals)
        entry, forward = self._begin_replay(model, original, code, follow, [False], forms)
        entry.install(model, forward)

    def _begin_replay(self, model: "nn.Module", original: Callable[..., Any], code: types.CodeType | None,
                      follow: ReplayFollow, is_announced: list[bool], forms: CallForms | None,
                      constants: tuple[Any, ...] = ()) -> tuple[SessionForward, Callable[..., Any]]:
        """Begin one replay of a model, with a number, a plan and a history of its own.

        A model has one replay for its calls of positional tensors alone, and one
        for each form of its other calls (CallForm).  The replay of a form gets
        a forward that takes tensors by position, so nothing below knows of
        forms, and no call of one form touches the plan of another one.

        Args:
            model: The model, whose state the pins hold
            original: The forward, which takes tensors by position
            code: The code of the forward of the model, whose first line a refusal with no line names, or None
            follow: The schedule of the follows
            is_announced: The cell of True once the first plan of the model wrote its warning
            forms: The forms of the other calls, or None for the replay of a form
            constants: The constants of the form, whose state the pins hold

        Returns:
            The entry of the replay in the session, and the function that answers its calls
        """
        vessel, dispatch = self._live_vessel(), self._dispatch
        module = dispatch.replay_module()
        replay = module.replay
        mark_forward = module.mark_forward
        input_of = module.input_of
        handle_status_error = module.HandleStatusError
        # The number of the replay in the marks of its forwards.
        model_number = self._free_model_number() if forms is None else self._take_model_number()
        forget = functools.partial(mark_forward, self._handle, model_number << 3 | ForwardMark.FORGOTTEN)
        # A model that ended on another thread left its region at the number.
        # This call also begins a new use of the number, so the Vigil takes no
        # region that the pipeline still makes of the model before.
        forget()
        # The words of the marks of a forward (mark_forward of the module), as
        # plain numbers, so a call makes no enumerator.
        plain_entry_word, returned_word, raised_word = (
            model_number << 3 | int(mark) for mark in (ForwardMark.ENTRY, ForwardMark.RETURNED, ForwardMark.RAISED))
        live = int(HandleStatus.LIVE)
        # runs_unseen(own_thread) is True on the thread of the session while its
        # ops do not reach the session (the gate of the record, mark_forward of
        # replay_api.h) and grad mode is off.
        runs_unseen, own_thread = module.runs_unseen, self._thread
        is_inside = self._inside_forward
        # The pins of the plan, or None with no plan.  They hold the plan of the
        # replay module (ReplayPins.plan), so the plan ends with them.  The tests
        # read them as the oracle of the watch (ReplayPins.refusal).
        planned: list[ReplayPins | None] = [None]
        # The content hash of the region of the plan.
        planned_region: list[int] = [0]
        entry = SessionForward(model, planned)
        entry.is_of_form = forms is None
        entry.take_number(model_number, forget)
        has_ended = entry.has_ended
        outcomes = self.replay_outcomes
        prepares = self.prepare_outcomes
        reasons = EagerReasons(type(model).__name__, self.replay_refusals)
        pauses = None if forms is None else forms.pauses
        running = [None] if forms is None else forms.running
        history, pace, kept_walk = entry.history, entry.pace, entry.kept_walk
        # The region of the last plan.
        plan_region = [0]
        # The pace of the calls after a trace that missed a name, for each region together.
        pace_of_misses, has_missed = VerifyPace(), [False]
        done = ReplayOutcome.DONE
        # The inputs that run each region.
        region_inputs = RegionInputs()
        # True once this model runs eagerly for the rest of the session: no place
        # is left for it, or each of its inputs is refused.  replay_refusal can
        # hold the reason of another model.
        is_refused: list[bool] = [False]
        # The calls since the build of the plan, which the schedule of the
        # follow reads, and the divergent follows in a row.
        since_prepare: list[int] = [0]
        divergences_in_row: list[int] = [0]
        # The value of since_prepare at the last call inside a training
        # iteration.  Another value tells that the plan ran since then.
        calls_at_phase: list[int] = [0]
        # True once a call with a known argument ran under the trace.
        has_traced_known: list[bool] = [False]
        # True once a prepare found no free place and collected the garbage.
        has_collected: list[bool] = [False]
        # True for a plan with an op that can draw random numbers.
        can_draw: list[bool] = [False]
        # The names that the forward computed for getattr in its traced runs,
        # which the next walk of the pins follows (NameRecorder).
        learned: set[str] = set()
        # True once code of a library computed a name with no recorder, and once such code read a whole namespace.
        needs_recorder: list[bool] = [False]
        needs_namespaces: list[bool] = [False]
        # The code that the traced forwards ran, for a model whose walk of all code is too large, else None.
        known_codes: list[frozenset[types.CodeType] | None] = [None]
        # The code of a library that read a state in the traced forwards, each with its globals.
        state_readers: dict[types.CodeType, dict[str, Any]] = {}
        # The last region with a refused op and the index of the op, and the line of the program that ran it.
        refused_line: list[Any] = [None, None]
        # True once an error of the session wrote its line.
        has_told_error: list[bool] = [False]
        follows = self.follow_counts

        def make_eager(entry_word: int) -> Callable[..., Any]:
            """Give the function that runs the forward eagerly between the marks of its entry and of its exit.

            A forward with grad mode on gets no exit, because its iteration
            goes on through the backward.  A forward on another thread than the
            one of the session gets no mark.

            The entry opens the gate of the record, and the exit closes it when
            nobody reads the ops after it.  A session that attached a model
            keeps the record of the whole program.
            """

            def run_marked(*args: Any, **kwargs: Any) -> Any:
                """Run the forward eagerly between its marks."""
                has_exit = not torch.is_grad_enabled()
                if self._handle == 0 or mark_forward(self._handle, entry_word) != live:
                    return original(*args, **kwargs)
                exit_word = raised_word
                is_inside[0] = True
                try:
                    result = original(*args, **kwargs)
                    exit_word = returned_word
                    return result
                finally:
                    is_inside[0] = False
                    if has_exit and self._handle != 0:
                        mark_forward(self._handle,
                                     exit_word if self._is_attached else exit_word | OPS_AFTER_EXIT_UNREAD)

            return run_marked

        run_eagerly = make_eager(plain_entry_word)
        # The same with a watch, for a follow: a forward that reads other
        # storages than its region is a divergence, also when they hold the
        # same values.
        run_watched = make_eager(plain_entry_word | WATCHED_ENTRY)

        def run_refused(*args: Any, **kwargs: Any) -> Any:
            """Run a call under no_grad that no replay can answer: the forward alone while the thread records nothing.

            Such a call is one of a refused model or with a refused input, one
            with no form (CallForms), or one whose arguments or whose thread are
            not plain.  The exit of
            an eager forward closed the gate of the record, so these calls cost
            what they cost with no session.
            With an open gate the ops can belong to the iteration of a training
            loop, such as those of a teacher, and the call gets its marks.
            """
            return original(*args, **kwargs) if runs_unseen(own_thread) else run_eagerly(*args, **kwargs)

        def run_elsewhere(*args: Any, **kwargs: Any) -> Any:
            """Run a call of another thread than the one of the session: the forward alone, and note the reason.

            Such a call reads and writes no state of the replay, because the
            thread of the session can run at the same time.
            """
            reasons.note("other thread", is_verify=False)
            return original(*args, **kwargs)

        def run_formed(args: tuple[Any, ...], kwargs: Mapping[str, Any]) -> Any:
            """Answer a call with a name or a constant by the replay of its form, which the second such call begins.

            A call with no form runs eagerly (CallForms).  So does each call of a
            form that found no free number, because the replays of the models
            and of the other forms have them all.
            """
            # A pause belongs to the thread of the session, so a call of another thread takes and starts none.
            if threading.get_ident() != self._thread:
                return run_elsewhere(*args, **kwargs)
            names, form = tuple(kwargs), forms.usual
            tensors = None if form is None or form.names != names else form.take_tensors(args, kwargs)
            if tensors is None:
                pause = pauses.get(names)
                if pause is not None and pause.places:
                    pause = pause.for_call(args, kwargs)
                if pause is not None and pause.to_skip > 0:
                    pause.to_skip -= 1
                    return original(*args, **kwargs) if runs_unseen(own_thread) else run_eagerly(*args, **kwargs)
                found = forms.find_call(names, args, kwargs)
                if found is None:
                    if not forms.is_waiting:
                        reasons.note("argument", is_verify=False)
                    return run_refused(*args, **kwargs)
                form, tensors = found
                if form.answer is None and not form.has_ended[0]:
                    if self._free_model_number() == MOST_WRAPPED_MODELS:
                        form.has_ended[0] = True
                    else:
                        form.entry, form.answer = self._begin_replay(model, form.bind(original), code, follow, is_announced,
                                                                     None, form.constants())
                        form.has_ended = form.entry.has_ended
                forms.usual = form
            if form.has_ended[0]:
                reasons.note("numbers", is_verify=False)
                forms.note_unanswered(form)
                return run_refused(*args, **kwargs)
            answered = outcomes[done]
            result = form.answer(*tensors)
            if outcomes[done] != answered:
                form.pause.misses = 0
            else:
                forms.note_unanswered(form)
            return result

        def run_unplain(*args: Any) -> Any:
            """Run a call eagerly whose thread or whose arguments are not plain (input_of), and note the reason.  A call
            with a constant beside its tensors goes to the replay of its form."""
            # A call with no argument is plain exactly when the thread is.
            reason = reason_of_arguments(args) if input_of() != 0 else reason_of_mode()
            if reason == "argument" and not is_refused[0]:
                return run_formed(args, {})
            if not is_refused[0]:
                reasons.note(reason, is_verify=False)
            return run_refused(*args)

        def has_generator_state(state: torch.Tensor) -> bool:
            """True when the default generator of the CPU is in a state of read_generator."""
            with self.unrecorded():
                return same_bits(read_generator(), state, module.same_bytes)

        def end_replay(reason: str) -> None:
            """Run the module eagerly for the rest of the session, and log the reason."""
            is_refused[0] = True
            end_of_record = "" if self._is_attached else (
                " The session records them no more outside a training loop, so it finds no new region of the model when "
                "the forward changes.")
            log.warning(
                "the calls of %s run eagerly for the rest of the session: %s.%s A replay needs a forward that is a pure "
                "function of its parameters, its buffers, its tensor arguments and the state that the session watches "
                "(enable_region_replay)", type(model).__name__, reason, end_of_record)

        def refuse(refusal: Refusal, args: tuple[Any, ...]) -> None:
            """Run the calls that a refusal stops eagerly (RefusalReach), and keep and log the reason and the line.

            A refusal with no line of the program names the first line of the
            forward.  No refusal raises an error, because the eager forward
            that found it gave the right result.  args are the arguments of the
            call.  The log names some refused inputs one time each
            (InputHistory.refuse), and it promises a replay of other calls only
            when the reason is about the ops of this one.
            """
            place = refusal.place
            if place is None and code is not None:
                place = place_of(code, code.co_firstlineno)
            self.replay_refusal = refusal.reason if place is None else f"{refusal.reason}, at {place}"
            if refusal.reach is RefusalReach.MODEL:
                end_replay(self.replay_refusal)
                return
            is_told = history.refuse(input_of(*args))
            if history.ends_model():
                end_replay(f"calls with {MOST_REFUSED_INPUTS} different inputs got no replay, and no call got one. The "
                           f"last reason is that {self.replay_refusal}")
            elif is_told:
                promise = " Calls with other sizes can still replay." if refusal.reach is RefusalReach.INPUT else ""
                log.warning(
                    "calls of %s like this one, with the sizes %s, run eagerly: %s.%s The session tries calls like this "
                    "one again less and less often, up to one time in %d calls. A replay needs a forward that is a pure "
                    "function of its parameters, its buffers, its tensor arguments and the state that the session "
                    "watches (enable_region_replay)", type(model).__name__, sizes_of(args), self.replay_refusal, promise,
                    CALLS_BETWEEN_TRIES)

        def refuse_op(found: PrepareResult, place: str | None, args: tuple[Any, ...]) -> None:
            """Refuse the input of a call whose region holds an op that a replay cannot repeat (REFUSED_OP_REASONS)."""
            # A region holds an op with no name in the place of an op with a tensor that no record describes, such as one
            # of more than eight dimensions.
            name = found.refused_op or "an op with a tensor that the record cannot describe"
            refuse(Refusal(f"{name} {REFUSED_OP_REASONS[found.outcome]} ({found.outcome.name})", place,
                           RefusalReach.INPUT), args)

        def run_refused_region(scanned: PrepareResult, region: int, before: CrucibleStatus, run: Callable[..., Any],
                               *args: Any) -> Any:
            """Run a call whose region holds a refused op, and refuse its input when the forward still runs that region.

            The scan of the region tells this with no walk of the pins and with no trace of the calls.  Each later try of
            the input scans again, so it costs little more than a recorded forward.  Only the line of the program that ran
            the op needs a trace, and one of the lines alone gives it.  The line of the last region stays for its next
            tries.
            """
            op = region, scanned.op_index
            if refused_line[0] == op:
                result, place = run(*args), refused_line[1]
            else:
                trace = ForwardTrace(lambda: vessel.status(self._handle).replay_cursor, last_op=scanned.op_index)
                try:
                    with trace:
                        result = run(*args)
                finally:
                    # A signal handler can raise an error at the start of the end that the block runs.
                    trace.end()
                place = trace.place_of_op(scanned.op_index)
            after = vessel.status(self._handle)
            if not is_iteration_of(region, before, after):
                # The forward ran other ops, so its lines tell nothing of the region.
                reasons.note(reason_of_recording(after) or "other ops")
                return result
            refused_line[:] = op, place
            region_inputs.note_iteration(region, input_of(*args))
            prepares[scanned.outcome] += 1
            refuse_op(scanned, place, args)
            return result

        def runs_alone(call_input: int, calls: int) -> bool:
            """Take a plain call with no answer of a plan, and tell whether it runs alone (InputHistory.should_run_alone).

            Another thread than the one of the session gets False, and the
            verify sends its call elsewhere.
            """
            if threading.get_ident() != self._thread or not history.should_run_alone(call_input, calls):
                return False
            if not history.alone_record.is_refused:
                reasons.note("alone", is_verify=False)
            return True

        def verify(*args: Any) -> Any:
            """Run a call, and prepare a plan when the forward allows one (verify_traced).

            No error of a step of the session comes out of the call: it drops the
            plan, and the call gives the result of the forward.  An error of the
            forward comes out as it is.  So does each error that the program raises
            inside of a step (is_error_of_session), over the one of the forward too.

            Three places have no such guard: a callback of the trace, whose error is
            one of the forward, the count of the calls that run alone, and the
            compare of a follow.
            """
            if threading.get_ident() != self._thread:
                return run_elsewhere(*args)
            planned[0] = None
            if is_refused[0]:
                return run_refused(*args)
            results: list[Any] = []
            raised: list[BaseException] = []

            def run(*args: Any) -> Any:
                """Run the forward eagerly, and keep its result or its error."""
                try:
                    results.append(run_eagerly(*args))
                except BaseException as error:
                    raised.append(error)
                    raise
                return results[0]

            state_log = StateLog(module)
            # True while the steps after the forward run with the collector off, which was on before.
            is_paused = [False]
            try:
                return verify_traced(state_log, is_paused, run, *args)
            except BaseException as error:
                # A step after the forward can raise an error over the one of the forward.
                if (raised and raised[0] is error) or not is_error_of_session(error):
                    # An error holds the frames, and so the list itself.
                    raised.clear()
                    raise
                planned[0] = None
                # Another thread can write the state in the middle of a step, such as one that goes over the layers of a
                # model.  The next try reads it again, and it shows a defect of the step itself.
                is_written = bool(state_log.writes())
                reasons.note("STALE" if is_written else "own error")
                if not is_written and not has_told_error[0]:
                    has_told_error[0] = True
                    log.error("a step of the session raised an error in a call of %s, so the call ran eagerly. That is a "
                              "defect of the session (enable_region_replay)", type(model).__name__, exc_info=error)
            finally:
                is_due = False
                try:
                    try:
                        state_log.end()
                    finally:
                        state_log.end()
                        # A refused forward leaves the bytes of the tensors that it made from data.
                        dispatch.replay_drop(None)
                        is_due = is_paused[0] and gc.get_count()[0] > gc.get_threshold()[0] > 0
                finally:
                    if is_paused[0]:
                        gc.enable()
                if is_due:
                    gc.collect(0)
            if raised:
                raise raised.pop()
            return results[0] if results else run_eagerly(*args)

        def walk_pins(state_log: StateLog, session_hooks: frozenset[int]) -> ReplayPins:
            """Walk the state of the model for the pins of a plan, or go on with the walk of the last try.  The log hears
            each write from here on."""
            state_log.begin()
            told = Told(frozenset(learned), needs_namespaces[0], known_codes[0], dict(state_readers), kept_walk.library_code)
            pins = kept_walk.take(module, session_hooks)
            try:
                if pins is not None:
                    pins.go_on(told, state_log.listen, kept_walk.most)
            except LargeWalkError:
                # The first forward of a new walk tells the code that it runs.
                pins = None
            if pins is None:
                pins = ReplayPins(model, session_hooks, told, constants, state_log.listen, kept_walk.most)
            state_readers.update(pins.state_readers)
            if not kept_walk.keeps_walks:
                # The collection after this step then sees none of the objects of the walk (run_uncollected).
                pins.end_walk()
            return pins

        def keep_walk(pins: ReplayPins, state_log: StateLog, result: Any) -> Any:
            """Keep the walk of a try with no plan for the next one (KeptWalk), and give the result of the call."""
            kept_walk.put(pins, state_log, module, self._handle)
            return result

        def verify_traced(state_log: StateLog, is_paused: list[bool], run: Callable[..., Any], *args: Any) -> Any:
            """Run the forward with run, and prepare a plan when the forward is one iteration of the region.

            When the Vigil replays a region, the forward runs traced, and the
            trace keeps what the forward ran.  state_log hears each write of the
            state from before the walk of the pins up to the watch of the plan.
            A forward that writes a pinned dict, such as self.calls += 1, would
            replay with a stale state, so the input of the call is refused.  So
            is the input of a forward that reads a value that the pins cannot
            hold (ReplayPins.refusal_of).  Each other write of what the forward
            read, such as one of a finalizer, a signal handler or another thread,
            gives no plan for this call, because the pins can hold the former
            object.

            A forward that computes a name for getattr runs with a recorder
            of these names.  A name that the pins do not know gives no plan
            for this call, and the next walk follows it.  So does a recorder
            that finds its place taken, by the trace of another thread or by
            another tool, and replay_refusals then counts it.  A parameter or a
            buffer of a subclass of torch.Tensor runs the forward eagerly with
            no trace, and replay_refusals counts it too.

            A call whose argument the pins hold, such as a buffer of the
            module, gives no plan, and replay_refusals counts it.  The first
            such call still runs under the trace, so a forward that reads a
            value with no watcher gets its refusal.  The later ones run with
            no trace.

            After some verifies in a row that gave no gain, a call can run
            with no verify (VerifyPace).

            Before the first plan, a try that tells the walk what more to read
            keeps it for the next one, and a walk with many steps can take some
            calls, whose forward runs with no trace (KeptWalk).  The first try of
            a model with much code only finds the code that its forward runs.
            """
            if since_prepare[0] > follow.first + 1:
                reasons.note_answered()
                pace.note_answered(plan_region[0])
                history.note_answered()
            since_prepare[0] = 0
            before = vessel.status(self._handle)
            call_input = input_of(*args)
            # The region of this model, or 0.  The Vigil can replay the region of
            # another model up to the entry of the forward.
            region = module.region_of(self._handle, model_number)
            can_run = region == 0 or region_inputs.can_run(region, call_input, history.is_in_row(call_input))
            is_from_row = region_inputs.is_known(region) or history.follows_row
            if not can_run and not (is_from_row and region_inputs.should_trace(call_input)):
                result = run(*args)
                after = vessel.status(self._handle)
                if is_iteration_of(region, before, after):
                    region_inputs.note_iteration(region, call_input)
                else:
                    reasons.note(reason_of_recording(after) or "other ops")
                return result
            # A try of a refused input has a pace of its own.
            if not history.is_refused(call_input):
                if region != 0 and can_run and not kept_walk.is_split and not pace.should_verify(region):
                    return run(*args)
                if has_missed[0] and not pace_of_misses.should_verify(0):
                    return run(*args)
            if region != 0 and can_run:
                scanned = dispatch.replay_scan(self._handle, model_number)
                if scanned.outcome in OUTCOMES_OF_REGION:
                    return run_refused_region(scanned, region, before, run, *args)
            session_hooks = frozenset(handle.id for handle in self._hook_handles)
            pins = run_uncollected(walk_pins, state_log, session_hooks) if region != 0 else None
            if pins is not None and not module.has_plain_classes(*pins.bound):
                reasons.note("subclass")
                return run(*args)
            if pins is not None and not pins.is_ready:
                # The trace and the rest of the walk come in the next calls, so no call takes the time of both.
                kept_walk.put(pins, state_log, module, self._handle, is_split=True)
                history.note_split(call_input)
                return run(*args)
            is_known_argument = pins is not None and pins.holds_any(args)
            if is_known_argument and has_traced_known[0]:
                reasons.note("known argument")
                return run(*args)
            if pins is not None:
                region_inputs.note_trace(call_input)
            # The first try of a model with much code only finds the code that the forward runs.
            finds_code = pins is not None and pins.ran is not None and known_codes[0] is None
            trace = ForwardTrace(lambda: vessel.status(self._handle).replay_cursor, module,
                                 {} if pins is None else pins.held_tensors, args, dispatch.generation_at,
                                 keeps_code_alone=finds_code)
            asked: frozenset[str] = frozenset()
            asked_of_tensors: frozenset[str] = frozenset()
            has_drawn = True
            if pins is None:
                result = run(*args)
            else:
                recorder = NameRecorder()
                # A signal handler can raise an error after each call and at the
                # start of each function.  So each part has an end that also
                # takes a start that did not return, and the end of a part of
                # Python code stands two times.
                try:
                    if not recorder.install():
                        recorder = None
                        if pins.computes_names or needs_recorder[0]:
                            reasons.note("recorder")
                            return run(*args)
                    generator_before = read_generator()
                    module.arm(self._handle)
                    state_log.begin_forward()
                    with trace:
                        result = run(*args)
                finally:
                    try:
                        trace.end()
                    finally:
                        try:
                            module.disarm(self._handle)
                            state_log.end_forward()
                        finally:
                            if recorder is not None:
                                try:
                                    recorder.remove()
                                finally:
                                    recorder.remove()
                # The steps from here on make objects that live on, as the walk does, and a collection inside of them can be a
                # full one (run_uncollected).  The caller turns the collector on again.  It is off for the whole process in
                # that time, and a thread that turns it off itself then finds it on after the steps.
                is_paused[0] = gc.isenabled()
                gc.disable()
                written = pins.find_write(state_log.during)
                if trace.own_error is not None:
                    raise trace.own_error
                has_drawn = not has_generator_state(generator_before)
                has_missed[0] = trace.missed_names
                if not trace.missed_names:
                    pace_of_misses.note_answered(0)
                asked = frozenset(trace.asked_names)
                if recorder is not None:
                    asked |= recorder.names
                    asked_of_tensors = frozenset(recorder.tensor_names)
                learned.update(asked)
                if written is not None:
                    owner, key = written
                    refuse(Refusal(f"the forward wrote {pins.owner_name(owner)}[{key!r}], which a replay does not run",
                                   place_of_name(trace.program_codes(), str(key), is_write=True)), args)
                    return result
            after = vessel.status(self._handle)
            if pins is None:
                # A region that replays before and after the forward holds more
                # than the forward, such as an iteration of a training loop.
                has_wider_region = before.is_compiled and after.is_compiled
                reasons.note(reason_of_recording(after) or ("PHASE" if has_wider_region else "no region"),
                             is_verify=False)
                return result
            if not is_iteration_of(region, before, after):
                reasons.note(reason_of_recording(after) or "other ops")
                return keep_walk(pins, state_log, result)
            region_inputs.note_iteration(region, call_input)
            if ReplayPins.has_foreign_hooks(model, session_hooks):
                reasons.note("hooks")
                return result
            # The walk goes on with all that this forward told, so the next try most often needs no other one.
            misses_names = recorder is None and pins.misses_names(trace)
            misses_namespaces = pins.misses_namespaces(trace, asked)
            needs_recorder[0] = needs_recorder[0] or misses_names
            needs_namespaces[0] = needs_namespaces[0] or misses_namespaces
            unknown, unknown_readers = pins.unknown_codes(trace), pins.unknown_state_readers(trace)
            known_codes[0] = None if pins.ran is None else pins.ran | unknown
            state_readers.update(unknown_readers)
            if finds_code:
                kept_walk.note_first_forward(trace, bool(unknown_readers), misses_names or misses_namespaces)
            if finds_code or unknown or unknown_readers:
                reasons.note("unknown code" if finds_code or unknown else "state of a library")
                return keep_walk(pins, state_log, result)
            if not pins.learn(asked):
                reasons.note("getattr")
                return keep_walk(pins, state_log, result)
            refusal = pins.refusal_of(trace, after.active_num_ops, asked, asked_of_tensors, args)
            if refusal is not None:
                refuse(refusal, args)
                return result
            if trace.missed_names:
                reasons.note("missed names")
                return result
            if misses_names or misses_namespaces:
                reasons.note("getattr")
                return keep_walk(pins, state_log, result)
            if is_known_argument:
                has_traced_known[0] = True
                reasons.note("known argument")
                return result
            pins.hold_library_names(trace)
            form, returned, obstacle = take_returned(result, pins, args)
            prepared = dispatch.replay_prepare(self._handle, pins, args, returned, has_drawn)
            # The plan watches the state itself now, so no write is without a watch.
            if not state_log.end() or pins.is_written(state_log.writes()):
                dispatch.replay_drop(prepared.plan)
                reasons.note("STALE")
                return result
            outcome = prepared.outcome
            prepares[outcome] += 1
            if outcome == ReplayOutcome.OUTPUT:
                record = history.record_of(call_input)
                record.unknown_results += 1
                if record.unknown_results >= UNKNOWN_RESULTS_TO_EAGER:
                    refuse(Refusal(f"the forward returns {obstacle}, and a replay gives new tuples, lists, dicts and "
                                   f"objects of classes of Python that hold constants and tensors. Each is a tensor of "
                                   f"the class torch.Tensor with no attribute and no gradient, which one of the ops gave "
                                   f"in the grad mode and the inference mode of the caller and which is no view of a "
                                   f"weight or of an argument, and no two of them are one view of one tensor",
                                   reach=RefusalReach.INPUT), args)
            else:
                history.note_known_result(call_input)
            if outcome in REFUSED_OP_REASONS:
                refuse_op(prepared, trace.place_of_op(prepared.op_index), args)
            elif outcome == ReplayOutcome.SILENT_TYPE:
                silent = pins.types[prepared.op_index]
                refuse(Refusal(f"Python gives no event for a change of the class {silent.__qualname__}, because the "
                               f"program wrote it too often or because its metaclass has an own mro(), so keep a "
                               f"counter in a global of a module and not in the class", None, RefusalReach.MODEL), args)
            elif outcome == ReplayOutcome.NO_PLACE:
                if has_collected[0]:
                    refuse(Refusal(f"the process holds 256 plans of other wrapped models, {MODELS_ARE_FULL}",
                                   "enable_region_replay", RefusalReach.MODEL), args)
                else:
                    # A dropped model holds its plan up to the next collection, and a kept walk has a place too.
                    has_collected[0] = True
                    for other in self._live_forwards():
                        other.kept_walk.clear()
                    gc.collect()
            elif outcome.name in EAGER_REASONS:
                reasons.note(outcome.name)
            if outcome == done:
                if not is_announced[0]:
                    is_announced[0] = True
                    log.warning(
                        "the calls of %s now return replays of a recorded forward, which run no Python of the forward. "
                        "The pins watch each Python value that the forward read. A change that they miss gives a wrong "
                        "tensor with no error for at most %d calls, until a sampled follow finds it "
                        "(enable_region_replay)", type(model).__name__, follow.every - 1)
                pins.plan, pins.form, pins.build = prepared.plan, form, form.compile_builder()
                pins.end_walk()
                kept_walk.end()
                planned[0] = pins
                plan_region[0] = region
                planned_region[0] = after.active_content_hash
                can_draw[0] = prepared.can_draw
                since_prepare[0] = 0
            return result

        def is_iteration_of(region: int, before: CrucibleStatus, after: CrucibleStatus) -> bool:
            """True when an eager forward ran exactly one iteration of region, with no divergence.

            The region of before can be the one of another model: the entry of
            the forward starts the region of its own model.  That can be another
            one than region, when the pipeline publishes a new region of the
            model between the read of region and the entry.
            """
            return (after.is_compiled and after.active_content_hash == region
                    and after.compiled_iterations == before.compiled_iterations + 1
                    and after.diverged_count == before.diverged_count)

        def keeps_plan(region: int, before: CrucibleStatus, after: CrucibleStatus) -> bool:
            """True when the counts of the Vigil over the eager forward of a follow say nothing against the plan.

            region is the region of the model before the forward.  When it is
            the one of the plan, the forward must be one iteration of it, so a
            forward with other ops and the same result shows.  With no region,
            or with one of other calls of the model, the counts tell nothing of
            the plan, and the bits alone decide.
            """
            return region != planned_region[0] or is_iteration_of(region, before, after)

        def run_in_iteration(*args: Any) -> Any:
            """Run a call eagerly that is a part of a training iteration (PHASE), and keep the plan for later calls.

            The call was no follow and no answer, so it takes no place in the
            schedule of the follows.
            """
            since_prepare[0] -= 1
            if since_prepare[0] != calls_at_phase[0]:
                calls_at_phase[0] = since_prepare[0]
                reasons.note_answered()
            reasons.note("PHASE", is_verify=False)
            return run_eagerly(*args)

        def run_after_refusal(outcome: ReplayOutcome, *args: Any) -> Any:
            """Count the outcome of a replay that gave no tensor, and run the call eagerly.

            An index past the end is an IndexError of the eager forward, and
            the replay entry knows only the text of the error of the kernel.
            So a call with KERNEL_ERROR runs again, and the caller gets the
            error of the eager forward.  A replay changes no argument, no
            parameter and no buffer, so the second run starts from the same
            state.  An eager forward with no error shows a defect of the
            replay, and the log says so.

            A plan that ends before it answered a call gives no gain.  The
            first follows run the eager forward too, so they answer no call.
            """
            outcomes[outcome] += 1
            if outcome == ReplayOutcome.PHASE:
                return run_in_iteration(*args)
            error = dispatch.last_error_text() if outcome == ReplayOutcome.KERNEL_ERROR else None
            call_input = input_of(*args)
            is_plain = call_input != 0
            if error is None and is_plain and runs_alone(call_input, since_prepare[0] - 1):
                # The plan of another input stays.  The call was no follow and no answer of it, so it takes no place in
                # the schedule of the follows.
                since_prepare[0] -= 1
                return run_refused(*args)
            if is_plain and since_prepare[0] <= follow.first + 1 and outcome.name in EAGER_REASONS:
                reasons.note(outcome.name)
            result = verify(*args) if is_plain else run_unplain(*args)
            if error is not None:
                log.error("a replay of %s raised an error that the eager forward does not raise: %s. That is a defect of "
                          "Crucible: report it with the code of the forward", type(model).__name__, error)
            return result

        def follow_call(is_proof: bool, *args: Any) -> Any:
            """Run the call as a follow of the plan, and drop the plan when the call shows a divergence.

            is_proof is True for the first call whose input bytes differ from
            those of the prepare (UNPROVEN).  Before it, each replay had the
            inputs of the prepare, which the first follows compared, so a
            divergence of this follow returned no wrong tensor to a caller.

            The replay runs first.  An outcome other than DONE, such as STALE
            after a write to a watched dict, is no follow: the call counts the
            outcome and verifies, as a call off the schedule does.  Else the
            eager forward must give the form, the bits and the kind of the
            replay (is_same_result), and the counts of the Vigil must say nothing
            against the plan (keeps_plan).  The Vigil also compares
            the storages that the eager forward reads with those of the
            region (run_watched), so a forward that reads another tensor with
            the same values is a divergence.  The
            compare runs unrecorded, so its ops do not reach the Vigil.  The
            eager result is the result of the call.  A divergence drops the
            plan, and after FOLLOW_DIVERGENCES_TO_EAGER of them in a row the
            module runs eagerly for the rest of the session.

            A plan can hold an op that can draw random numbers, when the
            verified forward left the generator as it was.  The eager forward
            starts from the generator state of the replay, and it must leave
            the state that the replay left (GeneratorLoan).  Another state
            shows a forward that draws and then puts the state back, or
            another thread that draws at the same time.  The module is then
            refused.  The first follows come before each replay that answers a
            call, so no such replay answered one.
            """
            loan = GeneratorLoan(can_draw[0])
            pins = planned[0]
            plan, form = pins.plan, pins.form
            try:
                with loan:
                    replayed = module.follow(plan, *args)
            except handle_status_error as error:
                check_handle_status(error.args[0], "_crucible_replay.follow")
                raise
            if type(replayed) is int:
                return run_after_refusal(REPLAY_OUTCOMES[replayed], *args)
            follows["follow_calls"] += 1
            region = module.region_of(self._handle, model_number)
            before = vessel.status(self._handle)
            result = run_watched(*args)
            if loan.left is not None and not has_generator_state(loan.left):
                planned[0] = None
                dispatch.replay_drop(plan)
                refuse(Refusal("the forward draws random numbers and puts the state of the generator back, which a "
                               "replay does not do", reach=RefusalReach.MODEL), args)
                return result
            if gives_again(result, pins.loose):
                planned[0] = None
                dispatch.replay_drop(plan)
                refuse(Refusal("the forward returns a list, a dict or an object that was there before the call, such "
                               "as one of a library, and a replay gives a new one", reach=RefusalReach.INPUT), args)
                return result
            pins.loose = ()
            is_same = keeps_plan(region, before, vessel.status(self._handle))
            if is_same:
                with self.unrecorded():
                    is_same = is_same_result(result, form, replayed, module.same_bytes)
            if is_same:
                divergences_in_row[0] = 0
                history.note_good_follow(input_of(*args))
                return result
            follows["follow_divergences"] += 1
            divergences_in_row[0] += 1
            # The calls between the first follows of the plan and this follow
            # returned replays.  A divergence of one of the first follows
            # comes before each replay of the plan, so no caller got a wrong
            # tensor.
            returned = min(since_prepare[0] - 1 - follow.first, follow.every - 1)
            if is_proof:
                log.error(
                    "a new plan of %s gives another result than the eager forward on the first inputs that differ from "
                    "those of its prepare. The session drops the plan, and no call returned a wrong result. That is a "
                    "defect of Crucible: report it with the code of the forward (ReplayFollow)", type(model).__name__)
            elif returned > 0:
                log.error(
                    "a sampled follow of %s found a replay that differs from the eager forward, so the results of up "
                    "to %d calls before it can be wrong. The forward read state that the pins of the replay missed. "
                    "That is a defect of Crucible: report it with the code of the forward (ReplayFollow)",
                    type(model).__name__, returned)
            planned[0] = None
            dispatch.replay_drop(plan)
            if divergences_in_row[0] >= FOLLOW_DIVERGENCES_TO_EAGER:
                refuse(Refusal(f"{divergences_in_row[0]} follows in a row gave another result than the replay",
                               reach=RefusalReach.MODEL), args)
            return result

        def forward(*args: Any, **kwargs: Any) -> Any:
            """Replay the region through its plan for a call of tensors by position under no_grad, else run eagerly.  A call
            with a name or a constant has a replay of its own (run_formed).

            A forward can call its own model, or another wrapped model.  Such
            a call is a part of the outer forward, so it runs the forward alone,
            and the outer one is recorded in full.
            """
            if is_inside[0] or has_ended[0]:
                return original(*args, **kwargs)
            if kwargs and (pause := running[0]) is not None and tuple(kwargs) == pause.names and runs_unseen(own_thread):
                if pause.places:
                    pause = pause.for_call(args, kwargs)
                if pause.to_skip > 0:
                    # Most calls with a name and no replay end here, with no frame of run_formed.
                    pause.to_skip -= 1
                    return original(*args, **kwargs)
            if kwargs or torch.is_grad_enabled() or self._handle == 0:
                if self._handle == 0:
                    return run_eagerly(*args, **kwargs) if torch.is_grad_enabled() else run_refused(*args, **kwargs)
                if not torch.is_grad_enabled():
                    return run_formed(args, kwargs)
                if not is_refused[0]:
                    reasons.note("grad mode", is_verify=False)
                return run_eagerly(*args, **kwargs)
            pins = planned[0]
            if pins is None:
                if is_refused[0]:
                    return run_refused(*args)
                call_input = input_of(*args)
                if call_input == history.alone_input and history.alone_record.to_skip > 0:
                    # Most calls of a model whose usual input is refused end here, so they pay no frame of run_refused
                    # and no call of InputHistory.
                    history.alone_record.to_skip -= 1
                    return original(*args) if runs_unseen(own_thread) else run_eagerly(*args)
                if call_input == 0:
                    return run_unplain(*args)
                if runs_alone(call_input, since_prepare[0]):
                    return run_refused(*args)
                return verify(*args)
            calls = since_prepare[0]
            if follow.is_follow(calls):
                # An eager call is no follow, so the next call is the follow
                # of this place in the schedule.
                if threading.get_ident() != self._thread:
                    return run_elsewhere(*args)
                if input_of(*args) == 0:
                    return run_unplain(*args)
                since_prepare[0] = calls + 1
                return follow_call(False, *args)
            try:
                result = replay(pins.plan, *args)
            except handle_status_error as error:
                if error.args[0] == HandleStatus.WRONG_THREAD:
                    return run_elsewhere(*args)
                check_handle_status(error.args[0], "_crucible_replay.replay")
                raise
            since_prepare[0] = calls + 1
            if type(result) is not int:
                outcomes[done] += 1
                return result if pins.build is None else pins.build(result)
            if (result == ReplayOutcome.BINDING and calls != history.last_calls
                    and input_of(*args) == history.alone_input):
                # Most calls that come alone between the usual ones end here, with no frame of run_after_refusal.  The
                # plan stays, and the call takes no place in the schedule of the follows.
                outcomes[ReplayOutcome.BINDING] += 1
                since_prepare[0] = history.last_calls = calls
                record = history.alone_record
                if record.to_skip > 0:
                    record.to_skip -= 1
                else:
                    record.left_out += 1
                return original(*args) if runs_unseen(own_thread) else run_eagerly(*args)
            if result == ReplayOutcome.UNPROVEN:
                outcomes[ReplayOutcome.UNPROVEN] += 1
                return follow_call(True, *args)
            return run_after_refusal(REPLAY_OUTCOMES[result], *args)

        self._session_forwards.append(weakref.ref(entry))
        if model_number == MOST_WRAPPED_MODELS:
            refuse(Refusal(f"the session wraps {MOST_WRAPPED_MODELS} other models, {MODELS_ARE_FULL}",
                           "enable_region_replay", RefusalReach.MODEL), ())
        return entry, forward

    def disable_region_replay(self, model: "nn.Module") -> None:
        """End the replay of a model of enable_region_replay now, and give the model its forward back.

        The plan of the model ends with the call, and the weights that it held
        are the ones of the program alone.  A function of the program that kept
        the forward of the session runs the forward of the model eagerly from
        then on.  A model with no replay stays as it is.
        """
        for entry in self._live_forwards():
            if entry.planned is not None and entry.model is model:
                self._drop_session_forward(entry)

    def _live_forwards(self) -> list[SessionForward]:
        """The session forwards of the models that live, in the order of their start."""
        self._session_forwards = [held for held in self._session_forwards if held() is not None]
        return [entry for held in self._session_forwards if (entry := held()) is not None]

    def _free_model_number(self) -> int:
        """The lowest number that no wrapped model has, or MOST_WRAPPED_MODELS when each one is taken.

        Linear in the wrapped models.
        """
        taken = {entry.number for entry in self._live_forwards()}
        return next((number for number in range(MOST_WRAPPED_MODELS) if number not in taken), MOST_WRAPPED_MODELS)

    def _take_model_number(self) -> int:
        """A number for the plain calls of a model: a free one, else the one of the oldest replay of a form, which ends.
        MOST_WRAPPED_MODELS when each number has the plain calls of another model.  Linear in the wrapped models."""
        number = self._free_model_number()
        if number == MOST_WRAPPED_MODELS:
            # A dropped model holds its number up to the next collection.
            gc.collect()
            number = self._free_model_number()
        if number == MOST_WRAPPED_MODELS:
            form = next((entry for entry in self._live_forwards() if entry.is_of_form), None)
            if form is not None:
                self._drop_session_forward(form)
                number = self._free_model_number()
        return number

    def _end_form(self, form: CallForm) -> None:
        """End the replay of a form whose place another form takes."""
        if form.entry is not None:
            self._drop_session_forward(form.entry)

    @property
    def _replay_planned(self) -> list[ReplayPins | None]:
        """The cell of the pins of the last wrapped model that lives, or a cell of None with no such model."""
        cells = [entry.planned for entry in self._live_forwards() if entry.planned is not None]
        return cells[-1] if cells else [None]

    def _drop_session_forward(self, entry: SessionForward) -> None:
        """Give the model of entry its forward back, and end the plan and the walk of entry when it has one."""
        entry.has_ended[0] = True
        entry.remove()
        entry.kept_walk.clear()
        if entry.planned is not None and entry.planned[0] is not None:
            plan = entry.planned[0].plan
            entry.planned[0] = None
            if self._dispatch is not None:
                self._dispatch.replay_drop(plan)
        self._session_forwards = [held for held in self._session_forwards if held() is not entry]

    def _restore_forwards(self) -> None:
        """Give each model of the session its forward back, and end each plan.

        The last wrap comes first, so each wrap finds its own entry.  The plan of
        a model that the program dropped can still wait for this thread.
        """
        for entry in reversed(self._live_forwards()):
            self._drop_session_forward(entry)
        if self._dispatch is not None:
            self._dispatch.replay_drop(None)

    def replay_counts(self) -> dict[str, int]:
        """The counts of the replay.

        The replay module gives watched_writes, stale_calls, which a write sent
        eagerly, and the plans of the process.  The session gives follow_calls
        and follow_divergences, its sampled follows and the ones that diverged.
        """
        module_counts = {"watched_writes": 0, "stale_calls": 0, "plans": 0} if self._dispatch is None else (
            self._dispatch.replay_counts())
        return {**module_counts, **self.follow_counts}

    def replay_pins_refusal(self) -> str | None:
        """The verdict of the Python pins of the plan (ReplayPins.refusal), the oracle of the watch, or None with no plan."""
        pins = self._replay_planned[0]
        return None if pins is None else pins.refusal()

    def _warn_if_optimizer_phase_is_invisible(
            self, optimizer: "optim.Optimizer | None") -> None:
        """Say so when this optimizer asked for single-tensor kernels.

        The OPTIMIZER phase is derived from a fused `_foreach_` kernel with
        gradients off, so a step built on single-tensor kernels carries the
        FORWARD phase bits instead.  The step is still recorded and replayed
        correctly; only the label is lost.

        What this check reads is the one case that is visible from here: a group
        that asked for foreach=False outright.  A group that left the choice to
        the runtime is not covered, because the runtime makes it per device
        inside the step and a CPU step commonly resolves to single-tensor
        kernels.  So silence here is not a promise that the step will carry the
        OPTIMIZER label.
        """
        if optimizer is None:
            return
        groups = optimizer.param_groups
        if groups and all(group.get("foreach") is False for group in groups):
            log.warning(
                "[crucible] %s asked for foreach=False, so its step emits no "
                "_foreach_ kernel and its operations carry the FORWARD phase",
                type(optimizer).__name__)

    # ── The backward window ──────────────────────────────────────────
    #
    # The phase of an operation comes from the autograd engine in C++
    # (is_in_backward_pass of record_kernel.h), so each entry of the engine
    # gives the phase BACKWARD with no wrapper.  This wrapper holds the
    # serialisation of the engine (recording_backward) over the dynamic extent
    # of Tensor.backward, so a caller who writes loss.backward() and nothing
    # else gets one recorded stream.  torch.autograd.grad and a direct
    # torch.autograd.backward call are not wrapped.  A loop that uses either
    # wraps it in recording_backward() to get the serialisation.

    def _wrap_tensor_backward(self) -> None:
        """Wrap Tensor.backward in recording_backward for the lifetime of this controller."""
        if self._tensor_backward is not None:
            return
        original = torch.Tensor.backward
        window = self.recording_backward
        after = self.sync_scope_hooks

        def backward(tensor: torch.Tensor, *args: Any, **kwargs: Any) -> Any:
            """Run one backward pass with the engine serialised, then match the scope hooks to the mode."""
            with window():
                try:
                    return original(tensor, *args, **kwargs)
                finally:
                    after()

        self._tensor_backward = original
        torch.Tensor.backward = backward  # type: ignore[method-assign]
        _TENSOR_WRITES[0] += 1

    def _restore_tensor_backward(self) -> None:
        """Put the runtime's own Tensor.backward back."""
        if self._tensor_backward is not None:
            torch.Tensor.backward = self._tensor_backward  # type: ignore[method-assign]
            _TENSOR_WRITES[0] += 1
            self._tensor_backward = None

    @property
    def serialised_backward_windows(self) -> int:
        """How many backward windows ran with the engine on this thread.

        A loop reads this to check that every window it ran was serialised.
        The guard of a finished window is already released, so the count is the
        only record that it was ever armed.
        """
        return self._serialised_windows

    # ── Module scope tracking ────────────────────────────────────────

    def sync_scope_hooks(self) -> None:
        """Match the scope hooks to the mode the Vigil is in.

        The hooks exist to put a module path on each recorded operation.  A
        replayed operation records nothing and carries no scope, so from
        activation onward each hook is a Python call per module per iteration
        that reaches a value nobody reads.  Removing them also gives
        nn.Module._call_impl its no-hooks fast path back.

        The reverse direction matters as much.  A divergence puts the Vigil
        back to recording, and a session that only ever took hooks off would
        record every later region without a module path on any operation.  So
        this reads the mode and installs or removes to match it.

        The scope hash is not part of the region content hash, so neither
        direction can turn into a divergence of its own.

        The backward wrapper calls this once per iteration.  A loop with no
        backward pass calls it itself.
        """
        scope_model = None if self._scope_model is None else self._scope_model()
        if scope_model is None:
            return
        compiled = self.is_compiled()
        if compiled and self._hook_handles:
            self._remove_hooks()
            if self._verbose:
                log.info("[crucible] region activated, scope hooks removed")
        elif not compiled and not self._hook_handles:
            self.track_modules(scope_model)

    def track_modules(self, model: "nn.Module", backward_hooks: bool = False) -> None:
        """Install scope hooks on all modules for hierarchy tracking.

        Each hook sets the CrucibleState TLS scope_hash to the FNV-1a hash
        of the module's path (e.g. "layer1.0.conv1").  The C++ fallback
        reads this per-op and records it in the TraceRing.

        Forward hooks: always installed. Fire when model(x) enters each module.
        Backward hooks: opt-in (backward_hooks=True). Fire during loss.backward().
            WARNING: backward hooks conflict with PyTorch's inplace ops (relu_).
            When disabled, backward ops inherit the last forward module's scope.
        """
        if not self._dispatch:
            raise RuntimeError("track_modules() requires active CrucibleNative context")

        self._remove_hooks()  # clean any previous hooks
        self._scope_model = weakref.ref(model)

        for name, module in model.named_modules():
            if not name:
                name = "<root>"
            scope_hash = _fnv1a(name.encode("utf-8"))
            self._scope_names[scope_hash] = name

            # Forward pre-hook: sets scope for ops during forward pass
            handle = module.register_forward_pre_hook(
                self._make_forward_hook(scope_hash))
            self._hook_handles.append(handle)

            # Backward pre-hook: optional (conflicts with inplace ops)
            if backward_hooks:
                handle = module.register_full_backward_pre_hook(
                    self._make_backward_hook(scope_hash))
                self._hook_handles.append(handle)

        if self._verbose:
            n_modules = len(self._scope_names)
            kind = "fwd+bwd" if backward_hooks else "fwd-only"
            log.info("[crucible] tracking %d modules (%d hooks, %s)",
                     n_modules, len(self._hook_handles), kind)

    def _make_forward_hook(self, scope_hash: int) -> Callable[..., None]:
        """Build the forward pre-hook that names one module's scope."""
        dispatch = self._dispatch

        def hook(module: "nn.Module", input: Any) -> None:
            """Set the scope hash the next recorded operations carry."""
            dispatch.set_scope(scope_hash)
        return hook

    def _make_backward_hook(self, scope_hash: int) -> Callable[..., None]:
        """Build the backward pre-hook that names one module's scope."""
        dispatch = self._dispatch

        def hook(module: "nn.Module", grad_output: Any) -> None:
            """Set the scope hash the next recorded operations carry."""
            dispatch.set_scope(scope_hash)
        return hook

    def _remove_hooks(self) -> None:
        """Remove every scope hook this controller installed."""
        for h in self._hook_handles:
            h.remove()
        self._hook_handles.clear()

    def _mark_step(self, optimizer: optim.Optimizer, args: Any, kwargs: Any) -> None:
        """Mark the end of the step of an optimizer on the Vigil of this session (the global step post hook).

        The hook of PyTorch runs after the ops of the step, on the thread of the
        step.  A step on another thread marks nothing, because the Vigil of this
        session records the loop of its own thread (mark_iteration_entry).

        A long loop shows a pause of its recording while it runs.  So the hook
        reads the status at the steps 1, 2, 4, 8 and so on, which a loop with
        many steps does not feel.
        """
        del optimizer, args, kwargs
        if self._handle == 0 or self._dispatch is None:
            return
        if not self._dispatch.mark_iteration_entry(self._handle) or self._vessel is None:
            return
        self._steps += 1
        if self._steps & (self._steps - 1) == 0:
            self._notes.tell(self._vessel.status(self._handle))

    def mark_iteration(self) -> None:
        """Mark the end of an iteration of a loop that steps no optimizer of PyTorch.

        A loop that updates the parameters by hand calls it where the step of
        an optimizer would be: after the update, before the first op of the
        next iteration.  The detector of iterations then cuts each iteration
        there, as it does at a step.

        Raises:
            RuntimeError: If the session is not active
            CrucibleHandleError: If the library refuses the handle
        """
        if not self._active or self._dispatch is None:
            raise RuntimeError("mark_iteration needs an active session: enter the session first")
        if not self._dispatch.mark_iteration_entry(self._handle):
            raise CrucibleWrongThreadError(
                "mark_iteration: the Vigil of this session belongs to another thread.  Call it on the thread of the "
                "session")

    # ── Trace export ─────────────────────────────────────────────────

    def export_trace(self, path: str) -> bool:
        """Export the active compiled region as .crtrace binary.

        One C call flushes the ring buffer, waits for the bg thread to
        process all pending entries, then serializes the RegionNode to disk
        (crucible_export_crtrace).

        Some equal iterations in a row have one region.  The file then shows the
        first one of them, with its data scalars, such as a learning rate, and
        with the versions of its tensors.

        Requires at least 2 complete iterations for the IterationDetector
        to have built a region.  Returns True on success.

        The file holds one iteration, as the Vigil recorded it.  A later
        iteration that replays the region leaves no record.  So the gradient
        mode, the other modes, the callsites and the values of the data scalars
        are those of the recorded iteration.

        Raises:
            CrucibleStaleHandleError: If the controller has no live Vigil
            RuntimeError: If the background thread stopped before the flush completed
        """
        # The schema tables are one pair for the process, so the names that
        # the dispatch library registered while it recorded are already in
        # the tables that the export reads.
        result = self._live_vessel().export_crtrace(self._handle, path)
        if not result.is_flushed:
            raise RuntimeError(FLUSH_NOT_COMPLETE)
        if self._verbose:
            if result.num_ops == 0:
                log.info("[crucible] no active region (bg_iterations=%d)", result.bg_iterations)
                log.info("[crucible] need 2+ complete iterations for detection")
            elif result.is_written:
                log.info("[crucible] exported %d ops to %s", result.num_ops, path)
            else:
                log.error("[crucible] export failed: %s", path)
        return bool(result.is_written)

    # ── Queries ──────────────────────────────────────────────────────
    #
    # Each query reads the Vigil of the session through its handle.  The
    # library checks the handle, so a query after the end of the session
    # raises CrucibleStaleHandleError, and a query on a thread that does not
    # hold the Vigil raises CrucibleWrongThreadError.  The process continues.

    def _live_vessel(self) -> "_VesselLib":
        """The vessel library of the session, for a query of its Vigil.

        Raises:
            CrucibleStaleHandleError: If the controller never opened a session, so it has no Vigil
        """
        if self._vessel is None:
            raise CrucibleStaleHandleError("the controller opened no session, so it has no Vigil")
        return self._vessel

    def flush(self) -> None:
        """Wait until the background thread processed each recorded op and the exit of each forward.

        So the region of a forward that ended before the call is there after it, and the next call can replay it.

        Raises:
            RuntimeError: If the background thread stopped before the flush completed, or got no memory for an op
            CrucibleHandleError: If the controller has no live Vigil that this thread holds
        """
        self._live_vessel().flush(self._handle)

    def status(self) -> CrucibleStatus:
        """The status of the Vigil in one block: one call for each field that a caller reads together."""
        return self._live_vessel().status(self._handle)

    def memory_policy(self) -> MemoryPolicy:
        """The memory policy that the attach gave this thread, or the reason why it gave none."""
        return self._live_vessel().memory_policy(self._handle)

    def is_compiled(self) -> bool:
        """True once the Vigil replays a region instead of recording one."""
        return self._live_vessel().is_compiled(self._handle)

    @contextlib.contextmanager
    def unrecorded(self) -> Iterator["CrucibleNative"]:
        """Run the body with the TLS mode INACTIVE, so no op of the body reaches the Vigil.

        A compare of two results, or a reference that the caller computes in a
        session, runs ops that no iteration of the region holds.  The Vigil
        records them, and a Vigil that replays a region then diverges.  The
        body runs them with no record, and the mode of the thread before the
        body comes back after it, also when the body raises.

        Raises:
            RuntimeError: If the controller opened no session, so it loaded no dispatch library
        """
        dispatch = self._dispatch
        if dispatch is None:
            raise RuntimeError("unrecorded needs the dispatch library of a session")
        mode = dispatch.get_mode()
        dispatch.set_mode(TlsMode.INACTIVE)
        try:
            yield self
        finally:
            dispatch.set_mode(mode)

    def tensor_refusals(self) -> dict[str, int]:
        """The count of the refused tensors of each kind in the process (_DispatchLib.tensor_refusals).

        The counts belong to the process, so a read after the end of the session gives them too.

        Raises:
            CrucibleStaleHandleError: If the controller never opened a session, so it loaded no dispatch library
        """
        if self._dispatch is None:
            raise CrucibleStaleHandleError("the controller opened no session, so it loaded no dispatch library")
        return self._dispatch.tensor_refusals()

    def compiled_iterations(self) -> int:
        """The number of iterations the Vigil has replayed."""
        return self._live_vessel().compiled_iterations(self._handle)

    def diverged_count(self) -> int:
        """The number of times a replayed operation failed its guard."""
        return self._live_vessel().diverged_count(self._handle)

    def bg_iterations(self) -> int:
        """The number of iteration boundaries the background thread found."""
        return self._live_vessel().bg_iterations(self._handle)

    def ring_size(self) -> int:
        """The number of entries waiting in the TraceRing."""
        return self._live_vessel().ring_size(self._handle)

    def metalog_size(self) -> int:
        """The number of entries waiting in the MetaLog."""
        return self._live_vessel().metalog_size(self._handle)

    def active_num_ops(self) -> int:
        """The number of operations in the active region."""
        return self._live_vessel().active_num_ops(self._handle)

    def active_content_hash(self) -> int:
        """The content hash of the active region, or 0 when the Vigil has no region."""
        return self._live_vessel().active_content_hash(self._handle)

    def active_region_slots(self) -> list[RegionSlot]:
        """The slots of the memory plan of the active region, or no slot when the Vigil has no region."""
        return self._live_vessel().active_region_slots(self._handle)

    def active_pool_bytes(self) -> int:
        """The bytes of the pool of the plan of the active region, or 0 when the Vigil has no region."""
        return self._live_vessel().active_pool_bytes(self._handle)

    def bound_scalars(self) -> list[BoundScalar]:
        """The data slots of the replayed region with the values that the replay bound last, or no slot."""
        return self._live_vessel().bound_scalars(self._handle)

    # ── Autograd engine serialisation ────────────────────────────────
    #
    # The recorded op order is the trace's identity.  It fixes the region
    # content hash, the memory plan and the replay order.  The ring is
    # single-producer, so one thread alone can contribute to that order.
    #
    # By default this runtime runs a backward pass on several threads.
    # Engine::execute_with_graph_task drives the graph task's CPU ready
    # queue on the calling thread, and one worker thread serves each
    # accelerator.  A graph with a host branch and a device branch runs
    # its backward pass on two threads at the same time.  A graph across
    # two accelerators runs on two worker threads, with the calling thread
    # parked.  Every thread but the first is turned away at the ring, so
    # the trace of an accelerator model was short by its whole backward
    # window.
    #
    # Engine::ready_queue routes every node to the CPU ready queue when
    # multithreading is off, and the calling thread drives that queue.
    # One thread then produces the whole backward pass, the producer gate
    # admits it, and the window reaches the trace.
    #
    # Serialising removes a source of variation rather than adding one.
    # Measured on three accelerators, 80 runs for each mode, over a graph
    # with several paths into one leaf: the default engine gave two
    # distinct gradients, 78 runs against 2, and the serialised engine
    # gave one.  Accumulation order decides that gradient, and the order
    # is what the worker threads leave undefined.
    #
    # The guard covers every backward window the Vigil sees, recording and
    # compiled alike.  A compiled dispatch records nothing, but it advances
    # the replay cursor one operation at a time, and the region it walks is
    # a recording of the serialised stream.  A backward window that keeps
    # its worker threads reaches the producer gate on those threads and is
    # turned away, so the cursor stands still across the whole window and
    # the first operation after it fails its guard.  Measured on cuda:0
    # with the guard lifted under replay: the cursor reached index 286 of
    # an 801-operation region, where the region holds aten::zero_ from the
    # engine-driven window and the arriving operation was
    # aten::_foreach_mul_.Scalar from the optimizer.
    #
    # Replaying a stream needs the same single producer that recorded it.
    # That is the rule the Tensor.backward wrapper encodes: it arms the guard
    # across every window, whichever mode the Vigil is in.

    def _arm_backward_serialisation(self) -> None:
        """Make the next backward pass run on this thread alone."""
        if self._mt_guard is not None:
            return
        guard = torch.autograd.set_multithreading_enabled(False)
        guard.__enter__()
        self._mt_guard = guard
        self._serialised_windows += 1

    def _disarm_backward_serialisation(self) -> None:
        """Give the backward pass its worker threads back."""
        if self._mt_guard is not None:
            self._mt_guard.__exit__(None, None, None)
            self._mt_guard = None

    @property
    def backward_serialised(self) -> bool:
        """True while the guard holds the engine on the calling thread."""
        return self._mt_guard is not None

    @contextlib.contextmanager
    def recording_backward(self) -> Iterator["CrucibleNative"]:
        """Serialise the autograd engine across one backward pass.

        The Tensor.backward wrapper uses this, so a loop that writes
        loss.backward() gets it without asking.  A loop that reaches the engine
        another way asks for it:

            with ctx.recording_backward():
                torch.autograd.backward(loss)

        The body runs on one thread whether the Vigil records the window or
        replays it.  Refer to the note above.
        """
        # A guard already armed by an enclosing call stays with that caller,
        # so the restore below belongs to whoever armed it.
        armed_here = not self.backward_serialised
        if armed_here:
            self._arm_backward_serialisation()
        try:
            yield self
        finally:
            if armed_here:
                self._disarm_backward_serialisation()

    @property
    def scope_names(self) -> dict[int, str]:
        """Map of scope_hash -> module path for all tracked modules."""
        return self._scope_names


# =====================================================================
# attach — the way in
# =====================================================================

def attach(model: "nn.Module",
           optimizer: "optim.Optimizer | None" = None,
           loader: Iterable[Any] | None = None,
           device: "torch.device | str | None" = None,
           *,
           verbose: bool = False,
           vessel_lib_path: str | None = None,
           dispatch_lib_path: str | None = None) -> CrucibleNative:
    """Put the recorder on one training loop and return the live controller.

    The controller comes back active, so both spellings work:

        ctx = attach(model, optimizer, device="cuda:0")
        ...
        ctx.detach()

        with attach(model, optimizer, device="cuda:0") as ctx:
            ...

    Args:
        model: The model to record.  attach moves it to the device when one is
            named, keeps torch.compile off it, and tracks its module hierarchy
        optimizer: The optimizer of the loop, held for reference and checked
            against the phase derivation.  None when the loop has none
        loader: The data source of the loop, held for reference.  Nothing reads
            it yet: absorbing the input pipeline is a later layer of the runtime
        device: Where the model runs.  None leaves the model where it is, which
            is what a loop that places its own parameters wants
        verbose: Log the lifecycle of the recorder
        vessel_lib_path: An explicit path to libcrucible_vessel.so
        dispatch_lib_path: An explicit path to libcrucible_dispatch.so

    Returns:
        The active controller

    Raises:
        RuntimeError: If the PyTorch build carries no DispatchKey::Crucible
    """
    controller = CrucibleNative(vessel_lib_path=vessel_lib_path,
                                dispatch_lib_path=dispatch_lib_path,
                                verbose=verbose)
    controller.__enter__()
    try:
        controller.bind(model, optimizer, loader, device)
    except BaseException:
        controller.detach()
        raise
    return controller
