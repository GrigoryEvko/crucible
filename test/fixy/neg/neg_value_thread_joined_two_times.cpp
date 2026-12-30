// Negative compile test.  This file must fail to compile.
//
// The join of a ValueThread consumes the owner, so the value of the body comes
// out one time.  A join of an owner that the caller keeps would give it a second
// time, and join() takes no such owner.
//
// Expected diagnostic: the join of an lvalue discards the qualifier of join().

#include <fixy/os/OwnedThread.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    auto started = ::fixy::thread::mint_owned_thread(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                     []() noexcept { return 7; });
    ::fixy::thread::ValueThread<int> thread = std::move(started).expect("the thread starts");
    int const first = thread.join();
    return first + std::move(thread).join();
}
