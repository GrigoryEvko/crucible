#include <crucible/cntp/ConnectionPool.h>

// The key of a declared pool event has a private constructor, and its one
// friend is the pool.  A file that writes the key at the keyed retag does not
// compile, so no file declares an event that no pool recorded.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredPoolEvent const event = ::fixy::retag<cntp::declared::Pool>(
        ::fixy::mint_tagged<::fixy::tags::source::ConnectionPool>(cntp::PoolEvent{.sequence = 7}),
        cntp::detail::PoolEventKey{});
    (void)event;
    return 0;
}
