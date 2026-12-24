// Negative-compile test.  This file must fail to compile.
//
// The definition of the tag of a wire states whether the wire carries a stream
// (fixy/concurrent/WireRing.h).  A tag with only a declaration could get that annotation
// later, and two units would then give one channel type two rings.
//
// Expected diagnostic: the traffic of a tag asks for its definition.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/permissions/Permission.h>

#include <cstdint>

namespace {

namespace cc = fixy::concurrent;

struct DeclaredTag;
using Whole = cc::channel_tag::Whole<cc::ChannelForm::wire, DeclaredTag>;
using Wire = cc::channel_t<std::uint64_t, 64, decltype(foundation::permissions::mint_permission_root<Whole>())>;

}  // namespace

int main() { return Wire::channel_capacity == 64 ? 0 : 1; }
