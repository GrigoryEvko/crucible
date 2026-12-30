#pragma once

// A fork of a test whose child ends its copy of an object of the caller.
//
//   CopyFork const forked = CopyFork::here();
//   if (forked.is_child()) {
//       static_cast<void>(std::move(half).shut_down_and_close());
//       return CopyFork::end_child<void>();
//   }
//   CRUCIBLE_TEST_ASSERT(test, forked.has_child_ended_well());
//
// The door fixy::process::spawn_child takes the body of the child as a closure.  A closure that moves an object of the
// caller out makes each later use of it in the parent an error, and no closure captures a linear object by reference.  Here
// the child moves the object in a branch that ends with the process, so the parent keeps the whole object.

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-fork-of-a-copy]: the child of a raw fork ends its own copy of an object in a branch of the test, and no closure holds the object")
#include <sys/wait.h>
#include <unistd.h>

namespace crucible::test {

class CopyFork final {
public:
    // Forks the process.  A refused fork gives a value whose child did not end well.
    [[nodiscard]] static CopyFork here() noexcept { return CopyFork{::fork()}; }

    // True in the child.
    [[nodiscard]] bool is_child() const noexcept { return child_ == 0; }

    // Ends the child with no end of its other objects.  Given is the return type of the caller, so the branch of the child
    // returns the call, and each reader of the code sees that the branch does not go on.
    template <class Given>
    [[noreturn]] static Given end_child() noexcept {
        ::_exit(0);
    }

    // Waits for the child in the parent.  True when the child reached end_child().
    [[nodiscard]] bool has_child_ended_well() const noexcept {
        int status = -1;
        return child_ > 0 && ::waitpid(child_, &status, 0) == child_ && status == 0;
    }

private:
    explicit CopyFork(::pid_t child) noexcept : child_{child} {}

    ::pid_t child_ = -1;
};

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
