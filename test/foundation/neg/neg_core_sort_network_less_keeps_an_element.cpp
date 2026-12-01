// The less function of sort_by_network keeps a Ref of an element in a local
// of a helper that the frame body calls.  The network moves the elements of
// the run after each compare, so the kept Ref names a place whose element
// changed.  The store twin of the sort (StoringStrictOrder of
// foundation/core/Sort.h) refuses the less function with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Sort.h>

#include <utility>

namespace {

template <class Run>
bool sort_and_keep(Run run) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    ::foundation::core::sort_by_network(std::move(run), [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left < right;
    });
    return kept.is_some();
}

}  // namespace

int main() {
    auto values = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    bool is_kept = false;
    values.with_mut([&is_kept](auto run) noexcept { is_kept = sort_and_keep(std::move(run)); });
    return is_kept ? 0 : 1;
}
