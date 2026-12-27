#!/usr/bin/env python3
"""Each name of PyTorch that gives the bytes of a tensor to the host with no op is a host read (HOST_READS).

A replay runs no Python of the forward.  A name that reads a tensor on the
host, or writes into one, and runs no op of the dispatcher leaves no trace in
the record.  So the prepare must refuse a forward that calls it, and the trace
of the forward knows such a call only by its name.

    census            each name of the class torch.Tensor and each function of
                      torch._C that can take a tensor is a host read or has a
                      class in this file.  A name that a new PyTorch adds has
                      none, and the case fails with the name
    read by NAME      a forward multiplies by a number of a buffer that it reads
                      by the name, and the program then writes other numbers
                      into the buffer.  The wrap refuses the forward with the
                      name, and each call gives the result of eager
    write by NAME     a forward writes zeros over a result by the name.  The
                      result is zero before the write in the first calls, so
                      no follow shows the write.  The wrap refuses the forward,
                      and each call gives the result of eager
    held OBJECT       a forward reads the memory of a buffer through an object
                      that the module holds, such as an array or a function.
                      The wrap refuses the forward
    given FORM        a forward gives a function to C code, which calls it with
                      no event.  The wrap refuses the forward with the name of
                      the function

A storage object needs no census of its own.  A forward gets the storage of a
tensor only through a host read, and the held cases refuse a storage that the
module holds.

Usage:
    python test_host_reads.py [CASE ...]

Exit 0 when each case passes, 1 otherwise.
"""

from __future__ import annotations

import functools
import operator
import re
import sys
import time
import zlib
from collections.abc import Callable
from pathlib import Path
from typing import Any

import numpy
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))

from case_runner import run_cases
from crucible_native import CrucibleNative, ReplayOutcome
from replay_pins import HOST_READS

WIDTH = 8
CALLS = 60
# The call that changes the numbers of the buffer, or the sign of the input.  A plan has its proof long before it.
CHANGE = 30

# The reason of the names that test_tensor_facts.py judges one by one.
FACTS_OF_A_TENSOR = "a fact of the type, the shape, the device or the autograd state"
# The names of torch.Tensor that are no host read, by the reason.  The names of
# the operators of ATen are not here: such a method runs its op.
TENSOR_NAMES = {
    "an op runs under the name of another operator, or Python finds no operand":
        "H T __abs__ __add__ __div__ __eq__ __floordiv__ __ge__ __gt__ __iadd__ __idiv__ __ifloordiv__ __imod__ "
        "__imul__ __invert__ __ipow__ __isub__ __itruediv__ __le__ __lt__ __matmul__ __mod__ __mul__ __ne__ __neg__ "
        "__pos__ __pow__ __radd__ __rand__ __rdiv__ __rfloordiv__ __rlshift__ __rmatmul__ __rmod__ __rmul__ __ror__ "
        "__rpow__ __rrshift__ __rsub__ __rtruediv__ __rxor__ __sub__ __truediv__ __getitem__ __setitem__ __delitem__ "
        "__iter__ __reversed__ bfloat16 bool byte cdouble cfloat char cpu cuda double float half int ipu long lu "
        "module_load mtia new_tensor short to_sparse_coo type unique xpu",
    "aten::item runs, and the scan of the prepare refuses it":
        "__bool__ __complex__ __contains__ __float__ __format__ __index__ __int__ __long__ __nonzero__",
    "a host read runs inside, and the trace sees that call":
        "__array__ __cuda_array_interface__ __deepcopy__ __reduce_ex__ __repr__ __setstate__ _reduce_ex_internal "
        "is_shared share_memory_ storage_type",
    "the identity of the object, whose forms test_tensor_facts.py judges": "__hash__",
    FACTS_OF_A_TENSOR:
        "__dlpack_device__ __len__ _backward_hooks _base _cdata _grad _grad_fn _has_grad_dtype_override "
        "_has_symbolic_sizes_strides _is_view _post_accumulate_grad_hooks _python_dispatch _use_count device dim_order "
        "dtype element_size grad grad_dtype grad_fn is_cpu is_cuda is_ipu is_maia is_meta is_mkldnn is_mps is_mtia "
        "is_nested is_quantized is_sparse is_sparse_csr is_vulkan is_xla is_xpu itemsize layout name nbytes ndim "
        "ndimension nelement requires_grad shape volatile",
    "another tensor object, whose bytes a later call reads":
        "__array_wrap__ __new__ _dtensor__new__ _make_subclass _make_wrapper_subclass _rev_view_func_unsafe _view_func "
        "_view_func_unsafe as_subclass new",
    "a part of autograd": "backward register_hook register_post_accumulate_grad_hook reinforce",
    "a method that only raises an error in PyTorch 2.16": "cholesky eig lstsq qr solve symeig",
    # A C extension takes the table of functions of __dlpack_c_exchange_api__, and the wrap refuses a forward that calls
    # a C extension.
    "a part of the class":
        "__annotate_func__ __array_priority__ __class__ __dict__ __dir__ __dlpack_c_exchange_api__ __doc__ "
        "__firstlineno__ __init_subclass__ __module__ __static_attributes__ __subclasshook__ __torch_dispatch__ "
        "__torch_function__ __weakref__ _clear_non_serializable_cached_data _fix_weakref",
}

