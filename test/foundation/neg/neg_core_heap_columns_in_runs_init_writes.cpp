// An init of mint_heap_columns_in_runs moves a cursor of its caller.  The mint
// builds the columns of a run one after the other, so a second init would read
// the cursor after a whole run of the first one.  An init only reads, and
// after_run is the part of the call that writes.

#include <cstddef>

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

int main() {
    std::size_t cursor = 0;
    auto columns = ::foundation::core::mint_heap_columns_in_runs<2>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [](std::size_t /*end*/) noexcept {}, [&cursor](std::size_t /*position*/) noexcept { return cursor++; });
    return static_cast<int>(columns.size());
}
