// sort_stably of foundation/core/Sort.h takes only a total order of floats.
// The less function < puts a NaN in no order, and a NaN of outside data then
// breaks the sort, so the deleted twin refuses it with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Run, class Room>
bool sort_with_less(Run run, Room room) noexcept {
    auto const less = [](float const& left, float const& right) noexcept { return left < right; };
    return ::foundation::core::sort_stably(std::move(run), std::move(room), less).is_ok();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    auto values = core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                        core::HeapCount<float>::constant<4>(), 1.0f);
    auto scratch = core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                         core::HeapCount<float>::constant<4>(), 0.0f);
    bool is_sorted = false;
    values = core::with_mut(std::move(values), [&](auto run) noexcept {
        scratch = core::with_mut(std::move(scratch), [&](auto room) noexcept {
            is_sorted = sort_with_less(std::move(run), std::move(room));
        });
    });
    return is_sorted ? 0 : 1;
}
