// The memory forms of foundation/core/MemoryForms.h against a loop of one byte,
// for drawn inputs to 64 KiB.
//
// The harness of the forms (test/foundation/memory_harness.h) checks each
// size to 4 KiB at each alignment.  Each property here draws a call past that
// set: a size of each magnitude to 64 KiB, two offsets of up to two pages, a
// stream threshold, and the position of a byte that differs.  The checks of
// the harness read each byte of the target and of its guards, and this
// program runs under AddressSanitizer, which refuses an access of a guard.  A
// check that fails ends the process with the call, and the seed of the run
// gives the same call again.

#include "../../foundation/memory_harness.h"
#include "property_main.h"
#include "random_input.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::fuzz::prop::Draw;
using memory_harness::DrawnCall;
using memory_harness::MemoryPhase;

// A size to the longest drawn one: each magnitude as frequent as the others.
[[nodiscard]] std::size_t draw_size(Draw& draw) noexcept {
    return ::fixy::min(std::size_t{draw.magnitude<std::uint32_t>()}, memory_harness::kLongestDrawn);
}

// An offset to the farthest drawn one.
[[nodiscard]] std::size_t draw_offset(Draw& draw) noexcept {
    return draw.integer<std::size_t>(0, memory_harness::kFarthestDrawn);
}

// The property of one phase: each drawn call gives the bytes of the loop.
void run_drawn_calls(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan, ::fixy::TextView name,
                     MemoryPhase phase) {
    crucible::fuzz::prop::holds_on_each(
        test, plan, name, crucible::fuzz::prop::RunCount{4000},
        [phase](Draw& draw) noexcept {
            return DrawnCall{.phase = phase,
                             .value = draw.integer<std::uint8_t>(0, ::fixy::max_of<std::uint8_t>),
                             .size = draw_size(draw),
                             .first_offset = draw_offset(draw),
                             .second_offset = draw_offset(draw),
                             .stream = draw_size(draw),
                             .position = draw_size(draw)};
        },
        [](DrawnCall const& call) noexcept {
            memory_harness::check_drawn_call<memory_harness::LevelForms>(call);
            memory_harness::check_drawn_call<memory_harness::SymbolForms>(call);
            return true;
        });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    run_drawn_calls(test, plan, "a copy of two ranges apart", MemoryPhase::copy);
    run_drawn_calls(test, plan, "a move of two ranges of one block", MemoryPhase::move);
    run_drawn_calls(test, plan, "a fill", MemoryPhase::fill);
    run_drawn_calls(test, plan, "a compare", MemoryPhase::compare);
    return 0;
}
