// Each step of the purge of the host takes the proof of the turn, because two threads
// can want a step at the same time.  A step with no proof does not compile.

#include <fixy/os/ChunkPurger.h>

int main() {
    static_cast<void>(::foundation::alloc::HostChunkPurgeDoor::purge_(::foundation::alloc::FlipNews::heaps_too));
    return 0;
}
