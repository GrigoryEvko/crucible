#!/usr/bin/env python3
"""The heap of Crucible gives the memory of the CPU tensors of PyTorch, except with the switch off (tensor_memory.h).

Each case runs in a child of its own, because the first session of a process decides for the whole process.  A block of
the heap of more than 2 MiB starts at a whole count of 64 KiB (foundation/alloc/LargeBlocks.h).  The C library maps
each block of more than 1 MiB on its own here, and such a block starts 64 bytes after the start of a page.  So a case
tells the two apart by the address.

    preset      with no variable, and with a value that is not 0, a tensor comes from the heap
    off         with the value 0, each tensor keeps the memory of PyTorch
    outlives    a tensor of before the session, one of the session and one of after it keep their values, and each one
                ends after the session.  A tensor of after the session comes from the heap too
    first       the first session decides: a later session with another value changes nothing, and the first such session
                writes one line about it
    together    two threads open the first session of the process at one time.  One of them can be refused, because the
                other one holds its Vigil.  Each session that opens gives tensors of the heap, and none writes a line
    other       an allocator that got a higher priority before the first session stays, and the session writes one line.
                One that comes after the first session changes nothing, so a buffer of oneDNN still ends in the heap
    exit       a process ends with live tensors in its globals and in an open session, and its exit code is 0
    threads     a tensor ends on another thread than the one that made it, also after that thread ended
    fork        a data loader with two worker processes gives the values of its data set, inside of a session and after
                it, and a forked child makes and ends tensors
    resize      a storage of before the session and one of the heap grow with resize_ and keep their values, and each
                one stays with its own allocator
    empty       a tensor of no element has the null address, and it can grow
    refused     a tensor that no host can hold, and one past a limit of the address space, raise the error of PyTorch
                with its text, and the program goes on
    limit       PyTorch gives each tensor that the heap refuses, so the tensors get more than the window of the heap under
                a limit of the address space
    profiler   the memory view of the profiler shows the bytes of each take and of each end, as with the switch off
    onednn      oneDNN frees each buffer through the allocator that PyTorch has at that time.  A buffer of before the
                session still goes back to the allocator that made it
    values      a training step with convolutions of oneDNN gives the same bits with the switch on and off

Usage:
    python test_tensor_memory.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import sys

from child_runner import judge_children, problems_of_child, run_children, words_of_code

PRELUDE = """
import ctypes
import gc
import os
import sys
import tempfile
import threading
sys.path.insert(0, sys.argv[1])
import torch
torch.set_num_threads(1)
torch.set_num_interop_threads(1)
from crucible_native import CrucibleNative

LARGE = 3 << 20
# Each case starts with the switch off.
os.environ["CRUCIBLE_TENSOR_MEMORY"] = "0"
# M_MMAP_THRESHOLD of malloc.h.  A set threshold does not move, so the C library keeps no freed block of this size.
assert ctypes.CDLL(None).mallopt(-3, 1 << 20) == 1

def turn_on():
    os.environ["CRUCIBLE_TENSOR_MEMORY"] = "1"

def is_of_the_heap(tensor):
    # The tensor holds more than 1 MiB.
    return tensor.data_ptr() % (64 << 10) == 0

def make_large(value):
    return torch.full((LARGE,), value, dtype=torch.uint8)

def holds(tensor, value):
    return bool((tensor == value).all())

def count_reports_of(body):
    # Calls the body, and counts the lines about the switch that it writes to the standard error.
    with tempfile.TemporaryFile() as file:
        kept = os.dup(2)
        os.dup2(file.fileno(), 2)
        try:
            body()
        finally:
            os.dup2(kept, 2)
            os.close(kept)
        file.seek(0)
        return file.read().decode().count("CRUCIBLE_TENSOR_MEMORY")

def open_and_count_reports():
    def open_one():
        with CrucibleNative():
            pass
    return count_reports_of(open_one)
"""

PRESET = PRELUDE + """
del os.environ["CRUCIBLE_TENSOR_MEMORY"]
assert open_and_count_reports() == 0 and is_of_the_heap(make_large(1))
os.environ["CRUCIBLE_TENSOR_MEMORY"] = "yes"
assert open_and_count_reports() == 0 and is_of_the_heap(make_large(1))
print("a process with no variable has the switch on")
"""

OFF = PRELUDE + """
with CrucibleNative():
    assert not is_of_the_heap(make_large(1))
assert not is_of_the_heap(make_large(1))
print("each tensor keeps the memory of PyTorch")
"""

OUTLIVES = PRELUDE + """
turn_on()
before = make_large(1)
small_before = torch.arange(100)
with CrucibleNative():
    inside = make_large(2)
    small_inside = [torch.full((count,), count) for count in range(1, 200)]
