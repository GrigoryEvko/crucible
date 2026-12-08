// Negative compile test.  This file must fail to compile.
//
// ClockSource::elapsed_since takes a reading of its own clock.  A reading of
// the boot clock and a reading of the monotonic clock differ by the time of
// each suspend of the host, so a span between them has no meaning, and the
// door refuses the pair.

#include <fixy/os/Time.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>> const ctx{eff::testing::bg()};
    auto const monotonic = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    auto const boot = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Boot>(ctx);
    auto const earlier = boot.read(eff::testing::bg().nondet).expect("the boot clock gives a reading");
    auto const later = monotonic.read(eff::testing::bg().nondet).expect("the monotonic clock gives a reading");
    [[maybe_unused]] auto span = later.elapsed_since(earlier);
    return 0;
}
