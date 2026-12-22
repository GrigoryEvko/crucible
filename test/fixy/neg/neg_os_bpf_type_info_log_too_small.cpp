// mint_bpf_type_info refuses a log of fewer than kMinimumLogBytes
// characters, because the kernel refuses a smaller buffer for a log of the
// level 1 with einval.  The context admits the call, so the refusal is the
// clause of the log.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::init()};
    foundation::core::FixedText<64> log{};
    [[maybe_unused]] auto records = bpf::mint_bpf_type_info(ctx, foundation::core::View<std::uint8_t const>{}, log);
    return 0;
}
