#pragma once

// The names of torch/csrc/autograd/python_variable.h that the replay module
// reads, with no pybind11.  That header of PyTorch includes pybind11, whose
// inline code gives each unit the C text calls, a mutex, its own thread-local
// cells and the throw helpers of libstdc++.  This header declares the two
// classes and the wrap of libtorch_python as PyTorch exports them.  It copies
// the layout of the Python object of a tensor, and the check and the unpack
// of THPVariable_Check and THPVariable_Unpack as one read.
//
// The copies follow the pinned PyTorch of the vessel.  The vessel test
// test_thp_variable.py checks them against PyTorch.  Its module, from
// test/vessel_thp_variable_module.cpp, includes the header of PyTorch beside
// this one.  The build of the module stops when the size, the alignment or
// an offset of ThpVariableLayout differ from THPVariable.  The test then
// checks that the read and the functions of PyTorch give the same answer and
// the same tensor for tensors, parameters, subclasses and other objects, and
// the same error for an object whose isinstance fails.

#include <Python.h>

#include <ATen/core/Tensor.h>
#include <torch/csrc/Export.h>

#include <foundation/Quarantine.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[thp-variable-copies]: the copies read the Python object of a tensor of PyTorch")

// The classes torch.Tensor and torch.nn.Parameter, which libtorch_python sets
// at the import of torch, and the wrap of a tensor in a new Python object.
TORCH_PYTHON_API extern PyObject* THPVariableClass;
TORCH_PYTHON_API extern PyObject* ParameterClass;
TORCH_PYTHON_API PyObject* THPVariable_Wrap(at::TensorBase&& var);

namespace crucible::vessel {

// The layout of THPVariable, the Python object of a tensor: the head of each
// Python object (PyObject_HEAD), the tensor, and the two lists of hooks.
struct ThpVariableLayout {
    PyObject ob_base{};
    at::Tensor cdata{};
    PyObject* backward_hooks = nullptr;
    PyObject* post_accumulate_grad_hooks = nullptr;
};

// The tensor of an object that a check found to be a THPVariable.
[[nodiscard]] inline at::Tensor const* tensor_in(PyObject* object) noexcept {
    return &static_cast<ThpVariableLayout const*>(static_cast<void const*>(object))->cdata;
}

// True when the class of an object is cls itself, and no subclass of it.
// Before the import of torch, THPVariableClass and ParameterClass are null,
// and no object has them.
[[nodiscard]] inline bool has_class(PyObject* object, PyObject* cls) noexcept {
    return cls != nullptr && &Py_TYPE(object)->ob_base.ob_base == cls;
}

// The read of a Python object as a tensor (read_thp_variable), in one of
// three states: the object is a tensor, the object is no tensor, or the
// isinstance of the check failed.  match is the only reader, and it takes one
// arm for each state, so a caller that leaves out a state does not compile.
// The arm of a tensor borrows the object: the caller keeps the object alive
// while the arm reads the tensor.
class ThpVariableRead {
public:
    // The result of the arm of the state of the read: on_variable with the
    // tensor, on_not_variable, or on_python_error.  In the state of an error,
    // the error of Python stays set, so the caller gives null to CPython and
    // Python raises the error.  Each arm gives the same type.
    template <class OnVariable, class OnNotVariable, class OnPythonError>
        requires std::invocable<OnVariable&, at::Tensor const&> && std::invocable<OnNotVariable&>
              && std::invocable<OnPythonError&>
              && std::same_as<std::invoke_result_t<OnVariable&, at::Tensor const&>,
                              std::invoke_result_t<OnNotVariable&>>
              && std::same_as<std::invoke_result_t<OnVariable&, at::Tensor const&>,
                              std::invoke_result_t<OnPythonError&>>
    [[nodiscard]] decltype(auto) match(OnVariable&& on_variable, OnNotVariable&& on_not_variable,
                                       OnPythonError&& on_python_error) const {
        if (kind_ == Kind::variable) return on_variable(*tensor_);
        if (kind_ == Kind::not_variable) return on_not_variable();
        return on_python_error();
    }

private:
    // The state of a read.  tensor_ is not null only in the state variable.
    enum class Kind : std::uint8_t {
        variable,
        not_variable,
        python_error,
    };

    friend ThpVariableRead read_thp_variable(PyObject* object) noexcept;

    constexpr ThpVariableRead(Kind kind, at::Tensor const* tensor) noexcept : kind_{kind}, tensor_{tensor} {}

    Kind kind_ = Kind::not_variable;
    at::Tensor const* tensor_ = nullptr;
};

// The read of object as a tensor: an object of torch.Tensor, of
// torch.nn.Parameter or of a subclass of torch.Tensor is a variable, as for
// THPVariable_Check of PyTorch, and its tensor is the one of
// THPVariable_Unpack.  Before the import of torch, no object is a tensor.
// The caller holds no error of Python, so an error after the isinstance is
// its error.  A failed isinstance, such as through a __class__ that raises,
// gives the state python_error and keeps the error set.  There
// THPVariable_Check throws python_error, which no function of a CPython
// module can let pass.  The caller reads the result with match.
[[nodiscard]] inline ThpVariableRead read_thp_variable(PyObject* object) noexcept {
    using Kind = ThpVariableRead::Kind;
    if (THPVariableClass == nullptr) return ThpVariableRead{Kind::not_variable, nullptr};
    if (has_class(object, THPVariableClass) || has_class(object, ParameterClass)
        || PyObject_IsInstance(object, THPVariableClass) == 1)
        return ThpVariableRead{Kind::variable, tensor_in(object)};
    if (PyErr_Occurred() != nullptr) return ThpVariableRead{Kind::python_error, nullptr};
    return ThpVariableRead{Kind::not_variable, nullptr};
}

// The tensor of an object whose class is torch.Tensor or torch.nn.Parameter
// itself, or null for each other object.  A subclass can hold
// __torch_function__, which Python runs in place of each function of torch
// that takes such an object.  A replay runs no Python, so it takes no object
// of a subclass.  The caller keeps the object alive while it reads the tensor.
[[nodiscard]] inline at::Tensor const* plain_tensor_of(PyObject* object) noexcept {
    return has_class(object, THPVariableClass) || has_class(object, ParameterClass) ? tensor_in(object) : nullptr;
}

// True when the class of the object is torch.nn.Parameter itself.
[[nodiscard]] inline bool is_parameter(PyObject* object) noexcept { return has_class(object, ParameterClass); }

// True when an object of torch.Tensor or of torch.nn.Parameter holds an
// attribute that Python code gave it, such as mask.is_causal = True.  The read
// makes no __dict__ for an object that has none.
[[nodiscard]] inline bool has_own_attributes(PyObject* object) noexcept {
    PyObject* const* const attributes = _PyObject_GetDictPtr(object);
    return attributes != nullptr && *attributes != nullptr && PyDict_GET_SIZE(*attributes) != 0;
}

// The tensor of an object whose class is torch.Tensor itself and that holds
// no attribute of its own, or an undefined tensor for each other object.  A
// replay wraps its result in a new object of torch.Tensor, so only such an
// object says no more than its tensor.
[[nodiscard]] inline at::Tensor exact_tensor_of(PyObject* object) noexcept {
    return has_class(object, THPVariableClass) && !has_own_attributes(object) ? *tensor_in(object) : at::Tensor{};
}

}  // namespace crucible::vessel

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
