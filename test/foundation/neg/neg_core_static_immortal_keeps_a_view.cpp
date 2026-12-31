// An Immortal keeps its object in raw words, so no member of the holder shows the type of
// the object.  The object below keeps a View, and a function fills the View with the
// elements of a local.  A read after the call reads a dead frame.  The rule view-escape
// reads the first type argument of the holder, so it refuses the static object.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

namespace fc = ::foundation::core;

namespace {

struct Keeper final {
    fc::Option<fc::View<int const>> kept{};
};

constinit fc::Immortal<Keeper> kept_keeper{};

void keep_local() noexcept {
    fc::FixedArray<int, 2> const local{41, 42};
    fc::ref_of_static<^^kept_keeper>()->kept.fill(local.view());
}

}  // namespace

int main() {
    static_cast<void>(kept_keeper.fill());
    keep_local();
    return kept_keeper.get()->kept.is_some() ? 0 : 1;
}
