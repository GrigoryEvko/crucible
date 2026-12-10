// adopt_immutable_memory takes a ForeignDescriptor and no other value, so each
// descriptor of a C library comes through the one class that names its source.
// The constructor of the class is explicit, so a bare int is refused.

#include <fixy/os/Fs.h>
#include <fixy/os/OwnedMmap.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
using IoBlockCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    [[maybe_unused]] auto refused = fs::adopt_immutable_memory(ctx, 3);
    return 0;
}
