// Negative-compile test.  This file must fail to compile.
//
// A wait on a word takes an arm that the core offers.  An arm that the core
// does not have runs an instruction that the core does not decode, so the
// wait takes an OfferedSpinArm, and only the record of the start-up hook
// makes one.  An enumerator of SpinArm alone does not convert to it.

#include <foundation/os/SpinHint.h>

int main() {
    ::foundation::core::Atomic<std::uint32_t> const word{1};
    return static_cast<int>(::foundation::os::wait_for_change(word, 1, 0, ::foundation::os::SpinArm::umwait));
}
