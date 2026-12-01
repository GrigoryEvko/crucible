// A drop of a cyclic index with no live position keeps the state and gives a
// refusal.  The refusal is a Result, so a caller that drops the result with
// no read does not compile.

#include <foundation/core/Index.h>

int main() {
    foundation::core::CyclicIndex<4> turn{};
    turn.drop();
    return static_cast<int>(turn.live());
}
