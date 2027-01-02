// Runs one phase of the differential harness of the memory forms
// (memory_harness.h) on the forms of foundation/core/MemoryForms.h at the level
// of this program, on the typed entries of foundation/core/MemoryRuns.h, or on
// the C symbols of src/foundation/os/Memory.cpp.
//
//   test_os_memory_LEVEL PHASE FORMS SCOPE
//
//   PHASE   copy, move, fill, compare, places, fence or doors.  places runs the
//           compares at each distance of the two ranges in a line
//   FORMS   level, the forms of the level of the program.  apart, its copies
//           of two ranges apart, its fills past the caches and its forms of a
//           constant count, with the phases copy, fill, fence and doors.
//           entries, the typed entries, and symbols, the C symbols memcpy,
//           memmove, memset and memcmp, which both run the forms of the level
//           of the build
//   SCOPE   split, the scope of each run of the suite, or whole, the scope of
//           the nightly
//
// On x86_64 the build compiles this file one time for each of x86-64,
// x86-64-v2, x86-64-v3 and x86-64-v4 (test/foundation/CMakeLists.txt), because
// the forms are in the inline namespace of each target.  The test launcher
// skips a program whose level the host does not have.

#include "memory_harness.h"

#include <fixy/os/Args.h>
#include <foundation/core/Array.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::foundation::core::TextView;
using ::memory_harness::MemoryPhase;
using ::memory_harness::MemoryScope;

// The forms that a run checks.
enum class FormsUnderTest : std::uint8_t {
    level,
    apart,
    entries,
    symbols,
};

// One word of an argument and the value that it names.
template <typename Value>
struct NamedValue final {
    TextView word{};
    Value value{};
};

constexpr ::foundation::core::FixedArray<NamedValue<MemoryPhase>, 8> kPhases{
    NamedValue<MemoryPhase>{"copy", MemoryPhase::copy},     NamedValue<MemoryPhase>{"move", MemoryPhase::move},
    NamedValue<MemoryPhase>{"fill", MemoryPhase::fill},     NamedValue<MemoryPhase>{"compare", MemoryPhase::compare},
    NamedValue<MemoryPhase>{"places", MemoryPhase::places}, NamedValue<MemoryPhase>{"searches", MemoryPhase::searches},
    NamedValue<MemoryPhase>{"fence", MemoryPhase::fence},   NamedValue<MemoryPhase>{"doors", MemoryPhase::doors}};
constexpr ::foundation::core::FixedArray<NamedValue<FormsUnderTest>, 4> kForms{
    NamedValue<FormsUnderTest>{"level", FormsUnderTest::level},
    NamedValue<FormsUnderTest>{"apart", FormsUnderTest::apart},
    NamedValue<FormsUnderTest>{"entries", FormsUnderTest::entries},
    NamedValue<FormsUnderTest>{"symbols", FormsUnderTest::symbols}};
constexpr ::foundation::core::FixedArray<NamedValue<MemoryScope>, 2> kScopes{
    NamedValue<MemoryScope>{"split", MemoryScope::split}, NamedValue<MemoryScope>{"whole", MemoryScope::whole}};

// The entry of the word of an argument, or the end of the process for an
// argument that is missing or that the list does not hold.
template <typename Value, std::size_t Count>
[[nodiscard]] NamedValue<Value> entry_of(std::size_t argument,
                                         ::foundation::core::FixedArray<NamedValue<Value>, Count> const& known) {
    for (::foundation::core::CText const word : ::fixy::os::args().get(argument)) {
        for (NamedValue<Value> const& entry : known) {
            if (word.view() == entry.word) return entry;
        }
        ::foundation::core::fatal("test_os_memory: the argument {} is \"{}\" and no word of its list", argument,
                                  word.view());
    }
    ::foundation::core::fatal("test_os_memory: the argument {} is missing", argument);
}

[[nodiscard]] std::uint64_t run_forms(FormsUnderTest forms, MemoryPhase phase, MemoryScope scope) {
    switch (forms) {
        case FormsUnderTest::level:
            return memory_harness::run_phase<memory_harness::LevelForms>(phase, scope);
        case FormsUnderTest::apart:
            return memory_harness::run_apart_phase(phase, scope);
        case FormsUnderTest::entries:
            return memory_harness::run_phase<memory_harness::EntryForms>(phase, scope);
        case FormsUnderTest::symbols:
            return memory_harness::run_phase<memory_harness::SymbolForms>(phase, scope);
        default:
            ::foundation::core::fatal("test_os_memory: the forms are no value of FormsUnderTest");
    }
}

}  // namespace

int main() {
    MemoryPhase const phase = entry_of(1, kPhases).value;
    NamedValue<FormsUnderTest> const forms = entry_of(2, kForms);
    MemoryScope const scope = entry_of(3, kScopes).value;
    std::uint64_t const checks = run_forms(forms.value, phase, scope);
    ::foundation::core::report(::foundation::core::Sink::Out, "test_os_memory: {} checks of the forms \"{}\" passed\n",
                               checks, forms.word);
    return checks == 0 ? 1 : 0;
}
