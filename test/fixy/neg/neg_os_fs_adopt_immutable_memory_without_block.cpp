// The adopt of immutable memory reads the seals of a file, so it asks for a
// context that owns IO and Block, as each file call does.  A context that owns
// IO and not Block is refused.

#include <fixy/os/Fs.h>
#include <fixy/os/OwnedMmap.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
using IoOnlyCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = fs::adopt_immutable_memory(ctx, fixy::mmap::ForeignDescriptor{3});
    return 0;
}
