// Negative-compile test. This file must fail to compile.
//
// build gives a Ref of its source as the dependent.  The source is a parameter
// by value, so it ends with the call, and the pair would keep a Ref of an ended
// object.  This is a fact of the flow, and the kind escaped-borrow of the
// quarantine plugin refuses it.
//
// Expected diagnostic: the function gives back a borrow of its parameter.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>
#include <foundation/core/Ref.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

struct SameRow final {
    int operator()(int const& row) const noexcept { return row; }
};
using Source = ::foundation::core::ValueSource<int, SameRow>;

// The Ref of a source, as the build gives it.
inline auto ref_of(Source const& source CRUCIBLE_LIFETIMEBOUND) noexcept {
    return ::foundation::core::erase_brand(::foundation::core::to(source));
}
void ref_of(Source const&&) = delete("a Ref of a temporary source dangles");
using Kept = ::foundation::core::Option<decltype(ref_of(::std::declval<Source const&>()))>;

inline void fill(::foundation::core::Paired<Rows, Kept>& pair, Rows rows, Rows const& plan) noexcept {
    pair.replace(std::move(rows), plan.view(), SameRow{},
                 [](Window, Source source) noexcept -> Kept { return ::foundation::core::some(ref_of(source)); });
}

int main() {}
