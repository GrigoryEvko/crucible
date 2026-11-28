// A holder takes Unkeyed as its brand, the brand of an owner with no key.  A
// holder takes only a key brand: a named class that is not Unkeyed and is no
// dispatch brand.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>

namespace core = ::foundation::core;

int main() {
    core::Keyed<core::HeapArray<int>, core::Unkeyed> const words{};
    return static_cast<int>(words.size());
}
