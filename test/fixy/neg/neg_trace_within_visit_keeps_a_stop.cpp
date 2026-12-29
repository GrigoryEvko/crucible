// Negative compile test.  This file must fail to compile.
//
// The visit of trace_within captures by reference an Option of a Ref to a stop,
// which the caller reads after the run.  The visit can keep a stop there, but
// the stop lives only in its call, and the child goes on behind it.  The trace
// refuses a visit that can store a borrow outside the call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace {
struct StopBrand final {};
}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::foundation::core::Option<::foundation::core::Ref<::fixy::process::SyscallStop const, StopBrand>> kept{
        ::foundation::core::none};
    auto started = ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory{}, []() noexcept {});
    static_cast<void>(::fixy::process::trace_within(std::move(started).expect("the host traces the child"),
                                                    ::fixy::process::WaitLimit{60000},
                                                    [&kept](::fixy::process::SyscallStop const& stop) noexcept {
                                                        static_cast<void>(stop.child());
                                                        static_cast<void>(kept.is_some());
                                                    }));
    return 0;
}
