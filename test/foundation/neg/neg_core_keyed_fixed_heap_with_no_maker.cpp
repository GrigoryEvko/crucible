// A keyed holder of a FixedHeapArray with no initializer.  The array has no
// default value: its storage comes from the allocation door, and the
// capability must show at the call.  So the holder has no default constructor,
// and it builds its array only from the maker of the array.

#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

}  // namespace

int main() {
    core::Keyed<core::FixedHeapArray<int, 4>, WordsBrand> words{};
    return words.read(core::index<0>());
}
