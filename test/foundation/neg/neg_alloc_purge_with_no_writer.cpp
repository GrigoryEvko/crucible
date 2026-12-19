// A purge of a chunk source takes the proof of the one purger of the source.
// A plain reference to the source proves nothing about other purgers, so a
// purge with no proof does not compile.

#include <foundation/alloc/Window.h>

namespace {

[[maybe_unused]] void purge_with_no_writer(::foundation::alloc::ChunkSource& source) noexcept {
    static_cast<void>(source.purge_dirty_generation());
}

}  // namespace

int main() { return 0; }
