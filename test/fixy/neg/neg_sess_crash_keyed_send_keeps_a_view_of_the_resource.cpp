// Negative compile test.  This file must fail to compile.
//
// A keyed send of a crash session lends the Resource to the write of its
// label word for one call.  This write keeps a View of the words of the
// Resource in an Option that it captures by reference, so the View outlives
// the step.  The keyed send of the crash session refuses the write at its
// store twin (StoringBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted keyed send of the crash handle, with the
// reason of a body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/CrashTransport.h>
#include <fixy/session/Projection.h>

#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

// These types have external linkage.  The session folds their stable ids,
// and a stable id refuses a type with internal linkage.
namespace neg_sess_crash_keyed_send_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Hello {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Proto = s::Send<s::Labelled<Hello, int>, s::End>;
}  // namespace neg_sess_crash_keyed_send_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_crash_keyed_send_keeps_a_view_of_the_resource_types;
    s::CrashCell<Bob, Alice> peer_cell;
    s::CrashCell<Alice, Bob> own_cell;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_crash_session<Proto, Alice, Bob>(ctx, Wire{}, peer_cell, s::mint_crash_writer(own_cell));
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto sent = std::move(handle).send([&kept](Wire& wire, ::fixy::session::LabelWord&) noexcept {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        return true;
    });
    (void)std::move(sent.next).crash(s::CrashCause::Abort);
    return kept.is_some() ? 1 : 0;
}
