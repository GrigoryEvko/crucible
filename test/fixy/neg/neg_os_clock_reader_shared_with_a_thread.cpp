// A clock reader belongs to the thread that minted it.  The read of a clamped
// reader writes its floor with a plain store, so a body of another thread that
// reads the reader through a reference races the thread of the reader on the
// floor.  The reader states not_shareable{} (fixy/os/Time.h), and the door
// refuses the borrow (foundation/Closure.h).  The body mints its own reader.
//
// Expected diagnostic: the verdict of the door names the field of the reader.

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(bg);
    eff::cap::Nondet const nondet = eff::testing::test().nondet;
    auto body = [&clock, nondet]() noexcept { static_cast<void>(clock.read(nondet)); };
    [[maybe_unused]] auto ran = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body));
    static_cast<void>(clock.read(nondet));
    return 0;
}
