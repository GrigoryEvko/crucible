// Only the owner of the purger of a chunk source makes the proof of its one
// purger.  Code outside the owner would make a second purger of the source,
// so the proof of another owner does not compile there.

#include <foundation/alloc/Window.h>

namespace {

class PurgeOwner final {};

}  // namespace

int main() {
    ::foundation::alloc::ChunkPurgeWriter<PurgeOwner> const writer{};
    static_cast<void>(writer);
    return 0;
}
