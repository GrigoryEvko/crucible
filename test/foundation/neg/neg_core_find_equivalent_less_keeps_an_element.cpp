// The less function of find_equivalent keeps a Ref of the value that the
// search compares in a variable that it captures by reference.  The value
// can be a temporary of the call, which ends with the full expression.  The
// store twin of the search (StoringStrictOrder of foundation/core/Sort.h)
// refuses the less function with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Sort.h>

#include <cstddef>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    ::foundation::core::Option<std::size_t> const position =
        ::foundation::core::find_equivalent(values.view(), 2, [&kept](int const& left, int const& right) noexcept {
            kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(right)));
            return left < right;
        });
    return position.is_some() ? 0 : 1;
}
