// The scope over a ViewMut takes no run whose elements can keep a borrow of a
// local of the body.
//
// Violation: the element of the run holds a View.  The body gives a View of its
// own array to a helper, and the helper writes it into each element through the
// writer.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
struct RunBrand final {};

void note_each(auto& writer, ::foundation::core::View<int const> note) noexcept {
    for (auto const index : writer.indices())
        writer.set(index, Holder{note});
}

[[maybe_unused]] int store_in_a_scope(::foundation::core::ViewMut<Holder, RunBrand>&& run) noexcept {
    return ::foundation::core::mint_branded_scope(std::move(run), [](auto& writer) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        note_each(writer, local.view());
        return 0;
    });
}
}  // namespace

int main() { return 0; }
