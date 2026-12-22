// A program names its maps by their index, which a kernel before Linux 5.14
// does not read.  So a list of maps for a program needs the proof of that
// release, and the borrows of the maps alone are no ProgramMaps.  Nothing here
// is ever run.

#include <fixy/os/Bpf.h>

#include <foundation/core/Region.h>

namespace bpf = fixy::bpf;

namespace {
[[maybe_unused]] void give_maps(foundation::core::View<bpf::UntypedMapRef<bpf::map_rights> const> maps) {
    [[maybe_unused]] bpf::ProgramShape const shape{.maps = maps, .license = "GPL", .name = "fixture"};
}
}  // namespace

int main() { return 0; }
