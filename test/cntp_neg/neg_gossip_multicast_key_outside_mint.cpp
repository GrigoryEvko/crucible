#include <crucible/cntp/GossipMulticast.h>

// The key of a declared topic has a private constructor, and its one friend is
// the door of the three mints of the header.  A file that writes the key at
// the keyed retag does not compile, so no file tags a topic that no mint
// checked.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredGossipTopic const topic = ::fixy::retag<cntp::declared::GossipMulticast>(
        ::fixy::mint_tagged<::fixy::tags::source::GossipMulticast>(cntp::GossipTopicKey{.hash = 0}),
        cntp::detail::GossipMulticastKey{});
    (void)topic;
    return 0;
}
