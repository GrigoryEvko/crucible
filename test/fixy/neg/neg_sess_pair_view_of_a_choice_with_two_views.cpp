// A choice toward another peer goes from the view of a pair only when each
// branch gives one view toward the peer of the pair.  Here the hub learns a
// choice from the client and then sends two labels to the store, so the
// store cannot know which branch the hub took, and the view has no type.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_pair_view_of_a_choice_with_two_views_types {
struct Client {};
struct Store {};
struct Get {};
struct Put {};
struct Load {};
struct Save {};
using HubLocal =
    s::Offer<s::Sender<Client>, s::Recv<s::PeerMsg<Client, Get, int>, s::Send<s::PeerMsg<Store, Load, int>, s::End>>,
             s::Recv<s::PeerMsg<Client, Put, int>, s::Send<s::PeerMsg<Store, Save, int>, s::End>>>;
}  // namespace neg_sess_pair_view_of_a_choice_with_two_views_types

using namespace neg_sess_pair_view_of_a_choice_with_two_views_types;

int main() { return static_cast<int>(sizeof(s::pair_view_t<HubLocal, Store>)); }
