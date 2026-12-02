#include <crucible/cntp/CongestionControl.h>

// kernel_cc_name checks a literal with the rule of from() at compile time.  A
// kernel name has no uppercase letter, so "Cubic" stops the build at the
// call, and no expect of the run time holds the name.

int main() {
    namespace cntp = crucible::cntp;

    cntp::KernelCcName const name = cntp::kernel_cc_name("Cubic");
    return static_cast<int>(name.view().size());
}
