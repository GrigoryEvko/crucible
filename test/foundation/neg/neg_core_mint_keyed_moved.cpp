// A minted holder moves into a second local.  The mint gives its holder as a
// prvalue, so the first local is the object that the call builds.  A holder
// does not move after that: a second holder of the storage would be a second
// name for an open frame.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <utility>

namespace core = ::foundation::core;

int main() {
    auto first = core::mint_keyed(core::fixed_array_owner<int, 4>);
    auto second = std::move(first);
    return second.read(core::index<0>());
}