# The functions of torch._C that can take a tensor or that name no signature, and that are no host read, by the reason.
FUNCTION_NAMES = {
    "a setting or a state of the process, and no tensor":
        "_autograd_init _c10d_init _clear_DTensor_sharding_propagator_cache _current_autograd_node "
        "_current_graph_task_execution_order _current_graph_task_id _cxx_compiler _cxx_flags "
        "_debug_only_are_vmap_fallback_warnings_enabled _debug_only_display_vmap_fallback_warnings "
        "_dist_autograd_init _ensureCUDADeviceGuardSet _ensureXPUDeviceGuardSet _enter_dual_level "
        "_error_if_any_worker_fails _exit_dual_level _faulty_agent_init _get_DTensor_sharding_propagator_cache_stats "
        "_get_all_dtypes _get_backcompat_broadcast_warn _get_backcompat_keepdim_warn _get_cpp_backtrace "
        "_get_cpu_allow_fp16_reduced_precision_reduction _get_cpu_capability "
        "_get_cublas_allow_bf16_reduced_precision_reduction _get_cublas_allow_fp16_accumulation "
        "_get_cublas_allow_fp16_reduced_precision_reduction _get_cublas_allow_tf32 _get_cublaslt_prefer_grouped_gemm "
        "_get_cudnn_allow_tf32 _get_cudnn_benchmark _get_cudnn_depthwise_kernel _get_cudnn_deterministic "
        "_get_cudnn_enabled _get_cudnn_sdp_enabled _get_default_device _get_deterministic_algorithms "
        "_get_deterministic_algorithms_warn_only _get_deterministic_fill_uninitialized_memory _get_dispatch_mode "
        "_get_dispatch_stack_at _get_fa3_sdp_enabled _get_fa4_sdp_enabled _get_flash_sdp_enabled "
        "_get_float32_matmul_precision _get_function_stack_at _get_graph_exec_group "
        "_get_math_sdp_allow_fp16_bf16_reduction _get_math_sdp_enabled _get_mem_efficient_sdp_enabled "
        "_get_miopen_immediate _get_mkldnn_deterministic _get_mkldnn_enabled _get_nnpack_enabled "
        "_get_onednn_allow_tf32 _get_overrideable_sdp_enabled _get_privateuse1_backend_name _get_qengine "
        "_get_sdp_priority_order _get_symbolize_mode _get_thread_name _get_warnAlways _has_distributed "
        "_initExtension _init_names _is_any_autocast_enabled _is_autocast_available "
        "_is_default_mobile_cpu_allocator_set _is_fwd_grad_enabled _is_grad_layout_enforcement_enabled "
        "_is_multithreading_enabled _is_torch_function_all_disabled _is_torch_function_enabled "
        "_is_torch_function_mode_enabled _is_view_replay_enabled _is_xnnpack_enabled _len_torch_dispatch_stack "
        "_len_torch_function_stack _log_api_usage_once _mps_acquireEvent _mps_currentAllocatedMemory "
        "_mps_deviceSynchronize _mps_driverAllocatedMemory _mps_elapsedTimeOfEvents _mps_emptyCache "
        "_mps_get_default_generator _mps_has_mpp _mps_is_available _mps_is_in_bad_fork _mps_is_on_macos_or_newer "
        "_mps_maxBufferLength _mps_profilerStartTrace _mps_profilerStopTrace _mps_queryEvent "
        "_mps_recommendedMaxMemory _mps_recordEvent _mps_releaseEvent _mps_setMemoryFraction _mps_synchronizeEvent "
        "_mps_waitForEvent _mtia_attachOutOfMemoryObserver _multiprocessing_init _override_stale_capture_stream "
        "_parallel_info _peek_should_skip_torch_function _pop_torch_dispatch_stack _pop_torch_function_stack "
        "_push_on_torch_dispatch_stack _push_on_torch_function_stack _reinit_DTensor_dispatch_logger "
        "_remove_worker_pids _rename_privateuse1_backend _rpc_init _set_backcompat_broadcast_warn "
        "_set_backcompat_keepdim_warn _set_check_sparse_tensor_invariants "
        "_set_cpu_allow_fp16_reduced_precision_reduction _set_cublas_allow_bf16_reduced_precision_reduction "
        "_set_cublas_allow_fp16_accumulation _set_cublas_allow_fp16_reduced_precision_reduction "
        "_set_cublas_allow_tf32 _set_cublaslt_prefer_grouped_gemm _set_cudnn_allow_tf32 _set_cudnn_benchmark "
        "_set_cudnn_depthwise_kernel _set_cudnn_deterministic _set_cudnn_enabled _set_default_dtype "
        "_set_default_mobile_cpu_allocator _set_default_tensor_type _set_deterministic_algorithms "
        "_set_deterministic_fill_uninitialized_memory _set_dispatch_mode _set_float32_matmul_precision "
        "_set_fwd_grad_enabled _set_generator_metaclass _set_grad_enabled _set_grad_layout_enforcement_enabled "
        "_set_graph_exec_group _set_math_sdp_allow_fp16_bf16_reduction _set_miopen_immediate "
        "_set_mkldnn_deterministic _set_mkldnn_enabled _set_multithreading_enabled _set_nnpack_enabled "
        "_set_onednn_allow_tf32 _set_override_stale_capture_stream _set_qengine _set_sdp_priority_order "
        "_set_sdp_use_cudnn _set_sdp_use_fa3 _set_sdp_use_fa4 _set_sdp_use_flash _set_sdp_use_math "
        "_set_sdp_use_mem_efficient _set_sdp_use_overrideable _set_skip_next_torch_function _set_thread_name "
        "_set_view_replay_enabled _set_warnAlways _set_warn_on_accumulate_grad_stream_mismatch _set_worker_pids "
        "_set_worker_signal_handlers _show_config _skip_one_hop_torch_function _supported_qengines "
        "_unset_default_mobile_cpu_allocator _unset_dispatch_mode _vmapmode_decrement_nesting "
        "_vmapmode_increment_nesting _warn _warn_deprecation _warn_on_accumulate_grad_stream_mismatch "
        "_will_engine_execute_node autocast_decrement_nesting autocast_increment_nesting clear_autocast_cache "
        "get_autocast_cpu_dtype get_autocast_dtype get_autocast_gpu_dtype get_autocast_ipu_dtype "
        "get_autocast_xla_dtype init_num_threads is_anomaly_check_nan_enabled is_anomaly_enabled "
        "is_autocast_cache_enabled is_autocast_cpu_enabled is_autocast_enabled is_autocast_ipu_enabled "
        "is_autocast_xla_enabled set_anomaly_enabled set_autocast_cache_enabled set_autocast_cpu_dtype "
        "set_autocast_cpu_enabled set_autocast_dtype set_autocast_enabled set_autocast_gpu_dtype "
        "set_autocast_ipu_dtype set_autocast_ipu_enabled set_autocast_xla_dtype set_autocast_xla_enabled "
        "set_num_interop_threads set_num_threads",
    "a function that ends the process": "_abort _crash_if_aten_asan _crash_if_csrc_asan _crash_if_csrc_ubsan "
                                        "_crash_if_debug_asserts_fail _crash_if_vptr_ubsan",
    FACTS_OF_A_TENSOR:
        "_DTensor_compute_global_tensor_info _any_requires_grad _check_sparse_tensor_invariants "
        "_conv_determine_backend_memory_format _dispatch_isTensorSubclassLike _dispatch_key_set _dispatch_keys "
        "_get_cudnn_batch_norm_reserve_space_size _get_tensor_metadata _group_tensors_by_device_and_dtype _has_storage "
        "_has_storage_data _infer_size _is_cow_tensor _non_sym_sizes _select_batch_norm_backend _select_conv_backend "
        "_torchDeviceToDLDevice",
    "the class of an object, or a call of Python code that it gives":
        "_DTensor_OpSchema_post_init _DTensor_OpSchema_recompute_comparison_key _add_docstr _awaitable "
        "_awaitable_nowait _check_schema_allow_fake_script_object _create_object_with_type "
        "_disabled_torch_dispatch_impl _disabled_torch_function_impl _dispatch_make_pyobj_dispatch_fns "
        "_dispatch_set_report_error_callback _fx_map_aggregate _fx_map_arg _has_torch_function "
        "_has_torch_function_unary _has_torch_function_variadic _is_pybind11_type _ivalue_debug_python_object "
        "_maybe_call_torch_function_for_op_packet _register_py_class_for_device _stash_obj_in_tls",
    "a fake or a functional tensor, or a mark of a tensor, and no byte":
        "_add_cached_tensor _clear_fake_real_tensor _commit_update _copy_backend_meta _cow_record_done _fake_device "
        "_fake_tensor_to_list _from_meta_and_device _get_fake_constant _get_fake_dispatch_keys _get_fake_item_memo "
        "_get_fake_sym_memo _get_real_tensor _increment_version _invalidate_fake_constant_aliases _is_cached_tensor "
        "_is_fake_tensor _maybe_get_fake_mode _propagate_xla_data _remove_cached_tensor _replace_ _set_conj "
        "_set_fake_constant _set_fake_device _set_fake_dispatch_keys _set_fake_item_memo _set_fake_sym_memo _set_neg "
        "_set_real_tensor _set_storage_access_error_msg _set_tensor_metadata _set_throw_on_mutable_data_ptr "
        "_set_warn_deprecated_on_mutable_data_ptr",
    # The record names a storage and no tensor object, so an op after the swap reads the right one.  The other function
    # leaves a tensor with no storage, and each later op of it raises an error.
    "the storage of a tensor object changes, and no byte": "_swap_tensor_impl _unsafe_reset_storage",
    "an op runs, and the record of the forward holds it": "_dispatch_call_boxed _jit_resolve_packet",
    # A forward has no storage without a host read, and no capsule and no table of functions without one either.
    "an object that a forward gets only by a host read":
        "_const_dlpack_exchange_api _dlpack_exchange_api _from_dlpack _gds_deregister_buffer _gds_deregister_handle "
        "_gds_load_storage _gds_load_storage_async _gds_register_buffer _gds_register_handle _gds_save_storage "
        "_gds_save_storage_async",
    "a file or a text goes into a module, and no tensor goes out":
        "_get_model_extra_files _get_model_extra_files_from_buffer _import_ir_module_from_package "
        "_load_for_lite_interpreter _load_for_lite_interpreter_from_buffer import_ir_module "
        "import_ir_module_from_buffer",
    "a part of the compiler of TorchScript or of the export to ONNX, which works on a graph":
        "_create_function_from_trace _create_function_from_trace_with_dict _create_graph_by_tracing "
        "_fuse_to_static_module _get_value_trace _jit_assert_is_instance _jit_check_alias_annotation _jit_flatten "
        "_jit_fuser_get_fused_kernel_code _jit_interpret_graph _jit_is_script_object "
        "_jit_nvfuser_set_comparison_callback _jit_object_is_non_holding _jit_onnx_convert_pattern_from_subblock "
        "_jit_onnx_log _jit_pass_complete_shape_analysis _jit_pass_create_autodiff_subgraphs "
        "_jit_pass_filter_non_tensor_arguments _jit_pass_insert_prepacked_ops _jit_pass_metal_insert_prepacked_ops "
        "_jit_pass_onnx_assign_output_shape _jit_pass_onnx_block _jit_pass_onnx_constant_fold "
        "_jit_pass_onnx_deduplicate_initializers _jit_pass_onnx_eliminate_unused_items _jit_pass_onnx_eval_peephole "
        "_jit_pass_onnx_graph_shape_type_inference _jit_pass_onnx_node_shape_type_inference "
        "_jit_pass_onnx_quantization_insert_permutes _jit_pass_onnx_track_scope_attributes "
        "_jit_pass_onnx_unpack_quantized_weights _jit_pass_propagate_shapes_on_graph_and_build_compute "
        "_jit_pass_swap_functional_linear _jit_pass_transform_conv1d_to_conv2d _jit_pass_vulkan_insert_prepacked_ops "
        "_jit_script_class_compile _jit_script_compile _jit_script_compile_overload _jit_script_interface_compile "
        "_jit_set_emit_hooks _jit_to_backend _jit_to_backend_selective _jit_to_static_module _jit_trace_graph "
        "_jit_trace_module _jit_try_infer_type _jit_unflatten _propagate_and_assign_input_shapes _propagate_shapes "
        "_resolve_type _resolve_type_from_object _set_value_trace _tracer_set_get_unique_name_fn fork",
}

