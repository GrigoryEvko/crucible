// Runs one phase of the differential harness of the memory forms
// (memory_harness.h) on the forms of foundation/core/MemoryForms.h at the level
// of this program, or on the C symbols of src/foundation/os/Memory.cpp.
//
//   test_os_memory_LEVEL PHASE FORMS SCOPE
//
//   PHASE   copy, move, fill, compare, fence or doors
//   FORMS   level, the forms of the level of the program, or symbols, the C
//           symbols memcpy, memmove, memset and memcmp, which run the forms of
//           the level of the build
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

// One word of an argument and the value that it names.
template <typename Value>
struct NamedValue final {
    TextView word{};
    Value value{};
};

constexpr ::foundation::core::FixedArray<NamedValue<MemoryPhase>, 6> kPhases{
    NamedValue<MemoryPhase>{"copy", MemoryPhase::copy},   NamedValue<MemoryPhase>{"move", MemoryPhase::move},
    NamedValue<MemoryPhase>{"fill", MemoryPhase::fill},   NamedValue<MemoryPhase>{"compare", MemoryPhase::compare},
    NamedValue<MemoryPhase>{"fence", MemoryPhase::fence}, NamedValue<MemoryPhase>{"doors", MemoryPhase::doors}};
constexpr ::foundation::core::FixedArray<NamedValue<bool>, 2> kUsesSymbols{NamedValue<bool>{"level", false},
                                                                           NamedValue<bool>{"symbols", true}};
constexpr ::foundation::core::FixedArray<NamedValue<MemoryScope>, 2> kScopes{
    NamedValue<MemoryScope>{"split", MemoryScope::split}, NamedValue<MemoryScope>{"whole", MemoryScope::whole}};

// The value of the word of an argument, or the end of the process for an
// argument that is missing or that the list does not hold.
template <typename Value, std::size_t Count>
[[nodiscard]] Value value_of(std::size_t argument,
                             ::foundation::core::FixedArray<NamedValue<Value>, Count> const& known) {
    for (::foundation::core::CText const word : ::fixy::os::args().get(argument)) {
        for (NamedValue<Value> const& entry : known) {
            if (word.view() == entry.word) return entry.value;
        }
        ::foundation::core::fatal("test_os_memory: the argument {} is \"{}\" and no word of its list", argument,
                                  word.view());
    }
    ::foundation::core::fatal("test_os_memory: the argument {} is missing", argument);
}

}  // namespace

int main() {
    MemoryPhase const phase = value_of(1, kPhases);
    bool const uses_symbols = value_of(2, kUsesSymbols);
    MemoryScope const scope = value_of(3, kScopes);
    std::uint64_t const checks = uses_symbols ? memory_harness::run_phase<memory_harness::SymbolForms>(phase, scope)
                                              : memory_harness::run_phase<memory_harness::LevelForms>(phase, scope);
    ::foundation::core::report(::foundation::core::Sink::Out, "test_os_memory: {} checks of the {} passed\n", checks,
                               uses_symbols ? TextView{"C symbols"} : TextView{"forms of the level"});
    return checks == 0 ? 1 : 0;
}
