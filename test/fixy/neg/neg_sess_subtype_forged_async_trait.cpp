// is_async_subtype is the class trait that the armed cell of the bounded
// relation reads.  No gate reads it: a gate reads the concept SubtypeAsync.
// This file states that a wide choice refines a narrow one on a channel of
// one slot, in an explicit specialization of the trait.  The rule
// specialization-home of the plugin refuses the specialization, because the
// trait is at home in fixy/session/Subtype.h.

#include <fixy/session/Subtype.h>

#include <cstddef>
#include <type_traits>

namespace sess = fixy::session;

namespace {
struct Ping {};
struct Stop {};
using Narrow = sess::Select<sess::Send<Ping, sess::End>>;
using Wide = sess::Select<sess::Send<Ping, sess::End>, sess::Send<Stop, sess::End>>;
}  // namespace

// A channel end that states a capacity.
struct OneSlot {
    static constexpr std::size_t channel_capacity = 1;
};

template <>
struct fixy::session::is_async_subtype<sess::AsyncSubtypeQuery<Wide, Narrow, OneSlot>> : std::true_type {};

int main() { return 0; }
