// A body of the read door with_view of a SharedRead keeps the View of the
// elements in an object of the caller, and gives the View as its result.
// Each refused body binds one twin of the door: the result twin refuses this
// body with its reason, as it refuses a linear body whose result holds a
// borrow.

#include <fixy/SharedRegion.h>
#include <foundation/core/Choice.h>

#include <cstddef>

namespace {
struct Cache final {};
struct ReadBrand final {};

[[maybe_unused]] std::size_t read(::fixy::SharedRead<int, Cache, ReadBrand> const& shared) noexcept {
    ::foundation::core::View<int const> kept{};
    auto given = shared.with_view([&kept](::foundation::core::View<int const> run) noexcept {
        kept = run;
        return run;
    });
    return given.size() + kept.size();
}
}  // namespace

int main() { return 0; }
