// A typed borrow lends the descriptor of its map, so the map must live as long
// as the borrow.  A temporary map ends at the end of the full expression, and
// the mint refuses it.  Nothing here is ever run.

#include <fixy/os/BpfTypedMap.h>

#include <cstdint>

namespace bpf = fixy::bpf;

namespace {
[[maybe_unused]] void borrow(fixy::btf::TypeRecords const& records) {
    bpf::mint_typed_bpf_map_ref<std::uint32_t, std::uint64_t>(bpf::UntypedMap{bpf::UntypedMapShape{}}, records);
}
}  // namespace

int main() { return 0; }
