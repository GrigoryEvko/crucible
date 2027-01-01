// The compile-time checks of fixy/os/ReturnBudget.h.

#include <fixy/os/ReturnBudget.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>

#include <cstdint>
#include <type_traits>

namespace fixy::pages {

static_assert(ReturnBudget::kStepBytes == ::foundation::alloc::kSpanPurgeBytesPerStep,
              "the budget pays for the step that the purge of the spans takes");
static_assert(ReturnBudget::kStepBytes == ::foundation::alloc::kChunkPurgeBytesPerStep,
              "the last step of a generation returns at most as many bytes of chunks beside them");

// A new process has no credit.  A turn with no CPU time gives none, and a long time with work pays for two steps.
static_assert([] {
    constexpr ::foundation::os::Nanoseconds kLong{std::uint64_t{1} << 40};
    ReturnBudget budget{};
    bool const has_credit = budget.pays_for_a_step();
    bool const has_work = budget.look(kLong, kLong);
    bool const rests = !budget.look(kLong, kLong);
    bool const pays_first = budget.pays_for_a_step();
    budget.note_returned(ReturnBudget::kStepBytes);
    bool const pays_second = budget.pays_for_a_step();
    budget.note_flip();
    return !has_credit && has_work && rests && pays_first && pays_second && !budget.pays_for_a_step();
}());
static_assert(std::is_trivially_copyable_v<ReturnBudget>);

}  // namespace fixy::pages
