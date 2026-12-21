// A map handle carries the types of its key and of its value, so a lookup
// with a key of another type does not compile: the key of the map and the key
// of the call give two types to one parameter.  A map of 32-bit keys takes no
// 64-bit key, which would read four bytes past the key of the kernel.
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
    bpf::MapHandle<std::uint32_t, std::uint64_t> const map{};
    [[maybe_unused]] auto value = bpf::lookup_bpf_map(ctx, map.ref(), std::uint64_t{0});
    return 0;
}
