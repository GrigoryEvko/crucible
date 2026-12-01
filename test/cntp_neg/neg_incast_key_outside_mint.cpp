#include <crucible/cntp/IncastControl.h>

// The key of a declared config has a private constructor, and its one friend
// is the door of the two mints of a config.  A file that writes the key at the
// keyed retag does not compile, so a config has no door around the mints.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredIncastConfig const config = ::fixy::retag<cntp::declared::Incast>(
        ::fixy::mint_tagged<::fixy::tags::source::IncastConfig>(cntp::IncastConfig{}), cntp::detail::IncastKey{});
    (void)config;
    return 0;
}