# The words of a signature of pybind11 whose type can hold a tensor.
TENSOR_HOLDERS = re.compile(r"Tensor|IValue|object|Any|Callable|\*args|\b(tuple|dict|list|set)\b(?!\[)")


def can_take_tensor(name: str, function: Any) -> bool:
    """True for a function of torch._C with a parameter that can hold a tensor, and for one whose text states no
    signature."""
    signatures = [line for line in (function.__doc__ or "").splitlines()
                  if re.match(rf"(\d+\. )?{re.escape(name)}\(", line)]
    if not signatures or not all(") -> " in line for line in signatures):
        return True
    return any(TENSOR_HOLDERS.search(line.split(") -> ")[0]) for line in signatures)


def names_to_judge() -> dict[str, set[str]]:
    """The names that need a class, by their owner: those of torch.Tensor that no operator of ATen has and that object
    does not define, and the functions of torch._C that can take a tensor.  Linear in the names."""
    operators = {name.split("::")[1].split(".")[0] for name in torch._C._dispatch_get_all_op_names()
                 if name.startswith("aten::")}
    missing = object()
    functions = {name: getattr(torch._C, name) for name in dir(torch._C)}
    return {
        "torch.Tensor": {name for name in dir(torch.Tensor) if name not in operators
                         and getattr(torch.Tensor, name, missing) is not getattr(object, name, None)},
        "torch._C": {name for name, function in functions.items()
                     if callable(function) and not isinstance(function, type) and can_take_tensor(name, function)},
    }


