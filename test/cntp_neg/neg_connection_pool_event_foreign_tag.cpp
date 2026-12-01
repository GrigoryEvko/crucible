#include <crucible/cntp/ConnectionPool.h>

// An event under the public source tag is not a declared pool event.  The tag
// of a declared event is keyed, so only a pool gives one, and a copy of the
// old mint_tagged call does not compile.  The event of the copy names a
// sequence that no pool recorded.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredPoolEvent const event =
        ::fixy::mint_tagged<::fixy::tags::source::ConnectionPool>(cntp::PoolEvent{.sequence = 7});
    (void)event;
    return 0;
}
