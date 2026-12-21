// The check module of the copies of vessel/torch/thp_variable.h, for the
// vessel test test_thp_variable.py.  The unit includes the header of PyTorch
// beside the copies, so its build stops when the layout of ThpVariableLayout
// differs from THPVariable of the pinned PyTorch.  The entries of the module
// give the answers of the copies and of PyTorch, and the test compares them:
//
//   is_tensor_by_copy(object) -> bool
//       The answer of read_thp_variable, or the error of Python of a read of
//       the kind python_error.
//   is_tensor_by_pytorch(object) -> bool
//       The answer of THPVariable_Check, or the error of Python for which it
//       throws python_error.
//   has_same_tensor(object) -> bool
//       True when read_thp_variable and THPVariable_Unpack give the same
//       tensor of a tensor object.

#include <Python.h>

#include "../vessel/torch/thp_variable.h"

#include <torch/csrc/autograd/python_variable.h>

#include <foundation/Quarantine.h>

#include <array>
#include <cstddef>
#include <type_traits>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[thp-variable-check]: the check module gives CPython the answers of the copies and of PyTorch")

static_assert(std::is_standard_layout_v<THPVariable> && std::is_standard_layout_v<crucible::vessel::ThpVariableLayout>,
              "THPVariable of PyTorch has a layout that offsetof cannot read: compare the copy by hand");
static_assert(sizeof(crucible::vessel::ThpVariableLayout) == sizeof(THPVariable),
              "THPVariable of PyTorch has a different size: update ThpVariableLayout of thp_variable.h");
static_assert(alignof(crucible::vessel::ThpVariableLayout) == alignof(THPVariable),
              "THPVariable of PyTorch has a different alignment: update ThpVariableLayout of thp_variable.h");
static_assert(offsetof(crucible::vessel::ThpVariableLayout, cdata) == offsetof(THPVariable, cdata),
              "the tensor of THPVariable of PyTorch moved: update ThpVariableLayout of thp_variable.h");
static_assert(offsetof(crucible::vessel::ThpVariableLayout, backward_hooks) == offsetof(THPVariable, backward_hooks),
              "the hooks of THPVariable of PyTorch moved: update ThpVariableLayout of thp_variable.h");
static_assert(offsetof(crucible::vessel::ThpVariableLayout, post_accumulate_grad_hooks)
                  == offsetof(THPVariable, post_accumulate_grad_hooks),
              "the hooks of THPVariable of PyTorch moved: update ThpVariableLayout of thp_variable.h");

namespace {

PyObject* is_tensor_by_copy(PyObject* /*module*/, PyObject* object) {
    return crucible::vessel::read_thp_variable(object).match(
        [](at::Tensor const& /*tensor*/) noexcept { return PyBool_FromLong(1); },
        [] noexcept { return PyBool_FromLong(0); }, [] noexcept -> PyObject* { return nullptr; });
}

// python_error leaves the error of Python in place, so null raises it.
PyObject* is_tensor_by_pytorch(PyObject* /*module*/, PyObject* object) {
    try {
        return PyBool_FromLong(THPVariable_Check(object));
    } catch (python_error const& /*error*/) {
        return nullptr;
    }
}

// An object that is no tensor gives a TypeError.
PyObject* has_same_tensor(PyObject* /*module*/, PyObject* object) {
    return crucible::vessel::read_thp_variable(object).match(
        [object](at::Tensor const& tensor) noexcept { return PyBool_FromLong(&tensor == &THPVariable_Unpack(object)); },
        [] noexcept -> PyObject* {
            PyErr_SetString(PyExc_TypeError, "has_same_tensor takes a tensor");
            return nullptr;
        },
        [] noexcept -> PyObject* { return nullptr; });
}

std::array<PyMethodDef, 4> methods{{
    {"is_tensor_by_copy", is_tensor_by_copy, METH_O, "The answer of read_thp_variable, or its error."},
    {"is_tensor_by_pytorch", is_tensor_by_pytorch, METH_O, "The answer of THPVariable_Check, or its error."},
    {"has_same_tensor", has_same_tensor, METH_O, "True when the two unpacks read the same tensor."},
    {nullptr, nullptr, 0, nullptr},
}};

PyModuleDef module_def{
    PyModuleDef_HEAD_INIT,
    "_crucible_thp_variable_check",
    "The answers of the copies of thp_variable.h and of PyTorch.",
    0,
    methods.data(),
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

}  // namespace

PyMODINIT_FUNC PyInit__crucible_thp_variable_check();

PyMODINIT_FUNC PyInit__crucible_thp_variable_check() { return PyModule_Create(&module_def); }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
