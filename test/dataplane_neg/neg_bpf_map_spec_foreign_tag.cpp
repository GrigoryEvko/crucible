#include <crucible/cntp/dataplane/Xdp.h>

// A map spec under the public source tag is not a declared map spec.  The tag
// of a declared spec is keyed, so only mint_bpf_map_spec gives one, and a copy
// of the old mint_tagged call does not compile.  The spec of the copy states a
// width of one byte for each element, whatever the element types are.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredBpfMap const spec = ::fixy::mint_tagged<::fixy::tags::source::BpfMap>(dataplane::BpfMapSpec{});
    (void)spec;
    return 0;
}
