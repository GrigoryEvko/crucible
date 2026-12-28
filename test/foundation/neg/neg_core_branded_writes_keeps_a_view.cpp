// The body of a scope over a ViewMut captures by reference an Option of a View,
// which the caller reads after the scope.  The body could keep a View of the
// written run there, beside a later writer of the run.  The mint refuses a body
// that can store a borrow outside the scope (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h).

#include <foundation/core/Branded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>,
                                                  ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    return storage.with_mut([](auto run) noexcept -> int {
        ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
        return ::foundation::core::mint_branded_scope(std::move(run), [&kept](auto& writer) noexcept {
            return static_cast<int>(writer.size()) + (kept.is_some() ? 1 : 0);
        });
    });
}
