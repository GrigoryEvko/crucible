#include <crucible/cntp/dataplane/TcEbpf.h>

// The key of a declared program or flow class has a private constructor, and
// its one friend is the door of the two mints of TC eBPF.  A file that writes
// the key at the keyed retag does not compile, so no file declares a program
// around the mint.

int main() {
    namespace dataplane = crucible::cntp::dataplane;

    dataplane::DeclaredTcProgram const program = ::fixy::retag<dataplane::declared::TcEbpf>(
        ::fixy::mint_tagged<::fixy::tags::source::TcEbpf>(dataplane::TcProgramSpec{.required_features = {}}),
        dataplane::detail::TcEbpfKey{});
    (void)program;
    return 0;
}
