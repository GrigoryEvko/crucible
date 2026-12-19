// The end of an MPSC Box channel claims each word that its ring still
// holds, and the Box of each claim ends its object.  The end of a linear
// object drops it, so an MPSC Box channel holds no linear payload.  A Hole
// is linear.

#include <fixy/concurrent/PermissionedBoxChannel.h>

#include <foundation/core/Ref.h>
#include <foundation/permissions/Permission.h>

namespace {
namespace cc = ::fixy::concurrent;
struct CreditTag {};
}  // namespace

int main() {
    auto root = ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::merge, CreditTag>>();
    return cc::box_channel_t<::foundation::core::Hole<8, 8>, 2, decltype(root), cc::LaneCount{1}>::capacity() == 2 ? 0
                                                                                                                   : 1;
}
