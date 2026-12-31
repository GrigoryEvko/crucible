// A static object keeps a borrow only when the borrow names an object of static storage.
// The View below has the class of that brand as its element, so it can name the elements of
// a local.  The rule view-escape reads the brand only after the target of a borrow, so it
// refuses the static object.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

namespace fc = ::foundation::core;

namespace {

constinit fc::Option<fc::View<fc::StaticStorageBrand const>> kept_brands{};

void keep_local() noexcept {
    fc::FixedArray<fc::StaticStorageBrand, 2> const local{};
    kept_brands.fill(local.view());
}

}  // namespace

int main() {
    keep_local();
    return kept_brands.is_some() ? 0 : 1;
}
