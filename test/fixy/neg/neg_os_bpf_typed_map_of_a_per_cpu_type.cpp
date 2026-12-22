// A lookup in a per-CPU map writes one value for each possible CPU, and a
// typed lookup has the room of one value.  So the type of a typed map has no
// per-CPU value, and a shape of a typed map does not take the type of a map of
// bytes.  The context admits the call.  Nothing here is ever run.

#include <fixy/os/Bpf.h>

#include <cstdint>

namespace eff = foundation::effects;
namespace bpf = fixy::bpf;

namespace {
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    bpf::MapShape const shape{
        .type = bpf::UntypedMapType::percpu_array, .entries = bpf::EntryCount{1}, .name = "fixture"};
    [[maybe_unused]] auto map = bpf::mint_bpf_map<std::uint32_t, std::uint64_t>(ctx, shape);
    return 0;
}
