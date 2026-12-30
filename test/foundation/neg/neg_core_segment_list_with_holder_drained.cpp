// drain gives each element away and ends the list.  A list with the word WithHolder
// ends only with its holder.

#include <foundation/core/SegmentList.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::SegmentList<int, core::WithHolder> part{};
};

int main() {
    Holder holder{};
    holder.part.append(::foundation::effects::testing::test().alloc, 1);
    int total = 0;
    std::move(holder.part).drain([&total](int element) noexcept { total += element; });
    return total;
}
