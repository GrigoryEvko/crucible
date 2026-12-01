#include <crucible/cntp/dataplane/Xdp.h>

// The key of a declared program has a private constructor, and its one friend
// is the door of mint_xdp_program.  A file that writes the key at the keyed
// retag does not compile, so no file declares a program around the mint.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredXdpProgram const program = ::fixy::retag<dataplane::declared::XdpProgram>(
        ::fixy::mint_tagged<::fixy::tags::source::Xdp>(dataplane::XdpProgramSpec{}),
        dataplane::detail::XdpProgramKey{});
    (void)program;
    return 0;
}
