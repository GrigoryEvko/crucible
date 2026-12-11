// Negative compile test.  This file must fail to compile.
//
// A reception of a crash session lends the Resource to its read for one
// call.  This read keeps a View of the words of the Resource in an Option
// that it captures by reference, so the View outlives the step.  The
// reception of the crash session refuses the read at its store twin
// (StoringBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted reception of the crash handle, with the
// reason of a body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>

#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_recv_read_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Proto = s::Recv<int, s::End>;
}  // namespace neg_sess_crash_recv_read_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_recv_read_keeps_a_view_of_the_resource_types;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle =
        s::mint_crash_session<Proto, Alice, Bob, s::ReliableSet<Bob>>(ctx, Wire{}, cell, s::mint_crash_writer(own));
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto [value, at_end] = std::move(handle).recv([&kept](Wire& wire) noexcept -> ::fixy::Option<int> {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        return ::fixy::some(1);
    });
    (void)std::move(at_end).close();
    return kept.is_some() ? value : 0;
}
