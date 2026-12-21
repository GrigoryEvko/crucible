// A value of a typed map is a MapEntry: a type whose each bit pattern is a
// value, because a lookup copies bytes of the kernel into it.  A bool has two
// values in 256 patterns, so a byte of a program would make a bool that is
// neither, and mint_bpf_map refuses it.  The context admits the call.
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
    bpf::MapShape const shape{.type = bpf::MapType::array, .entries = bpf::EntryCount{1}, .name = "fixture"};
    [[maybe_unused]] auto map = bpf::mint_bpf_map<std::uint32_t, bool>(ctx, shape);
    return 0;
}
