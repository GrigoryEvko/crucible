// A function gives a View of a local list to an object of its caller, and a
// SegmentList inside that object keeps the View.  The local list ends with the
// frame, so a later read of the object reads freed storage.  The rule
// view-escape refuses the call.

#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/core/SegmentList.h>
#include <foundation/effects/Effect.h>

namespace {

namespace fc = ::foundation::core;

class Registry {
public:
    void keep(::foundation::effects::Alloc alloc, fc::View<int const> view) noexcept { views_.append(alloc, view); }

private:
    fc::SegmentList<fc::View<int const>> views_{};
};

void fill(::foundation::effects::Alloc alloc, Registry& registry) noexcept {
    fc::FixedList<int, 4> const list{};
    registry.keep(alloc, list.view());
}

}  // namespace

int main() {
    Registry registry{};
    fill(::foundation::effects::testing::test().alloc, registry);
    return 0;
}
