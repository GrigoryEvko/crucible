// A lease lives only in the frame of with_lease.  A body whose result holds a
// borrow of the leased connection gives the lease to the caller past the
// door, where its slot is free again and its pool can end.  So the result
// twin of the door refuses the body.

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
    auto leased = pool.with_lease(bg, remote, cntp::PoolNanoseconds{0}, [](TcpConnection const& lent) noexcept {
        return ::fixy::erase_brand(::fixy::to(lent));
    });
    (void)leased;
    return 0;
}
