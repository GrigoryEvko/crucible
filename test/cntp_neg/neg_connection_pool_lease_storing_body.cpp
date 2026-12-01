// A lease lives only in the frame of with_lease.  A body that stores a borrow
// of the leased connection in a capture keeps the lease past the door, where
// its slot is free again and its pool can end.  So the store twin of the door
// refuses the body.

#include <crucible/cntp/ConnectionPoolRuntime.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>

namespace cntp = crucible::cntp;
namespace cog = crucible::cog;
namespace fe = ::foundation::effects;

using TcpConnection = cntp::Connection<cntp::TransportClass::Tcp>;

int main() {
    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto pool = cntp::mint_connection_pool<cntp::TransportClass::Tcp, 1, 1>(init);

    cog::CogIdentity remote{};
    remote.uuid = cog::Uuid{1, 2};
    ::fixy::Option<::fixy::Ref<TcpConnection const>> kept{};
    auto leased = pool.with_lease(bg, remote, cntp::PoolNanoseconds{0}, [&kept](TcpConnection const& lent) noexcept {
        kept = ::fixy::some(::fixy::erase_brand(::fixy::to(lent)));
    });
    (void)leased;
    return kept.is_some() ? 0 : 1;
}
