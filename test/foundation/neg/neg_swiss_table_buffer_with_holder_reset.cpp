// reset() gives the allocation of a table back while its holder lives on.  A buffer
// with the word WithHolder ends only with its holder, so it has no reset().

#include <foundation/SwissTableBuffer.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

struct Holder {
    ::foundation::SwissTableBuffer<int*, core::WithHolder> part;
};

int main() {
    Holder holder{::foundation::SwissTableBuffer<int*>::allocate(::foundation::effects::testing::test().alloc, 64)};
    holder.part.reset();
    return static_cast<int>(holder.part.capacity());
}
