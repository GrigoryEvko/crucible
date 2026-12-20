// The vDSO door plants a clock only with the key that the test door of
// fixy/os/ClockPlant.h makes, so a call of the plant with no key does not
// compile.

#include <foundation/os/Vdso.h>

[[maybe_unused]] static void plant() {
    [[maybe_unused]] auto const before = ::foundation::os::plant_vdso_clock(::foundation::core::none);
}

int main() { return 0; }
