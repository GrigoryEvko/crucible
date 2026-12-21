// The address of the const HeapArray::get with a target type does not choose the brand of
// the Ref.  get takes the array as its explicit object parameter, so its
// address is a pointer to a function of the array and the position.  The
// brand of the return type is in a context that deduction does not read, so
// the brand parameter keeps its default, the fresh brand.  A target type with
// a different brand then matches no function.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {

struct Held final {};

}  // namespace

int main() {
    namespace core = ::foundation::core;
    auto const values =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 1);
    using Pick = core::Option<core::Ref<int const, Held>> (*)(core::HeapArray<int> const&, std::size_t) noexcept;
    auto result = static_cast<Pick>(&core::HeapArray<int>::get)(values, 0);
    static_cast<void>(result);
    return 0;
}
