// The head advancer opens a durable file, so a context without Block is
// refused.

#include <crucible/cipher/CipherDurable.h>

#include <fixy/os/Fs.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace durable = crucible::cipher::durable;

namespace {
// Admits IO but not Block: the row of the cold init context.
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::Alloc, eff::Effect::IO>>;

[[maybe_unused]] int open_writer(fs::ProcRootRef proc) {
    IoOnlyCtx ctx{eff::testing::init()};
    fs::DirectoryHandle const dir{};
    [[maybe_unused]] auto r = durable::mint_head_advancer(ctx, proc, dir.ref());
    return 0;
}
}  // namespace
