// The compile-time checks of foundation/core/WindowStack.h.

#include <foundation/core/WindowStack.h>

#include <cstddef>

namespace foundation::core {

namespace detail::window_stack_checks {

// A loan holds the Ref of its stack and the start of its window.  The end of
// the window is the state of an oracle: a build with the test oracles holds it,
// and each other build holds no byte of it, so a Release loan has the size of
// a loan with no oracle.
static_assert(sizeof(WindowLoan<int, 8>)
              == sizeof(void*) + sizeof(std::size_t) + (::foundation::has_test_oracles ? sizeof(std::size_t) : 0));

}  // namespace detail::window_stack_checks

}  // namespace foundation::core
