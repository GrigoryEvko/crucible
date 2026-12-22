// mint_bpf_type_info needs a context that admits Block as well as IO.  The
// gate reads the row of the bpf syscall atom, and the catalog puts bpf in the
// privilege family, which lifts to IO and Block.  A context that holds IO and
// no Block is refused at the requires-clause.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;
}  // namespace

int main() {
    IoOnlyCtx ctx{eff::testing::init()};
    foundation::core::FixedText<4096> log{};
    [[maybe_unused]] auto records = bpf::mint_bpf_type_info(ctx, foundation::core::View<std::uint8_t const>{}, log);
    return 0;
}
