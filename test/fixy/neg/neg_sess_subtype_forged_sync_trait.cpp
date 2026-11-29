// is_sync_subtype is the class trait that the armed cell of the synchronous
// relation reads.  No gate reads it: a gate reads the concept SubtypeSync,
// which reads a function that is not a template.  This file states that a
// wide choice refines a narrow one, in an explicit specialization of the
// trait.  The rule specialization-home of the plugin refuses the
// specialization, because the trait is at home in fixy/session/Subtype.h.

#include <fixy/session/Subtype.h>

#include <type_traits>

namespace sess = fixy::session;

namespace {
struct Ping {};
struct Stop {};
using Narrow = sess::Select<sess::Send<Ping, sess::End>>;
using Wide = sess::Select<sess::Send<Ping, sess::End>, sess::Send<Stop, sess::End>>;
}  // namespace

template <>
struct fixy::session::is_sync_subtype<sess::SubtypeQuery<Wide, Narrow>> : std::true_type {};

int main() { return 0; }
