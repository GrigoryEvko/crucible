// The purge of the host source takes only the proof that the door of the one
// purger of the host makes.  A class that makes the proof of its own would
// be a second purger of the host, so its purge of the host does not compile.

#include <foundation/alloc/Purge.h>

namespace {

class SecondPurger final {
public:
    [[maybe_unused]] static void purge() noexcept {
        ::foundation::alloc::ChunkPurgeWriter<SecondPurger> const writer{};
        static_cast<void>(::foundation::alloc::purge_host_chunks(writer));
    }
};

}  // namespace

int main() { return 0; }
