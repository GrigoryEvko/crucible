#include <crucible/cntp/GossipMulticast.h>

// A topic key under the public source tag is not a declared topic.  The tag
// of a declared topic is keyed, so only a mint of this header gives one, and
// a copy of the old mint_tagged call does not compile.  The key of the copy
// has the hash zero, which admit_gossip_topic_hash refuses.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredGossipTopic const topic =
        ::fixy::mint_tagged<::fixy::tags::source::GossipMulticast>(cntp::GossipTopicKey{.hash = 0});
    (void)topic;
    return 0;
}
