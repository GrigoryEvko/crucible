// A Ref with the brand of static storage names an object that nothing ends.  The View below
// has the class of that brand as its element, so it names the elements of a local and no
// object of the process.  The rule view-escape reads the brand only at the position of the
// owner, so it refuses the return.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

namespace fc = ::foundation::core;

namespace {

[[nodiscard]] fc::View<fc::StaticStorageBrand const> give_brands() noexcept {
    fc::FixedArray<fc::StaticStorageBrand, 2> const local{};
    return local.view();
}

}  // namespace

int main() { return give_brands().size() == 2 ? 0 : 1; }
