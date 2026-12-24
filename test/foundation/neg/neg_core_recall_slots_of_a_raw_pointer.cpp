// A slot holds its value and the empty state in one atomic word.  A raw pointer can be null
// itself, so a slot of raw pointers could not tell an empty slot from a null value.

#include <foundation/core/RecallSlots.h>

int main() {
    ::foundation::core::RecallSlots<int*, 1> slots{};
    static_cast<void>(slots);
    return 0;
}
