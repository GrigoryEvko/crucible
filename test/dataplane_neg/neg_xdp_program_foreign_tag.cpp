#include <crucible/cntp/dataplane/Xdp.h>

// A spec under the public source tag is not a declared program.  The tag of a
// declared program is keyed, so only mint_xdp_program gives one, and a copy of
// the old mint_tagged call does not compile.  The spec of the copy runs in the
// native mode and asks for no NIC feature, which the mint never builds.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredXdpProgram const program =
        ::fixy::mint_tagged<::fixy::tags::source::Xdp>(dataplane::XdpProgramSpec{});
    (void)program;
    return 0;
}
