// Only the door of the purge of the host makes the proof of the turn of a step.  Code
// that makes one would purge the host while another thread is inside of a step, so a
// proof outside of that door does not compile.

#include <fixy/os/ChunkPurger.h>

int main() {
    [[maybe_unused]] ::foundation::alloc::HostPurgeTurnProof const turn{};
    return 0;
}
