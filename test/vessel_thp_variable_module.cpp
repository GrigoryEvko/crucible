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
//
// One more entry is for test_watched_globals.py.  Python code cannot change a
// dict while an error is set, and a program in C can:
//
//   set_item_with_error(dict, key, value, error) -> None
//       Sets error as the error of the thread, puts value at key into the dict,
//       and raises the error that the thread then holds.  None means that a
//       watcher of the dict lost the error.
//
// The last entry is for test_storage_generation.py, because no function of Python
// gives a storage a block through this door of PyTorch:
//
//   share_external_pointer(tensor) -> None
//       Gives the storage of the tensor a new block of the same size through
//       TensorImpl::ShareExternalPointer.  Another tensor must not share the
//       storage: else PyTorch gives the tensor a new storage.

#include <Python.h>

#include "../vessel/torch/thp_variable.h"

#include <torch/csrc/autograd/python_variable.h>

#include <c10/core/CPUAllocator.h>

#include <foundation/Quarantine.h>

#include <array>
#include <cstddef>
#include <type_traits>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[thp-variable-check]: the check module gives CPython the answers of the copies and of PyTorch, and changes a dict while an error is set")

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

PyObject* set_item_with_error(PyObject* /*module*/, PyObject* args) {
    PyObject* dict = nullptr;
    PyObject* key = nullptr;
    PyObject* value = nullptr;
    PyObject* error = nullptr;
    if (PyArg_ParseTuple(args, "O!OOO", &PyDict_Type, &dict, &key, &value, &error) == 0) return nullptr;
    PyErr_SetRaisedException(Py_NewRef(error));
    static_cast<void>(PyDict_SetItem(dict, key, value));
    return PyErr_Occurred() == nullptr ? Py_NewRef(Py_None) : nullptr;
}

// The size 0 tells PyTorch to take the size of the elements.  Null raises the error of the read.  For an object that is
// no tensor no error is set, so the interpreter raises a SystemError.
PyObject* share_external_pointer(PyObject* /*module*/, PyObject* object) {
    const bool has_new_block = crucible::vessel::read_thp_variable(object).match(
        [](at::Tensor const& tensor) {
            tensor.unsafeGetTensorImpl()->ShareExternalPointer(c10::GetCPUAllocator()->allocate(tensor.nbytes()),
                                                               tensor.dtype(), 0);
            return true;
        },
        [] noexcept { return false; }, [] noexcept { return false; });
    return has_new_block ? Py_NewRef(Py_None) : nullptr;
}

std::array<PyMethodDef, 6> methods{{
    {"is_tensor_by_copy", is_tensor_by_copy, METH_O, "The answer of read_thp_variable, or its error."},
    {"is_tensor_by_pytorch", is_tensor_by_pytorch, METH_O, "The answer of THPVariable_Check, or its error."},
    {"has_same_tensor", has_same_tensor, METH_O, "True when the two unpacks read the same tensor."},
    {"set_item_with_error", set_item_with_error, METH_VARARGS, "Change a dict while an error is set, and raise it."},
    {"share_external_pointer", share_external_pointer, METH_O, "Give the storage of a tensor a block from outside."},
    {nullptr, nullptr, 0, nullptr},
}};

PyModuleDef module_def{
    PyModuleDef_HEAD_INIT,
    "_crucible_thp_variable_check",
    "The answers of the copies of thp_variable.h and of PyTorch, and two steps that no Python code can make.",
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
