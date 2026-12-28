// Negative compile test.  This file must fail to compile.
//
// The body takes a held pin to another thread, and the pin would end there.  The kernel
// door sets the mask of the calling thread only, so the thread of the pin would keep its
// one CPU.  A held pin is bound to its thread (HeldAffinity of fixy/os/Sched.h).

#include <fixy/Ctx.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/effects/Ctx.h>

namespace {
void end_on_another_thread(::fixy::BgLoadCtx const& bg, ::fixy::sched::HeldAffinity pin) noexcept {
    auto body = [held = static_cast<::fixy::sched::HeldAffinity&&>(pin)]() mutable noexcept {
        static_cast<void>(held.restore().is_ok());
    };
    static_cast<void>(
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, static_cast<decltype(body)&&>(body)).is_ok());
}
}  // namespace

int main() {
    static_cast<void>(&end_on_another_thread);
    return 0;
}