def judge_census() -> list[str]:
    """Find each name with no class, and each name with two."""
    problems = []
    for (owner, names), table in zip(names_to_judge().items(), (TENSOR_NAMES, FUNCTION_NAMES), strict=True):
        classified = [name for text in table.values() for name in text.split()]
        for name in sorted(names - set(classified) - HOST_READS):
            problems.append(f"{owner}.{name} has no class.  When it gives the bytes or the address of a tensor to the "
                            f"host with no op, or writes into one, put it into HOST_READS of replay_pins.py.  Else put "
                            f"it into the table of this test with its reason")
        for name in sorted({name for name in classified if classified.count(name) > 1 or name in HOST_READS}):
            problems.append(f"{owner}.{name} has two classes")
    return problems


class Reader(nn.Module):
    """A layer times a number that a function reads from a buffer, or from an object that shares its memory."""

    def __init__(self, read: Callable[[Any], float], hold: Callable[[torch.Tensor], Any] | None) -> None:
        """Make the layer from a fixed seed, and the buffer of twos."""
        super().__init__()
        torch.manual_seed(5)
        self.lin = nn.Linear(WIDTH, WIDTH)
        self.register_buffer("scale", torch.full((4,), 2.0))
        self.read = read
        self.held = None if hold is None else hold(self.scale)

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the layer, and read the number."""
        return self.lin(source) * self.read(self.scale if self.held is None else self.held)


class Writer(nn.Module):
    """One more than the relu of the input, after a function wrote zeros over the relu."""

    def __init__(self, write: Callable[[torch.Tensor], Any]) -> None:
        """Keep the function."""
        super().__init__()
        self.write = write

    def forward(self, source: torch.Tensor) -> torch.Tensor:
        """Run the ops and the write."""
        result = torch.relu(source)
        self.write(result)
        return result + 1.0


def judge(model: nn.Module, name: str, is_write: bool) -> list[str]:
    """Call a module, compare each result with the one of its own forward, and find a name in the reason of the refusal.

    The address of a buffer is a number of its module alone, so a twin would give another result.
    """
    torch.manual_seed(1)
    problems, wrong = [], 0
    with CrucibleNative() as ctx, torch.no_grad():
        ctx.enable_region_replay(model)
        for call in range(CALLS):
            source = torch.rand(4, WIDTH) + 0.5
            if is_write and call < CHANGE:
                source = -source
            if not is_write and call == CHANGE:
                model.scale.fill_(7.0)
            result = model(source)
            with ctx.unrecorded():
                wrong += int(not torch.equal(result, type(model).forward(model, source)))
            ctx.flush()
        replays, refusal = ctx.replay_outcomes[ReplayOutcome.DONE], str(ctx.replay_refusal)
    if wrong != 0:
        problems.append(f"{wrong} of {CALLS} calls give a wrong result")
    if replays != 0 or name not in refusal:
        problems.append(f"{replays} calls replay, and the refusal is {refusal!r}")
    return problems


def first_of(call: Callable[[Callable[..., Any]], Any]) -> float:
    """The first number that a method of a tensor gives to a function."""
    seen: list[Any] = []

    def keep(*values: Any) -> Any:
        """Keep the first value, and give it back."""
        seen.append(values[0])
        return values[0]

    call(keep)
    return float(seen[0])


READS: dict[str, Callable[[torch.Tensor], float]] = {
    "apply_": lambda tensor: first_of(tensor.apply_),
    "map_": lambda tensor: first_of(lambda keep: tensor.map_(tensor, keep)),
    "map2_": lambda tensor: first_of(lambda keep: tensor.map2_(tensor, tensor, keep)),
    "_pickle_save": lambda tensor: float(zlib.crc32(torch._C._pickle_save((tensor,))) % 9973),
    "_to_dlpack_versioned": lambda tensor: float(numpy.from_dlpack(tensor)[0]),
    "_data_address": lambda tensor: float(torch._C._data_address(tensor) % 4096),
    "_storage_address": lambda tensor: float(torch._C._storage_address(tensor) % 4096),
    "_storage_id": lambda tensor: float(torch._C._storage_id(tensor) % 4096),
    "_overlaps": lambda tensor: 2.0 + float(torch._C._overlaps(tensor, tensor)),
}
WRITES: dict[str, Callable[[torch.Tensor], Any]] = {
    "apply_": lambda tensor: tensor.apply_(lambda _value: 0.0),
    "map_": lambda tensor: tensor.map_(tensor, lambda _left, _right: 0.0),
    "map2_": lambda tensor: tensor.map2_(tensor, tensor, lambda _left, _middle, _right: 0.0),
    "_to_dlpack_versioned": lambda tensor: numpy.from_dlpack(tensor).fill(0.0),
    "numpy": lambda tensor: tensor.numpy().fill(0.0),
    "untyped_storage": lambda tensor: tensor.untyped_storage().fill_(0),
}
HELD: dict[str, tuple[Callable[[torch.Tensor], Any], Callable[[Any], float]]] = {
    "array": (lambda tensor: tensor.numpy(), lambda held: float(held[0])),
    "memoryview": (lambda tensor: memoryview(tensor.numpy()), lambda held: float(held[0])),
    "storage": (lambda tensor: tensor.untyped_storage(), lambda held: float(held[3])),
    "partial": (lambda tensor: functools.partial(torch.Tensor.tolist, tensor), lambda held: held()[0]),
    "methodcaller": (lambda tensor: (operator.methodcaller("tolist"), tensor), lambda held: held[0](held[1])[0]),
}
# Each form with the function that the refusal names.
GIVEN: dict[str, tuple[str, Callable[[torch.Tensor], float]]] = {
    "map": ("tolist", lambda tensor: next(iter(map(torch.Tensor.tolist, [tensor])))[0]),
    "bound method": ("tolist", lambda tensor: operator.call(tensor.tolist)[0]),
    "methodcaller": ("tolist", lambda tensor: operator.methodcaller("tolist")(tensor)[0]),
    "sort by the identity": ("id", lambda tensor: 2.0 * len(sorted([tensor], key=id))),
    "clock": ("perf_counter", lambda _tensor: 2.0 + 0.0 * next(iter(time.perf_counter, None))),
}

CASES: dict[str, Callable[[], list[str]]] = {
    "census": judge_census,
    **{f"read by {name}": lambda name=name, read=read: judge(Reader(read, None), name, False)
       for name, read in READS.items()},
    **{f"write by {name}": lambda name=name, write=write: judge(Writer(write), name, True)
       for name, write in WRITES.items()},
    **{f"held {name}": lambda hold=hold, read=read: judge(Reader(read, hold), "Reader.held", False)
       for name, (hold, read) in HELD.items()},
    **{f"given {name}": lambda text=f"the function {function}", read=read: judge(Reader(read, None), text, False)
       for name, (function, read) in GIVEN.items()},
}


def main(names: list[str]) -> int:
    """Run the named cases, or each case (run_cases)."""
    torch.set_num_threads(1)
    return run_cases("test_host_reads", CASES, names)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
