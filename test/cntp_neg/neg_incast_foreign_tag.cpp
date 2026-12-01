#include <crucible/cntp/IncastControl.h>

// A config under the public source tag is not a declared config.  The tag of
// a declared config is keyed, so only a mint of a config gives one, and a copy
// of the old mint_tagged call does not compile.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredIncastConfig const config =
        ::fixy::mint_tagged<::fixy::tags::source::IncastConfig>(cntp::IncastConfig{});
    (void)config;
    return 0;
}
