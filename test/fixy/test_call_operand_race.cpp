// Two threads that race on a struct which a call takes or returns by value.
//
// A struct that a call takes by value is read by the call itself, and no
// assignment of the source holds that read.  The write of a struct that a
// call returns is of the same kind.  The patched GCC gives both a check of
// ThreadSanitizer.  In the first run, one thread writes a pair and one thread
// passes it by value.  In the second run, one thread reads the pair and one
// thread writes it with the result of a call.  No order stands between the
// threads of a run, so ThreadSanitizer must report a data race for each run,
// with a read in pass_argument and a write in store_result.
//
// Each run has a pair of its own, and its two accesses run in turn
// (racing_turns.h gives the reasons).
//
// Each body holds the address of the pair as an integer, which a body beside
// the caller can hold, and the accesses run in an opt-out region of the class
// PROBE.  test/fixy/CMakeLists.txt registers the program only in a build with
// ThreadSanitizer, and the test passes only on the text of both reports.

#include <foundation/Quarantine.h>
#include <foundation/core/Report.h>

#include <cstdint>

#include "racing_turns.h"

namespace {

// A struct of two words, which a call takes and returns in registers.
struct Pair {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The two calls through functions that the optimizer cannot read, so each
// struct stays an operand of its call.
[[gnu::noipa]] void take(Pair /*pair*/) noexcept {}
[[gnu::noipa, nodiscard]] Pair give() noexcept { return Pair{.first = 3, .second = 4}; }

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[call-operand-race]: two raw accesses of one struct with no order test the check of a call operand under ThreadSanitizer")

namespace {

[[gnu::noipa]] void pass_argument(Pair const* from) noexcept { take(*from); }
[[gnu::noipa]] void store_result(Pair* to) noexcept { *to = give(); }
[[gnu::noipa]] void write_pair(Pair* to) noexcept { *to = Pair{.first = 1, .second = 2}; }
[[gnu::noipa]] std::uint64_t read_word(Pair const* from) noexcept { return from->second; }

// Runs earlier and later on pair in two threads.
template <class Earlier, class Later>
void race(Pair& pair, Earlier earlier, Later later) {
    std::uintptr_t const place = __builtin_bit_cast(std::uintptr_t, &pair);
    racing_turns::run_in_turn([place, earlier]() noexcept { earlier(__builtin_bit_cast(Pair*, place)); },
                              [place, later]() noexcept { later(__builtin_bit_cast(Pair*, place)); });
}

}  // namespace

int main() {
    Pair argument{};
    Pair result{};
    race(
        argument, [](Pair* shared) noexcept { write_pair(shared); },
        [](Pair* shared) noexcept { pass_argument(shared); });
    race(
        result, [](Pair* shared) noexcept { static_cast<void>(read_word(shared)); },
        [](Pair* shared) noexcept { store_result(shared); });
    ::foundation::core::report(::foundation::core::Sink::Out, "the two runs end\n");
    return 0;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
