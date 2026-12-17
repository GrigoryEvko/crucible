#pragma once

// The test door of a census of a span (SpanCensus of
// foundation/os/PageSource.h).
//
//   mint_test_census(ctx, range, huge)
//                    a census of the committed range with the huge units
//                    that the test states, for a context that owns Test.  No
//                    value when state_census refuses the range or the units
//
// A census of the page source is a fact that the kernel measured, and only
// the door of the page source makes one.  A fake source of huge pages runs on
// a host with no huge page free, so its test states the huge units, and the
// door makes the census with no call.  The census of a test is of a real
// committed range: is_census_of holds for the range of the test and for no
// other range.
//
// The page source is below the contexts, so it cannot tell a test from a
// production caller.  So state_census takes a key, and the one definition of
// StatedCensusDoor below makes the key only for a context that owns Test.
// Only the testing door of foundation/effects/Effect.h makes such a context.
//
// This header is in the layer X3_os of utils/rule-table.txt.  It issues no
// system call.

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

namespace fixy::pages {

// A context of a test: it owns Test.
template <class Ctx>
concept CtxStatesCensus = ::foundation::effects::IsCtx<Ctx>
                       && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

template <class Ctx>
    requires CtxStatesCensus<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::os::SpanCensus>
mint_test_census(Ctx const& ctx, ::foundation::os::CommittedRange const& range,
                 ::foundation::os::SpanUnitSet huge) noexcept;

}  // namespace fixy::pages

// The one definition of the door of a test to a stated census.  The home row
// of utils/rule-table.txt names this header as its one home.  Its member is
// private, and its one friend is the door of a test below.  No object of the
// class exists.
struct foundation::os::StatedCensusDoor final : ::foundation::NoObject<StatedCensusDoor> {
private:
    template <class Ctx>
        requires ::fixy::pages::CtxStatesCensus<Ctx>
    friend ::foundation::core::Option<::foundation::os::SpanCensus>
    fixy::pages::mint_test_census(Ctx const& ctx, ::foundation::os::CommittedRange const& range,
                                  ::foundation::os::SpanUnitSet huge) noexcept;

    [[nodiscard]] static constexpr StatedCensusKey make_() noexcept { return StatedCensusKey{}; }
};

namespace fixy::pages {

template <class Ctx>
    requires CtxStatesCensus<Ctx>
[[nodiscard]] ::foundation::core::Option<::foundation::os::SpanCensus>
mint_test_census(Ctx const& /*ctx*/, ::foundation::os::CommittedRange const& range,
                 ::foundation::os::SpanUnitSet huge) noexcept {
    return ::foundation::os::state_census(::foundation::os::StatedCensusDoor::make_(), range, huge);
}

}  // namespace fixy::pages