after = make_large(3)
assert not is_of_the_heap(before) and is_of_the_heap(inside) and is_of_the_heap(after)
gc.collect()
assert holds(before, 1) and holds(inside, 2) and holds(after, 3) and torch.equal(small_before, torch.arange(100))
assert all(holds(tensor, tensor.numel()) for tensor in small_inside)
del before, inside, small_before, small_inside
gc.collect()
again = [make_large(value) for value in range(20)]
assert all(is_of_the_heap(tensor) and holds(tensor, value) for value, tensor in enumerate(again))
print("each tensor keeps its values and ends")
"""

FIRST = PRELUDE + """
turn_on()
assert open_and_count_reports() == 0
os.environ["CRUCIBLE_TENSOR_MEMORY"] = "0"
assert [open_and_count_reports() for _ in range(2)] == [1, 0]
with CrucibleNative():
    assert is_of_the_heap(make_large(1))
print("a later session changes nothing and tells it")
"""

FIRST_OFF = PRELUDE + """
assert open_and_count_reports() == 0
turn_on()
assert [open_and_count_reports() for _ in range(2)] == [1, 0]
with CrucibleNative():
    assert not is_of_the_heap(make_large(1))
print("a later session changes nothing and tells it")
"""

TOGETHER = PRELUDE + """
from crucible_native import CrucibleWrongThreadError
turn_on()
seen = []
start = threading.Barrier(2)

def open_one():
    start.wait()
    try:
        with CrucibleNative():
            seen.append(is_of_the_heap(make_large(1)))
    except CrucibleWrongThreadError:
        seen.append(None)

def open_two():
    threads = [threading.Thread(target=open_one) for _ in range(2)]
    for thread in threads: thread.start()
    for thread in threads: thread.join()

assert count_reports_of(open_two) == 0
assert len(seen) == 2 and True in seen and False not in seen, seen
assert open_and_count_reports() == 0 and is_of_the_heap(make_large(1))
print("each session of the two has the heap")
"""

# The call of PyTorch that sets the allocator of phones gives it the priority 100, and the end of it keeps the priority.
OTHER_BEFORE = PRELUDE + """
torch._C._set_default_mobile_cpu_allocator()
turn_on()
assert open_and_count_reports() == 1
assert not is_of_the_heap(make_large(1))
torch._C._unset_default_mobile_cpu_allocator()
assert open_and_count_reports() == 0 and not is_of_the_heap(make_large(1))
print("the allocator of a higher priority stays, and the session tells it")
"""

OTHER_AFTER = PRELUDE + """
turn_on()
with CrucibleNative():
    # A slot and a large block.
    buffers = [torch.full((count,), 2.0).to_mkldnn() for count in (1000, 5 << 20)]
torch._C._set_default_mobile_cpu_allocator()
buffers.clear()
gc.collect()
assert is_of_the_heap(make_large(1)) and open_and_count_reports() == 0
torch._C._unset_default_mobile_cpu_allocator()
assert is_of_the_heap(make_large(1))
print("the heap stays, and each buffer goes back to it")
"""

EXIT = PRELUDE + """
import atexit
turn_on()
session = CrucibleNative()
session.__enter__()
kept = [make_large(1), torch.ones(7), torch.nn.Linear(300, 300)]
torch.kept_by_a_module = kept
atexit.register(lambda: print("the end sees the value", int(kept[0][-1]), flush=True))
print("the process ends with live tensors", flush=True)
"""

THREADS = PRELUDE + """
turn_on()
with CrucibleNative():
    # The first large block of a process reserves the range of these blocks.  A thread that takes one during that step gets a
    # span, which starts 64 bytes later.  So this block comes before the threads.
    assert is_of_the_heap(make_large(0))
    made = []
    def make(start):
        made.append([torch.full((count,), count + start) for count in range(1, 400)] + [make_large(start)])
    threads = [threading.Thread(target=make, args=(start,)) for start in range(4)]
    for thread in threads: thread.start()
    for thread in threads: thread.join()
    # The main thread ends the tensors of threads that ended.
    for tensors in made:
        large = tensors.pop()
        assert is_of_the_heap(large)
        start = int(large[0])
        assert all(holds(tensor, tensor.numel() + start) for tensor in tensors)
    del large, tensors
    made.clear()
    # Another thread ends the tensors of the main thread.
    handed = [torch.full((count,), count) for count in range(1, 400)] + [make_large(5)]
    ending = threading.Thread(target=handed.clear)
    ending.start()
    ending.join()
    assert not handed
gc.collect()
assert holds(make_large(6), 6)
print("each tensor ends on another thread")
"""

FORK = PRELUDE + """
turn_on()
from torch.utils.data import DataLoader, TensorDataset
rows = torch.arange(64 * 5000, dtype=torch.float32).reshape(64, 5000)

