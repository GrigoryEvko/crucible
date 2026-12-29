// Correct sessions whose transport holds a View by value.  Each View names storage that
// outlives the session, and each run gives the item that its transport read there.
//
//   read_after_crash_watch   A crash session receives through a functor and through a lambda,
//                            each with a View that is not const.
//   read_recorded            A recorded crash session receives through such a functor.
//   wait_one_time            A declared read counts its calls and holds a View that is not
//                            const.  It runs one time, so it has no next try.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/CrashTransport.h>
#include <fixy/session/Entry.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Recording.h>

#include <foundation/effects/Ctx.h>

#include <utility>

// These types have external linkage.  The session folds their stable ids, and a stable id
// refuses a type with internal linkage.
namespace test_session_view_transport_types {
namespace s = ::fixy::session;
struct Alice {};
struct Bob {};
struct Wire {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    int tries = 0;
};
using Reads = s::Recv<int, s::End>;
}  // namespace test_session_view_transport_types

namespace {

using namespace test_session_view_transport_types;
namespace eff = ::foundation::effects;
using Items = ::fixy::View<int const>;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr int kLastItem = 7;
constexpr ::fixy::FixedArray<int, 3> kItems{5, 6, kLastItem};

[[nodiscard]] int last_of(Items items) noexcept {
    int last = 0;
    for (int const item : items)
        last = item;
    return last;
}

// A polling read that finds nothing at its first two tries.
struct ReadsTheLastItem {
    Items items{};
    ::fixy::Option<int> operator()(Wire& wire) const noexcept {
        if (++wire.tries != 3) return ::fixy::none;
        return ::fixy::some(last_of(items));
    }
};

[[nodiscard]] auto watch_a_peer(s::CrashCell<Bob, Alice>& cell, s::CrashCell<Alice, Bob>& own) noexcept {
    return s::mint_crash_session<Reads, Alice, Bob, s::ReliableSet<Bob>>(kTest, Wire{}, cell,
                                                                         s::mint_crash_writer(own));
}

void read_after_crash_watch() noexcept {
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    auto [value, at_end] = watch_a_peer(cell, own).recv(ReadsTheLastItem{kItems.view()});
    CRUCIBLE_TEST_ASSERT(kTest, value == kLastItem && std::move(at_end).close().tries == 3);

    s::CrashCell<Bob, Alice> next_cell;
    s::CrashCell<Alice, Bob> next_own;
    Items items = kItems.view();
    auto [last, next_end] = watch_a_peer(next_cell, next_own).recv([items](Wire& wire) noexcept -> ::fixy::Option<int> {
        if (++wire.tries != 2) return ::fixy::none;
        return ::fixy::some(last_of(items));
    });
    CRUCIBLE_TEST_ASSERT(kTest, last == kLastItem && std::move(next_end).close().tries == 2);
}

void read_recorded() noexcept {
    s::SessionEventLog log;
    s::CrashCell<Bob, Alice> cell;
    s::CrashCell<Alice, Bob> own;
    auto reader =
        s::mint_recorded_session(watch_a_peer(cell, own), s::mint_session_event_writer(eff::testing::test().alloc, log),
                                 s::RoleTagId{1}, s::RoleTagId{2});
    auto [value, at_end] = std::move(reader).recv(ReadsTheLastItem{kItems.view()});
    CRUCIBLE_TEST_ASSERT(kTest, value == kLastItem && std::move(at_end).close().tries == 3);
}

void wait_one_time() noexcept {
    Items items = kItems.view();
    auto [value, at_end] =
        s::mint_session<Reads>(kTest, Wire{})
            .recv([items, calls = 0](Wire& wire, s::watch::wait_scope& /*wait*/) mutable noexcept -> int {
                wire.tries = ++calls;
                return last_of(items);
            });
    CRUCIBLE_TEST_ASSERT(kTest, value == kLastItem && std::move(at_end).close().tries == 1);
}

}  // namespace

int main() {
    read_after_crash_watch();
    read_recorded();
    wait_one_time();
    ::fixy::check::pass(kTest, "  each session read its item through a View that its transport holds\n");
    return 0;
}
