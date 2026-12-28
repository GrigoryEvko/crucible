// The writer of a scope replaces no element whose end can free storage.
//
// Violation: the element of the run is a HeapArray.  The body takes a View of
// the first element, replaces the element through the writer, and reads the
// View, whose storage the replacement freed.
//
// Expected diagnostic: the refused twin of set gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
using Part = ::foundation::core::HeapArray<int>;
struct RunBrand final {};

[[maybe_unused]] int replace_under_a_view(::foundation::core::ViewMut<Part, RunBrand>&& run, Part fresh) noexcept {
    return ::foundation::core::mint_branded_scope(std::move(run), [&fresh](auto& writer) noexcept {
        auto const place = writer.view().index(0).expect("the run holds one element or more");
        ::foundation::core::View<int const> const old = writer.view().at(place).view();
        writer.set(place, std::move(fresh));
        int sum = 0;
        for (int const& number : old)
            sum += number;
        return sum;
    });
}
}  // namespace

int main() { return 0; }
