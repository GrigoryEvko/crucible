// The compile-time checks of foundation/StartOrder.h.

#include <foundation/StartOrder.h>

#include <foundation/reflect/EnumName.h>

namespace foundation::detail::start_order_checks {

// The first step comes after the priorities that GCC keeps, 0 to 100.
static_assert(start_priority_of(StartStep::kernel_floor) > 100);

// Each step has a priority of its own, in the order of the enumerators: each
// priority is above the priority of the step before it.  The count of the
// enumerators names each step, so a new step that this chain does not name
// stops the build.
static_assert(start_priority_of(StartStep::kernel_floor) < start_priority_of(StartStep::auxiliary_vector)
              && start_priority_of(StartStep::auxiliary_vector) < start_priority_of(StartStep::vdso_functions)
              && start_priority_of(StartStep::vdso_functions) < start_priority_of(StartStep::process_cpu_count)
              && start_priority_of(StartStep::process_cpu_count) < start_priority_of(StartStep::process_arguments)
              && start_priority_of(StartStep::process_arguments) < start_priority_of(StartStep::fork_handlers)
              && start_priority_of(StartStep::fork_handlers) < start_priority_of(StartStep::thread_exit_key)
              && start_priority_of(StartStep::thread_exit_key) < start_priority_of(StartStep::vector_moves)
              && start_priority_of(StartStep::vector_moves) < start_priority_of(StartStep::spin_arms)
              && start_priority_of(StartStep::spin_arms) < start_priority_of(StartStep::span_cache)
              && start_priority_of(StartStep::span_cache) < start_priority_of(StartStep::wait_facts)
              && start_priority_of(StartStep::wait_facts) < start_priority_of(StartStep::memory_facts)
              && start_priority_of(StartStep::memory_facts) < start_priority_of(StartStep::unshared_handles)
              && start_priority_of(StartStep::unshared_handles) < start_priority_of(StartStep::memory_helper)
              && start_priority_of(StartStep::memory_helper) < start_priority_of(StartStep::registration_tables)
              && start_priority_of(StartStep::registration_tables) < start_priority_of(StartStep::heap_pad));
static_assert(::foundation::reflect::enum_count<StartStep> == 16);

// The stated dependencies: the vDSO comes after the auxiliary vector, the
// arms of the spin hint after the auxiliary vector, the facts of the waits
// after the vDSO, the fill of the cache of released spans, the unshared
// handles, the memory helper and the registration tables, which add fork
// hooks, after the registration of the handlers of a fork, the memory helper
// after the thread key of its hook, and the pad of the heap of a test
// after each step of the base, the arguments of the process and the facts of
// the memory symbols among them.
static_assert(start_priority_of(StartStep::vdso_functions) > start_priority_of(StartStep::auxiliary_vector));
static_assert(start_priority_of(StartStep::wait_facts) > start_priority_of(StartStep::vdso_functions));
static_assert(start_priority_of(StartStep::spin_arms) > start_priority_of(StartStep::auxiliary_vector));
static_assert(start_priority_of(StartStep::span_cache) > start_priority_of(StartStep::fork_handlers));
static_assert(start_priority_of(StartStep::unshared_handles) > start_priority_of(StartStep::fork_handlers));
static_assert(start_priority_of(StartStep::memory_helper) > start_priority_of(StartStep::fork_handlers)
              && start_priority_of(StartStep::memory_helper) > start_priority_of(StartStep::thread_exit_key));
static_assert(start_priority_of(StartStep::registration_tables) > start_priority_of(StartStep::fork_handlers));
static_assert(start_priority_of(StartStep::heap_pad) > start_priority_of(StartStep::wait_facts)
              && start_priority_of(StartStep::heap_pad) > start_priority_of(StartStep::span_cache)
              && start_priority_of(StartStep::heap_pad) > start_priority_of(StartStep::memory_facts)
              && start_priority_of(StartStep::heap_pad) > start_priority_of(StartStep::process_arguments));

}  // namespace foundation::detail::start_order_checks
