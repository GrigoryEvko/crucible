// Negative compile test.  This file must fail to compile.
//
// The body of run_beside reads a Reservation of the page source through a reference to
// const, and the thread that calls run_beside can commit the reservation at the same time.
// A Reservation is not Shareable, so the door refuses the body.  Thus the owner that commits
// a whole span is the one user of its reservation.

#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <utility>

int main() {
    namespace eff = ::foundation::effects;
    namespace os = ::foundation::os;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    os::Reservation span = os::reserve(::foundation::core::ByteCount{std::size_t{4096}}, os::ReserveAlignment::page)
                               .expect("the host reserves a page");
    os::Reservation const& read_span = span;
    auto body = [&read_span]() noexcept { return read_span.size().raw(); };
    auto continuation = []() noexcept {};
    [[maybe_unused]] auto started =
        ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), continuation);
    return 0;
}
