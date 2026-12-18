// Negative-compile test. This file must fail to compile.
//
// The end of a box releases its pages with no call of a destructor.  An
// object with a destructor would end with no run of it, so the mint refuses
// such an object.
//
// Expected diagnostic: the constraints of PageObject are not satisfied.

#include <foundation/alloc/PageOwners.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct EndsWithAReport {
    std::uint64_t count = 0;
    ~EndsWithAReport() { count = 1; }
};

}  // namespace

int main() {
    auto box = ::foundation::alloc::mint_page_box<EndsWithAReport>(::foundation::effects::testing::test().alloc,
                                                                   ::foundation::os::ReserveAlignment::page,
                                                                   []() noexcept { return EndsWithAReport{}; });
    static_cast<void>(box);
    return 0;
}
