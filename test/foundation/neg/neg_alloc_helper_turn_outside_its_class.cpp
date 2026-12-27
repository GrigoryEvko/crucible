// Only the class of the turn of the memory helper makes the proof of the turn.  Code
// outside of it would change the start of the helper beside the thread that has the
// turn, so a proof that such code makes does not compile.

#include <foundation/alloc/HeldMemory.h>

int main() {
    ::foundation::alloc::process_held_memory.silence(::foundation::alloc::MemoryHelperTurnProof{});
    return 0;
}
