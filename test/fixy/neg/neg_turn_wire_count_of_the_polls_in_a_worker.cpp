// Negative-compile test.  This file must fail to compile.
//
// The messages of a side that came by polls depend on the time of the run (the same values on
// each run of fixy/concurrent/TurnWire.h).  A worker that reads the count could decide by it,
// so only a test context reads it.
//
// Expected diagnostic: the context has no test capability.

#include <fixy/concurrent/TurnWire.h>

#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;

// The one maker of the proofs of the wire.
struct Owner final {
    using Wire = fixy::concurrent::TurnWire<int, int, Owner>;
    using Worker = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

    [[maybe_unused]] static std::uint64_t read_the_count(Wire const& wire, Worker const& worker) noexcept {
        Wire::AskerPosition const own = wire.open_asker(Wire::asker_proof{});
        return own.count_polled(worker);
    }
};

}  // namespace

int main() { return 0; }
