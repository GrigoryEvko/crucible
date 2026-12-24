// An element of a parallel view is no loan of the scope.  parallel() gives the
// brand of the scope to a run of any owner, and here the owner is a local array of
// an inner function, which ends before the scope.  So a Ref of the element has the
// brand BrandedElement of the scope, and a function that takes a loan of the scope
// refuses it (foundation/core/Branded.h).

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Ref.h>

namespace {

template <class Brand>
int read_loan_of_scope(::foundation::core::BrandedIndex<Brand>,
                       ::foundation::core::Ref<int const, Brand> loan) noexcept {
    return *loan;
}

}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    return ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept {
        auto const read_a_local = [view]() noexcept {
            ::foundation::core::FixedArray<int, 4> const local{41, 42, 43, 44};
            auto const beside = view.parallel(local.view()).expect("the two counts are equal");
            int total = 0;
            for (auto const [index, element] : beside.enumerate()) {
                total += read_loan_of_scope(index, element);
            }
            return total;
        };
        return read_a_local();
    });
}
