#!/usr/bin/env python3
"""The read of thp_variable.h gives the answers, the tensors and the errors of the functions of PyTorch.

The replay module reads the Python object of a tensor through
read_thp_variable of thp_variable.h, which copies the layout of THPVariable
and the inline functions THPVariable_Check and THPVariable_Unpack of
torch/csrc/autograd/python_variable.h.  The copies follow the pinned PyTorch.
The check module _crucible_thp_variable_check of
test/vessel_thp_variable_module.cpp includes the header of PyTorch beside the
copies, so its build checks the layout.  This test loads the module from the
folder test of the build that CRUCIBLE_BUILD_DIR names.  The checks:

    answer      the read and PyTorch give True for tensors, views, parameters
                and objects of a subclass of torch.Tensor, and False for
                objects that are no tensor
    tensor      for each tensor object, the read and PyTorch give the tensor at
                the same address
    raise       for an object whose __class__ raises, the read and PyTorch
                raise the same type of error with the same text
    prepare     the prepare of the replay module raises a TypeError for an
                argument that is no tensor, and the error of the __class__ for
                an argument whose __class__ raises

Usage:
    CRUCIBLE_BUILD_DIR=build-vessel python test_thp_variable.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import importlib.util
import os
import sys
import sysconfig
from pathlib import Path
from types import ModuleType
from typing import Any

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402

from crucible_native import _DispatchLib  # noqa: E402

# The root of the repository, for a CRUCIBLE_BUILD_DIR that is relative.
REPOSITORY_ROOT = Path(__file__).resolve().parent.parent.parent
# The build that the test reads when CRUCIBLE_BUILD_DIR names none.
DEFAULT_BUILD = "build-vessel"
# The name of the check module.
MODULE_NAME = "_crucible_thp_variable_check"
# The text of the error of RaisingClass.
RAISED_TEXT = "the __class__ of this object raises"
# The text of the TypeError of a prepare for an argument that is no tensor.
NOT_TENSOR_TEXT = "each item of the tensors of a prepare is a tensor"


class RaisingClass:
    """An object whose __class__ raises, so an isinstance with a class fails."""

    @property
    def __class__(self) -> type:  # type: ignore[override]
        """Raise the error of the checks raise and prepare."""
        raise RuntimeError(RAISED_TEXT)


class SubclassTensor(torch.Tensor):
    """A subclass of torch.Tensor, which only the isinstance of the check accepts."""


def load_module() -> ModuleType:
    """Load the check module from the folder test of the build.

    Raises:
        FileNotFoundError: If the build has no check module
    """
    named = Path(os.environ.get("CRUCIBLE_BUILD_DIR", DEFAULT_BUILD))
    build = named if named.is_absolute() else REPOSITORY_ROOT / named
    path = build / "test" / (MODULE_NAME + sysconfig.get_config_var("EXT_SUFFIX"))
    if not path.is_file():
        raise FileNotFoundError(f"the check module {path} does not exist: build the target crucible_vessel_tests "
                                f"of the build {build}")
    spec = importlib.util.spec_from_file_location(MODULE_NAME, path)
    if spec is None or spec.loader is None:
        raise FileNotFoundError(f"the file {path} is no extension module")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def tensor_objects() -> list[tuple[str, object]]:
    """Return the named objects that each check of a tensor accepts."""
    base = torch.arange(6.0)
    return [
        ("a tensor", torch.ones(2, 3)),
        ("an empty tensor", torch.empty(0)),
        ("a view", base[1:4]),
        ("a tensor that requires grad", torch.ones(3, requires_grad=True)),
        ("a parameter", torch.nn.Parameter(torch.zeros(2))),
        ("an object of a subclass", torch.ones(2).as_subclass(SubclassTensor)),
    ]


def other_objects() -> list[tuple[str, object]]:
    """Return the named objects that each check of a tensor refuses."""
    return [
        ("an int", 3),
        ("None", None),
        ("a text", "tensor"),
        ("a list of a tensor", [torch.ones(1)]),
        ("the class torch.Tensor", torch.Tensor),
        ("a storage", torch.ones(2).untyped_storage()),
    ]


def check_answers(module: ModuleType) -> list[str]:
    """Run the checks answer and tensor.  Linear in the objects."""
    problems = []
    for name, value in tensor_objects():
        by_copy = module.is_tensor_by_copy(value)
        by_pytorch = module.is_tensor_by_pytorch(value)
        if by_copy is not True or by_pytorch is not True:
            problems.append(f"answer: {name} gives {by_copy} from the read and {by_pytorch} from PyTorch, not True "
                            f"from both")
        elif not module.has_same_tensor(value):
            problems.append(f"tensor: the read and PyTorch give the tensors of {name} at different addresses")
    for name, value in other_objects():
        by_copy = module.is_tensor_by_copy(value)
        by_pytorch = module.is_tensor_by_pytorch(value)
        if by_copy is not False or by_pytorch is not False:
            problems.append(f"answer: {name} gives {by_copy} from the read and {by_pytorch} from PyTorch, not False "
                            f"from both")
    return problems


def error_of(call: Any, value: object) -> BaseException | None:
    """Return the error that call raises for value, or None when it gives a value."""
    try:
        call(value)
    except Exception as error:
        return error
    return None


def check_raise(module: ModuleType) -> list[str]:
    """Run the check raise on one object whose __class__ raises."""
    value = RaisingClass()
    by_pytorch = error_of(module.is_tensor_by_pytorch, value)
    by_copy = error_of(module.is_tensor_by_copy, value)
    if by_pytorch is None or RAISED_TEXT not in str(by_pytorch):
        return [f"raise: PyTorch gives {by_pytorch!r} for an object whose __class__ raises, not the error of the "
                f"__class__, so the check reads no failed isinstance"]
    if by_copy is None or type(by_copy) is not type(by_pytorch) or str(by_copy) != str(by_pytorch):
        return [f"raise: the read gives {by_copy!r} for an object whose __class__ raises, where PyTorch raises "
                f"{by_pytorch!r}"]
    return []


def check_prepare(replay: Any) -> list[str]:
    """Run the check prepare: the read of the tensors of a prepare, before the prepare reads any Vigil."""
    problems = []
    empty = ()
    cases = (("an int", 3, TypeError, NOT_TENSOR_TEXT),
             ("an object whose __class__ raises", RaisingClass(), RuntimeError, RAISED_TEXT))
    for name, value, expected, text in cases:
        error = error_of(lambda item: replay.prepare(0, (empty,) * 8, (item,), empty, empty, (None,), False), value)
        if type(error) is not expected or text not in str(error):
            problems.append(f"prepare: a bound argument of {name} gives {error!r}, not {expected.__name__} with "
                            f"the text {text!r}")
    return problems


def main() -> int:
    """Run each check and report."""
    module = load_module()
    replay = _DispatchLib().replay_module()
    problems = check_answers(module) + check_raise(module) + check_prepare(replay)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_thp_variable: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
