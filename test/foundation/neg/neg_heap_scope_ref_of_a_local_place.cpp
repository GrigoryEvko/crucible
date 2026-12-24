// The place of a heap scope copies, so an inner call can hold a copy of it in a
// local.  The class of the place states the brand of the outer scope, but the
// local ends with the inner call.  So a Ref of the local does not have the brand
// of the outer scope, and a reader that asks for a loan of that scope refuses it
// (ScopedObjectBrand of foundation/core/Ref.h).

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

template <class Brand>
int read_loan_of_scope(::foundation::heap::HeapScope<Brand> const& /*scope*/,
                       ::foundation::core::Ref<::foundation::heap::HeapPlace<Brand>, Brand> /*loan*/) noexcept {
    return 0;
}

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::heap::mint_heap_scope(alloc, [&alloc](auto& outer) noexcept -> int {
        return ::foundation::heap::mint_heap_scope(alloc, [&outer](auto& /*inner*/) noexcept -> int {
            auto copy_of_place = outer.place();
            return read_loan_of_scope(outer, ::foundation::core::to(copy_of_place));
        });
    });
}
