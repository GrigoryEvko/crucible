// A Built comes only from the build of its table.  A Built made from a number
// does not compile, so no read reaches a record that no build built.

#include <foundation/alloc/RecordTable.h>

#include <cstdint>

namespace {

struct Sample final {
    std::uint64_t value = 0;
};

struct SampleTag final {};

}  // namespace

int main() {
    ::foundation::alloc::Built<Sample, SampleTag> const forged{std::uint32_t{3}};
    return static_cast<int>(forged.index().raw());
}
