// The producer handle of a pool channel holds a share of a pool, so it is not
// linear.  Its close() && empties the binding of the handle and moves no whole
// object, and a Ref of to() that the body took before the close still names the
// handle.  The push through the Ref reaches an unbound handle, which ends the
// process at run time.  The kind moved-use of the rule view-escape refuses the
// push.

#include <fixy/Core.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace c = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {
struct LogTag {};
auto log_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::pool, LogTag>>(); }
}  // namespace

using Channel = c::channel_t<int, 8, decltype(log_root())>;

int main() {
    auto tokens = perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(log_root());
    Channel channel{std::move(tokens.at(::foundation::core::index<0>())),
                    std::move(tokens.at(::foundation::core::index<1>()))};
    auto const lent =
        c::with_producer(channel, ::foundation::effects::testing::test().nondet, [](auto producer) noexcept {
            auto const alias = ::foundation::core::to(producer);
            std::move(producer).close();
            static_cast<void>(alias->try_push(1));
        });
    return lent.is_some() ? 0 : 1;
}
