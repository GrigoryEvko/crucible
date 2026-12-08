#include <crucible/cntp/PathSwap.h>
#include <fixy/Ctx.h>

// The read of an event of the audit log takes the sequence number of the
// event.  A raw integer has no conversion to that number, so a slot index of
// the ring cannot stand for it.

int main() {
    namespace cntp = crucible::cntp;
    namespace fe = ::foundation::effects;

    ::fixy::ColdInitCtx init{fe::testing::init()};
    ::fixy::BgLoadCtx bg{fe::testing::bg()};
    auto swapper = cntp::mint_path_swapper(init);
    std::uint64_t const slot = 0;
    auto event = swapper.event_at(bg, slot);
    (void)event;
    return 0;
}
