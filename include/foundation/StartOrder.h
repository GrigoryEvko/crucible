#pragma once

// The order of the start steps of the process: each function of the base
// and the product that runs before main, with its priority in the
// constructor attribute of GCC.
//
//   StartStep                 one start step, whose value is its priority
//   start_priority_of(step)   the priority of step, for the attribute
//                             [[gnu::constructor(priority)]]
//
// The C library runs the start functions of a lower priority first, and
// each of them before each constructor with no priority.  GCC keeps the
// priorities 0 to 100 for the implementation, so the first step is 101.
// Each step has a priority of its own, so no two steps run in the order of
// the link.  The check file of this header states that the priorities are
// distinct and in the order of the enumerators.  GCC drops the priority of
// the attribute on a later declaration of a function, so each start function
// takes the attribute on its first declaration.  The test
// start_order_sections (test/start_order/check_start_order.py) reads the
// archives of the base and the archive of the product core, and it refuses a
// start function that sits in no section of its step.
//
// The steps, in their order:
//   kernel_floor           foundation/os: the start-up check of the kernel
//                          floor (KernelFloor.h), so each later raw call runs
//                          on a kernel that the check admitted, and after it
//                          the start-up check of the null page (NullPage.h)
//   auxiliary_vector       foundation/os: the read of the auxiliary vector
//                          (Auxiliary.h)
//   vdso_functions         foundation/os: the addresses of the functions of
//                          the vDSO (Vdso.h), after the auxiliary vector,
//                          whose entry vdso_image it reads
//   process_cpu_count      fixy/os: the count of the CPUs of the process
//                          (Topology.h)
//   process_arguments      fixy/os: the arguments of the process and their
//                          run of reserved arguments (Args.h)
//   fork_handlers          foundation/os: the registration of the handlers of a
//                          fork with the C library (Fork.h), before each step
//                          that adds hooks to the fork door
//   thread_exit_key        foundation/os: the thread key of the hooks of the end
//                          of a thread (ThreadExit.h), early, so its index is
//                          low
//   vector_moves          foundation/os: the record of the wide moves of
//                          the core (WideAtomic.h)
//   spin_arms              foundation/os: the arms of the spin hint
//                          (SpinHint.h), after the auxiliary vector, whose
//                          entry hardware_caps2 it reads
//   span_cache             foundation/alloc: the fill of the cache of the
//                          released spans of the process (SpanCache.h)
//   wait_facts             fixy/os: the facts of the waits of the host
//                          (SpinBudget.h), after the vDSO, whose clock it
//                          reads
//   memory_facts           foundation/os: the facts of the memory symbols
//                          (Memory.cpp): the count from which a copy stores
//                          past the caches.  Each copy of a step before it
//                          stores through the caches, which gives the same
//                          bytes
//   unshared_handles       fixy/os: the fork hook that closes the numbers of the
//                          unshared handles in each child (UnsharedHandle.h),
//                          after the handlers of a fork
//   memory_helper          fixy/os: the arm of the memory helper of the process,
//                          with its fork hook and its hook of the end of the
//                          first thread (MemoryHelper.h), after the handlers of a
//                          fork and the thread key
//   registration_tables    crucible: the fork hooks that hold the registration
//                          tables of the process over a fork
//                          (RegistrationSeal.h), after the handlers of a fork
//   heap_pad               fixy/check: the pad of the heap of a test
//                          (Digest.h), after each step of the base, so the
//                          reserved argument of the pad is read

namespace foundation {

// A start step of the process, whose value is its priority (the steps).
enum class StartStep : int {
    kernel_floor = 101,
    auxiliary_vector = 102,
    vdso_functions = 103,
    process_cpu_count = 104,
    process_arguments = 105,
    fork_handlers = 106,
    thread_exit_key = 107,
    vector_moves = 108,
    spin_arms = 109,
    span_cache = 110,
    wait_facts = 111,
    memory_facts = 112,
    unshared_handles = 113,
    memory_helper = 114,
    registration_tables = 115,
    heap_pad = 116,
};

// The priority of step in the constructor attribute of GCC.
[[nodiscard]] consteval int start_priority_of(StartStep step) noexcept { return static_cast<int>(step); }

}  // namespace foundation
