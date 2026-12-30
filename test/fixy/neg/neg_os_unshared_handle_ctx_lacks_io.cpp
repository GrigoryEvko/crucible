// The end of an unshared handle closes a descriptor.  So a context whose row admits no close is
// refused at the requires-clause of the mint.

#include <fixy/os/Fs.h>
#include <fixy/os/UnsharedHandle.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
using AllocOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc>>;
}  // namespace

int main() {
    AllocOnlyCtx const ctx{eff::testing::init()};
    [[maybe_unused]] auto held = fixy::os::mint_unshared_handle(ctx, fs::DirectoryHandle{});
    return 0;
}
