// The producer handle of a pool channel holds a share of a pool, so it is not
// linear.  A callee takes the handle by an lvalue reference and closes it.  The
// close() && empties the binding of the handle and moves no whole object, and the
// caller sees no move, so its name of the handle stays in scope.  The push by
// that name reaches an unbound handle, which ends the process at run time.  The
// kind moved-use of the rule view-escape refuses the push.  The callee stays out
// of line, so an optimized build sees no empty binding of its own.

#include <fixy/Core.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace c = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

namespace {
struct LogTag {};
auto log_root() noexcept { return perm::mint_permission_root<c::channel_tag::Whole<c::ChannelForm::pool, LogTag>>(); }

template <class End>
[[gnu::noipa]] void close_through_a_reference(End& end) noexcept {
    std::move(end).close();
}
}  // namespace

using Channel = c::channel_t<int, 8, decltype(log_root())>;

int main() {
    auto tokens = perm::mint_permission_split<Channel::producer_tag, Channel::consumer_tag>(log_root());
    Channel channel{std::move(tokens.at(::foundation::core::index<0>())),
                    std::move(tokens.at(::foundation::core::index<1>()))};
    auto const lent =
        c::with_producer(channel, ::foundation::effects::testing::test().nondet, [](auto producer) noexcept {
            close_through_a_reference(producer);
            static_cast<void>(producer.try_push(1));
        });
    return lent.is_some() ? 0 : 1;
}
