// A slot as a local object.  No arena has it on its list, so nothing would release its share.

#include "../shared_arena_rig.h"

int main() {
    KernelSlot slot{};
    return slot.is_published() ? 1 : 0;
}
