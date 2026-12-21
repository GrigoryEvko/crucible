// Tests of the memory forms of foundation/os/MemoryForms.h and of the C
// symbols of src/foundation/os/Memory.cpp, against a loop of one byte
// (memory_checks.h).
//
// The suite runs first on the C symbols memmove, memset and memcmp, through
// the doors copy, fill and order of the base, which call them for a count
// that is not constant.  Each such call binds to the hidden symbol of the
// base in this program.  The suite then runs on the forms of the level of
// this unit, which give the difference of the bytes of a compare too.  On
// x86_64 the units of x86-64, x86-64-v2, x86-64-v3 and x86-64-v4 run the
// suite on the forms of their levels (memory_units.h), the last two only on
// a host of their level or a higher one.

#include "memory_checks.h"
#include "memory_units.h"

#include <foundation/core/Algorithms.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/os/X86Level.h>

#include <compare>
#include <cstdint>

namespace {

// The C symbols, through the doors of the base.  order gives only the sign of
// memcmp.
struct SymbolDoors final {
    [[nodiscard]] static bool copy(memory_checks::Bytes to, memory_checks::SourceBytes from) noexcept {
        return ::foundation::core::copy(to, from).is_ok();
    }
    static void fill(memory_checks::Bytes to, std::uint8_t value) noexcept { ::foundation::core::fill(to, value); }
    [[nodiscard]] static int compare(memory_checks::SourceBytes left, memory_checks::SourceBytes right) noexcept {
        std::strong_ordering const order = ::foundation::core::order(left, right);
        return order < 0 ? -1 : (order > 0 ? 1 : 0);
    }
    static constexpr bool gives_difference = false;
};

}  // namespace

int main() {
    memory_checks::run_suite<SymbolDoors>();
    memory_checks::run_suite<memory_checks::LevelDoors>();
#if CRUCIBLE_TEST_HAS_LEVEL_UNITS
    ::crucible::test::run_memory_checks_of_baseline_unit();
    ::crucible::test::run_memory_checks_of_v2_unit();
    ::foundation::os::X86FeatureWords const host = ::foundation::os::read_x86_feature_words();
    ::foundation::os::X86Level const level = ::foundation::os::x86_level_of(host);
    if (level == ::foundation::os::X86Level::v3 || level == ::foundation::os::X86Level::v4) {
        ::crucible::test::run_memory_checks_of_v3_unit();
    }
    if (level == ::foundation::os::X86Level::v4) {
        ::crucible::test::run_memory_checks_of_wide_unit();
    }
#endif
    ::foundation::core::report(::foundation::core::Sink::Out, "test_os_memory: each check passed\n");
    return 0;
}
