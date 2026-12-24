#!/usr/bin/env python3
"""Each storage has the generation of its data block, from the StorageImpl of the patched PyTorch.

The patched PyTorch gives each StorageImpl, and each new data block of a
StorageImpl, the next value of one counter of the process
(patches/pytorch-crucible-storage-generation.patch).  The record keeps the low
31 bits as the known generation of the storage (storage_generation.h), and
the key of a storage in a build is its data address and its generation.  The
checks:

    generation      two storages have two known generations, and a view has
                    the generation of its base
    reuse           a new storage at the address of a freed one has another
                    generation.  The test asks for blocks of one size until
                    the allocator gives an address again, which proves that
                    the check saw a reuse
    resize          a resize to a new block gives the storage a new
                    generation, and a resize that keeps the block keeps it
    lazy clone      a copy-on-write clone has a generation of its own, and
                    its first write gives it a new block and a new generation
    external block  a program in C++ gives a storage another block through
                    TensorImpl::ShareExternalPointer, and the storage takes a
                    new generation
    no session      a storage made before a session, and one made with no
                    session, have known generations
    replay          a storage that a replayed op makes has a known generation
                    of its own, and the CPU allocator of PyTorch stays the same
                    across the record and the replay

Usage:
    python test_storage_generation.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

import torch  # noqa: E402
from crucible_native import STORAGE_GENERATION_UNKNOWN_BIT, CrucibleNative, _DispatchLib  # noqa: E402
from test_thp_variable import load_module  # noqa: E402

torch.set_num_threads(1)
torch.set_num_interop_threads(1)

# The most blocks of one size that the reuse check asks for before an address
# repeats.
MAX_REUSE_TRIES = 64
# The most iterations of the add loop before its region must replay.
MAX_REPLAY_ITERATIONS = 2_000


def is_known(word: int) -> bool:
    """True for the word of a known generation."""
    return word != 0 and (word & STORAGE_GENERATION_UNKNOWN_BIT) == 0


def check_generation(lib: _DispatchLib) -> list[str]:
    """Two storages have two known generations, and a view has the generation of its base."""
    problems = []
    first = torch.empty(1000)
    second = torch.empty(1000)
    words = [lib.storage_generation(tensor) for tensor in (first, second)]
    if not all(is_known(word) for word in words) or words[0] == words[1]:
        problems.append(f"two storages have the generations {words}")
    if lib.storage_generation(first[10:]) != words[0]:
        problems.append("a view does not have the generation of its base")
    return problems


def check_reuse(lib: _DispatchLib) -> list[str]:
    """A new storage at the address of a freed one has another generation."""
    first = torch.empty(4096)
    seen = {first.data_ptr(): lib.storage_generation(first)}
    del first
    for _ in range(MAX_REUSE_TRIES):
        tensor = torch.empty(4096)
        address = tensor.data_ptr()
        word = lib.storage_generation(tensor)
        if address in seen:
            if seen[address] == word:
                return [f"a new storage at the address {address:#x} of a freed one has its generation {word:#x}"]
            return []
        seen[address] = word
        del tensor
    return [f"the allocator gave no address again in {MAX_REUSE_TRIES} blocks, so the check saw no reuse"]


def check_resize(lib: _DispatchLib) -> list[str]:
    """A resize to a new block gives a new generation, and a resize within the block keeps it."""
    problems = []
    tensor = torch.empty(16)
    word = lib.storage_generation(tensor)
    tensor.resize_(8)
    if lib.storage_generation(tensor) != word:
        problems.append("a resize within the block changed the generation")
    tensor.resize_(1 << 16)
    if lib.storage_generation(tensor) == word:
        problems.append("a resize to a new block kept the generation")
    return problems


def check_lazy_clone(lib: _DispatchLib) -> list[str]:
    """A copy-on-write clone has its own generation, and its first write gives it another one."""
    problems = []
    source = torch.ones(64)
    clone = source._lazy_clone()
    source_word = lib.storage_generation(source)
    clone_word = lib.storage_generation(clone)
    if not is_known(clone_word) or clone_word == source_word:
        problems.append(f"a lazy clone has the generation {clone_word:#x} beside its source {source_word:#x}")
    clone.add_(1)
    if lib.storage_generation(clone) == clone_word:
        problems.append("the first write of a lazy clone kept its generation")
    if lib.storage_generation(source) != source_word:
        problems.append("the write of a lazy clone changed the generation of its source")
    if not torch.equal(source, torch.ones(64)):
        problems.append("the write of a lazy clone changed its source")
    return problems


def check_external_pointer(lib: _DispatchLib) -> list[str]:
    """A block that a program in C++ gives a storage from outside gives it a new generation.

    The storage object must be the one of before.  Else PyTorch took a new storage, whose constructor gives the
    generation, and the check saw no change of the block.  A read of the generation makes a Python object that owns the
    storage too, and PyTorch then takes a new storage.  So the check reads no generation before the change.  The
    counter only rises, so a generation past the one of a later tensor comes from the change.
    """
    problems = []
    tensor = torch.ones(64)
    storage = torch._C._storage_address(tensor)
    later = lib.storage_generation(torch.empty(1))
    load_module().share_external_pointer(tensor)
    if torch._C._storage_address(tensor) != storage:
        problems.append("the tensor has a new storage, so the check saw no change of the block")
    word = lib.storage_generation(tensor)
    if not is_known(word) or word <= later:
        problems.append(f"a block from outside kept the generation of the storage: {word:#x} is not past {later:#x}")
    return problems


def check_replay(lib: _DispatchLib) -> list[str]:
    """A storage of a replayed op has a known generation of its own, and the CPU allocator stays."""
    problems = []
    before = torch.empty(16)
    if not is_known(lib.storage_generation(before)):
        problems.append("a storage made with no session has no known generation")
    with CrucibleNative() as ctx:
        if not is_known(lib.storage_generation(before)):
            problems.append("a storage made before the session has no known generation in it")
        first = torch.ones(4)
        second = torch.ones(4)
        for _ in range(MAX_REPLAY_ITERATIONS):
            torch.add(first, second)
            if ctx.is_compiled():
                break
            ctx.flush()
        if not ctx.is_compiled():
            return problems + [f"the add loop does not replay after {MAX_REPLAY_ITERATIONS} iterations"]
        made = [torch.add(first, second) for _ in range(2)]
        if not ctx.is_compiled():
            return problems + ["the add loop diverged in its replay"]
        words = [lib.storage_generation(tensor) for tensor in made]
        if not all(is_known(word) for word in words) or words[0] == words[1]:
            problems.append(f"two storages of the replay have the generations {words}")
    return problems


def main() -> int:
    """Run each check and report."""
    lib = _DispatchLib()
    problems = check_generation(lib)
    problems += check_reuse(lib)
    problems += check_resize(lib)
    problems += check_lazy_clone(lib)
    problems += check_external_pointer(lib)
    problems += check_replay(lib)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_storage_generation: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
