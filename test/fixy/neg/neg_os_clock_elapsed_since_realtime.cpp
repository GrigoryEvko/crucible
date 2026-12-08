// Negative compile test.  This file must fail to compile.
//
// ClockSource::elapsed_since gives a span only for a clock that never steps
// back.  The realtime clock can be set, so a span between two of its
// readings can wrap to about 2^64 nanoseconds, and the door refuses the pair.

#include <fixy/os/Time.h>
#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>> const ctx{eff::testing::bg()};
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Realtime>(ctx);
    auto const earlier = clock.read(eff::testing::bg().nondet).expect("the realtime clock gives a reading");
    auto const later = clock.read(eff::testing::bg().nondet).expect("the realtime clock gives a reading");
    [[maybe_unused]] auto span = later.elapsed_since(earlier);
    return 0;
}
