// A map of bytes can be per-CPU, and the kernel reads one value for each
// possible CPU for an update of such a map.  A typed update has one value, so
// it takes no map of bytes: the key and the value of the map are of the type
// UntypedEntry, and the key of the call is not.  The context admits the call.
// Nothing here is ever run.

#include <fixy/os/Bpf.h>

#include <cstdint>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    bpf::UntypedMapHandle const map{};
    [[maybe_unused]] auto updated = bpf::update_bpf_map(ctx, map.ref(), std::uint32_t{0}, std::uint64_t{1});
    return 0;
}
