// A typed borrow of a map takes a key and a value that a lookup copies as bytes
// and that type records can describe.  A bool has two values in 256 patterns,
// and the records give it as an integer of one byte, so a map of a bool has no
// typed borrow.  Nothing here is ever run.

#include <fixy/os/BpfTypedMap.h>

#include <cstdint>

namespace bpf = fixy::bpf;

namespace {
[[maybe_unused]] void borrow(bpf::UntypedMap const& map, fixy::btf::TypeRecords const& records) {
    [[maybe_unused]] auto typed = bpf::mint_typed_bpf_map_ref<std::uint32_t, bool>(map, records);
}
}  // namespace

int main() { return 0; }
