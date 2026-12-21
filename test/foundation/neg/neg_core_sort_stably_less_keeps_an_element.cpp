// The less function of sort_stably keeps a Ref of an element in a local of a
// helper that the frame bodies call.  A merge of the sort compares copies in
// the scratch, so the kept Ref names a place that a later pass writes.  The
// store twin of the sort (StoringStrictOrder of foundation/core/Sort.h)
// refuses the less function with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Run, class Room>
bool sort_and_keep(Run run, Room room) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_less = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left < right;
    };
    bool const is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(room), keeping_less).is_ok();
    return is_sorted && kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    auto values =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 1);
    auto scratch =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 0);
    bool is_kept = false;
    values = core::with_mut(std::move(values), [&](auto run) noexcept {
        scratch = core::with_mut(std::move(scratch),
                                 [&](auto room) noexcept { is_kept = sort_and_keep(std::move(run), std::move(room)); });
    });
    return is_kept ? 0 : 1;
}