def check_loader():
    loader = DataLoader(TensorDataset(rows), batch_size=8, num_workers=2, multiprocessing_context="fork")
    batches = [batch * 1.0 for (batch,) in loader]
    assert torch.equal(torch.cat(batches), rows)

def check_child():
    inherited = make_large(4)
    child = os.fork()
    if child == 0:
        made = [make_large(value) for value in range(10)]
        is_whole = holds(inherited, 4) and all(holds(tensor, value) for value, tensor in enumerate(made))
        del made, inherited
        os._exit(0 if is_whole else 3)
    assert os.waitpid(child, 0)[1] == 0
    assert holds(inherited, 4)

with CrucibleNative():
    held = make_large(1)
    assert is_of_the_heap(held)
    check_loader()
    check_child()
check_loader()
check_child()
print("each worker and each child gives its values")
"""

RESIZE = PRELUDE + """
turn_on()
old = torch.arange(1000, dtype=torch.uint8)
old_large = make_large(1)
with CrucibleNative():
    new = torch.arange(1000, dtype=torch.uint8)
    for tensor in (old, new):
        tensor.resize_(2 * LARGE)
        assert torch.equal(tensor[:1000], torch.arange(1000, dtype=torch.uint8))
        tensor[1000:] = 9
    old_large.resize_(2 * LARGE)
assert is_of_the_heap(new) and not is_of_the_heap(old) and not is_of_the_heap(old_large)
assert holds(new[1000:], 9) and holds(old[1000:], 9) and holds(old_large[:LARGE], 1)
new.untyped_storage().resize_(10)
new.untyped_storage().resize_(LARGE)
assert torch.equal(new[:10], torch.arange(10, dtype=torch.uint8))
print("each storage keeps its values and its allocator")
"""

EMPTY = PRELUDE + """
turn_on()
with CrucibleNative():
    empty = torch.empty(0)
    assert empty.data_ptr() == 0 and torch.empty(3, 0, 5).sum() == 0
    empty.resize_(LARGE)
    assert is_of_the_heap(empty)
    empty.untyped_storage().resize_(0)
    assert empty.untyped_storage().data_ptr() == 0
print("a tensor of no element has no block")
"""

REFUSED = PRELUDE + """
import resource
turn_on()
TEXT = "DefaultCPUAllocator: can't allocate memory: you tried to allocate"

def is_refused(count):
    try:
        torch.empty(count, dtype=torch.uint8)
    except RuntimeError as error:
        return f"{TEXT} {count} bytes" in str(error)
    return False

with CrucibleNative():
    assert is_refused(1 << 50)
    # The heap reserves its address space at the first tensor of each kind, so the limit comes after them.
    first = make_large(6)
    pages = int(open("/proc/self/statm").read().split()[0])
    hard = resource.getrlimit(resource.RLIMIT_AS)[1]
    resource.setrlimit(resource.RLIMIT_AS, (pages * resource.getpagesize() + (256 << 20), hard))
    assert is_refused(2 << 30) and is_refused((1 << 40) + 1)
    assert holds(make_large(7), 7) and holds(first, 6)
print("each refusal raises the error of PyTorch")
"""

# The window of the heap takes at most half of the address space that is free at its start (foundation/alloc/Root.h).  With
# 6 GiB for the session and the heap, that is its smallest size of 1 GiB.  The tensors get three quarters of it, and the
# rest stays for Crucible itself (foundation/alloc/AmbientBlock.h).  So the heap refuses a tensor after 768 MiB, where
# the C library still has room.  The case writes six of the tensors, and it counts the ones that lie outside of the window.
LIMIT = PRELUDE + """
import resource
turn_on()
pages = int(open("/proc/self/statm").read().split()[0])
room = pages * resource.getpagesize() + (6 << 30)
resource.setrlimit(resource.RLIMIT_AS, (room, resource.getrlimit(resource.RLIMIT_AS)[1]))
with CrucibleNative():
    held = [torch.empty(1 << 20, dtype=torch.uint8) for _ in range(1536)]
    far = [tensor for tensor in held if abs(tensor.data_ptr() - held[0].data_ptr()) >= 1 << 30]
    assert len(far) >= 512, "the heap refused no tensor"
    ends = held[:3] + held[-3:]
    for value, tensor in enumerate(ends):
        tensor.fill_(value)
    assert len({tensor.data_ptr() for tensor in held}) == len(held)
    assert all(holds(tensor, value) for value, tensor in enumerate(ends))
    del ends, far, tensor
    held.clear()
    assert holds(torch.full((1 << 20,), 3, dtype=torch.uint8), 3)
