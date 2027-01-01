// Only the door of the one purger of the host reaches the purge of the host
// source.  Code outside that door would be a second purger of the host, so
// its call of the step does not compile.

#include <foundation/alloc/Purge.h>

namespace {

class SecondPurger final {
public:
    [[maybe_unused]] static void purge() noexcept {
        static_cast<void>(::foundation::alloc::HostChunkPurge::step_(::foundation::alloc::FlipNews::heaps_too));
    }
};

}  // namespace

int main() { return 0; }
