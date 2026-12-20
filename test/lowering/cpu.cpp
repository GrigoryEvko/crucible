// The lowering probe of the CPU query of the base: the vector extensions that
// the host runs (foundation/os/X86Level.h).  The door reads CPUID and XCR0
// with its own instructions, so no object of a level reads __cpu_model of the
// support library, as __builtin_cpu_supports does
// (test/lowering/check_lowering.py).  On aarch64 the door declares nothing,
// and the unit is empty.

#include <foundation/os/X86Level.h>

#if defined(__x86_64__)

namespace lowering {

bool runs_avx2() noexcept;
bool runs_avx512() noexcept;

}  // namespace lowering

bool lowering::runs_avx2() noexcept {
    return ::foundation::os::runs_x86_vector_extension(::foundation::os::read_x86_feature_words(),
                                                       ::foundation::os::X86VectorExtension::avx2);
}

bool lowering::runs_avx512() noexcept {
    return ::foundation::os::runs_x86_vector_extension(::foundation::os::read_x86_feature_words(),
                                                       ::foundation::os::X86VectorExtension::avx512f);
}

#endif