print("each tensor that the heap refuses comes from PyTorch")
"""

PROFILER = PRELUDE + """
from torch.profiler import ProfilerActivity, profile
def sums():
    with profile(activities=[ProfilerActivity.CPU], profile_memory=True) as seen:
        kept = torch.empty(LARGE, dtype=torch.uint8)
        ended = torch.empty(1000, dtype=torch.uint8)
        del ended
        kept = None
    changes = [event.cpu_memory_usage for event in seen.events()]
    return sum(change for change in changes if change > 0), sum(change for change in changes if change < 0)
off = sums()
turn_on()
with CrucibleNative():
    pass
assert is_of_the_heap(torch.empty(LARGE, dtype=torch.uint8))
on = sums()
assert on == off and on[0] >= LARGE + 1000, (on, off)
print("the profiler shows the same bytes")
"""

ONEDNN = PRELUDE + """
turn_on()
def make_buffers():
    # Some sizes of a slot, and some of a large block.
    return [torch.full((count,), 2.0).to_mkldnn() for count in (3, 1000, 100000, 700000, 1 << 20, 5 << 20)]

def holds_each(buffers):
    return all(holds(buffer.to_dense(), 2.0) for buffer in buffers)

before = make_buffers()
with CrucibleNative():
    inside = make_buffers()
    assert holds_each(before)
    before.clear()
    kept = make_buffers()
assert holds_each(inside) and holds_each(kept)
inside.clear()
kept.clear()
assert holds_each(make_buffers())
print("each buffer goes back to its own allocator")
"""

VALUES = PRELUDE + """
import hashlib
if {is_on}:
    turn_on()
with CrucibleNative():
    torch.manual_seed(5)
    model = torch.nn.Sequential(torch.nn.Conv2d(3, 16, 3), torch.nn.BatchNorm2d(16), torch.nn.ReLU(),
                                torch.nn.Conv2d(16, 8, 3, stride=2), torch.nn.Flatten(), torch.nn.Linear(8 * 14 * 14, 10))
    assert is_of_the_heap(make_large(1)) == {is_on}
    adam = torch.optim.Adam(model.parameters())
    for step in range(6):
        loss = model(torch.randn(4, 3, 32, 32)).square().mean()
        loss.backward()
        adam.step()
        adam.zero_grad()
digest = hashlib.sha256()
for value in model.state_dict().values():
    digest.update(value.numpy().tobytes())
print("the digest is", digest.hexdigest())
"""

CASES = (
    ("preset", PRESET, ("a process with no variable has the switch on",)),
    ("off", OFF, ("each tensor keeps the memory of PyTorch",)),
    ("outlives", OUTLIVES, ("each tensor keeps its values and ends",)),
    ("first", FIRST, ("a later session changes nothing and tells it",)),
    ("first off", FIRST_OFF, ("a later session changes nothing and tells it",)),
    ("together", TOGETHER, ("each session of the two has the heap",)),
    ("other before", OTHER_BEFORE, ("the allocator of a higher priority stays, and the session tells it",)),
    ("other after", OTHER_AFTER, ("the heap stays, and each buffer goes back to it",)),
    ("exit", EXIT, ("the process ends with live tensors", "the end sees the value 1")),
    ("threads", THREADS, ("each tensor ends on another thread",)),
    ("fork", FORK, ("each worker and each child gives its values",)),
    ("resize", RESIZE, ("each storage keeps its values and its allocator",)),
    ("empty", EMPTY, ("a tensor of no element has no block",)),
    ("refused", REFUSED, ("each refusal raises the error of PyTorch",)),
    ("limit", LIMIT, ("each tensor that the heap refuses comes from PyTorch",)),
    ("profiler", PROFILER, ("the profiler shows the same bytes",)),
    ("onednn", ONEDNN, ("each buffer goes back to its own allocator",)),
)


def problems_of_the_values() -> list[str]:
    """Run the training step with the switch on and off, and give the problems of the two children."""
    children = run_children(words_of_code(VALUES.replace("{is_on}", word)) for word in ("True", "False"))
    problems = [line for name, child in zip(("values on", "values off"), children, strict=True)
                for line in problems_of_child(name, child, ("the digest is",))]
    if not problems and len({child.stdout for child in children if child is not None}) != 1:
        problems.append(f"values: the two runs give other bits: {[child and child.stdout for child in children]}")
    return problems


def main() -> int:
    """Run each case, print each problem, and give the exit code of the test."""
    problems = problems_of_the_values()
    for line in problems:
        print(f"  FAIL: {line}")
    return judge_children("test_tensor_memory", CASES) or int(bool(problems))


if __name__ == "__main__":
    sys.exit(main())
