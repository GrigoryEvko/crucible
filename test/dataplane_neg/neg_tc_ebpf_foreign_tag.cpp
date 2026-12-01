#include <crucible/cntp/dataplane/TcEbpf.h>

// A spec under the public source tag is not a declared program.  The tag of a
// declared program is keyed, so only mint_tc_program gives one, and a copy of
// the old mint_tagged call does not compile.  The spec of the copy asks for no
// NIC feature, so the admission of a NIC would not read the TC eBPF feature.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredTcProgram const program =
        ::fixy::mint_tagged<::fixy::tags::source::TcEbpf>(dataplane::TcProgramSpec{.required_features = {}});
    (void)program;
    return 0;
}
