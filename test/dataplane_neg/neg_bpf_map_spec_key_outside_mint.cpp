#include <crucible/cntp/dataplane/Xdp.h>

// The key of a declared map spec has a private constructor, and its one friend
// is the door of mint_bpf_map_spec.  A file that writes the key at the keyed
// retag does not compile, so no file declares a spec whose widths no element
// type gave.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredBpfMap const spec = ::fixy::retag<dataplane::declared::BpfMap>(
        ::fixy::mint_tagged<::fixy::tags::source::BpfMap>(dataplane::BpfMapSpec{}), dataplane::detail::BpfMapKey{});
    (void)spec;
    return 0;
}
