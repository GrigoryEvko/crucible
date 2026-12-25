// The start step of the cache of released spans of the process
// (foundation/alloc/SpanCache.h): the fill of its holder before main, at the
// start step span_cache of foundation/StartOrder.h.

#include <foundation/alloc/SpanCache.h>

#include <foundation/os/Fork.h>

namespace foundation::alloc::detail {

// The fill of the holder of the process, and the fork hooks of the cache, so
// each fork runs them.  The step comes after the reads of the host and
// before the pad of the heap of a test, the one step that allocates.  The
// holder is one object of the process (CRUCIBLE_PROCESS_WIDE), so the hook
// of a library that the process loads later finds it filled, and it fills
// nothing.  The loader runs the hooks of a loaded library under its own lock,
// so two hooks never fill at one time.
//
// The prepare takes the lock of the cache, and the parent hook and the child
// hook give it back.  So of two threads that fork at one time, the second one
// waits in its prepare until the first fork is over in the parent.
// foundation/os/Fork.h tells why no two such locks can stop both forks (two
// forks at one time).  A table of fork hooks with no free row ends the process
// with its reason, and a C library that refuses the handlers is a broken host.
//
// The header declares the function with its attribute, and a call of the
// cache names it, so each link that calls the cache takes this file from
// libfoundation.a, and the step runs in that link.
void fill_process_spans_at_start_() noexcept {
    if (process_span_holder_.is_filled()) return;
    static_cast<void>(process_span_holder_.fill(SpanCacheLimits{}));
    os::register_fork_hooks(os::ForkHooks{
                                .prepare = &hold_spans_for_fork_,
                                .parent = &give_spans_after_fork_,
                                .child = &give_spans_after_fork_,
                            })
        .expect("the C library registers the fork handlers");
}

}  // namespace foundation::alloc::detail
