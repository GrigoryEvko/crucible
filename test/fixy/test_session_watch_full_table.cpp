// The watch of fixy/session/Watch.h when its table of endpoints is full.
//
// The precondition of a rewind reads the marks of the records of an end and
// of its peer.  So a channel whose ends can rewind needs a record for each
// end: the mint of a test channel and the rewind of a channel end the
// process when the table has no free record, and they start no channel that
// the watch does not see.  Each such case runs in a child process.
//
// The count of the records that a claim took stops at the capacity of the
// table, so a claim on a full table gives no record, also when the count
// is at the last value of its word.  A child of a fork forgets the records
// of its parent, and it takes them again.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>
#include <fixy/session/Watch.h>

#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace s = ::fixy::session;
namespace watch = ::fixy::session::watch;

namespace {

using ::fixy::check::expect_dies;
using ::fixy::check::pass;

struct LeftWire {
    int words = 0;
};
struct RightWire {
    int words = 0;
};

using Once = s::Send<int, s::End>;

// The text of each claim that fills the table.  A claim takes its text as a
// template argument, so the text is an object of static storage.
constexpr ::foundation::core::TextView kFillerText{"a record that fills the table"};

// The text of the refusal of a channel with no record for an end.
constexpr ::fixy::TextView kNoRecord{"the watch has no free record for an end of a channel"};

// The records that the claims of a full table took, in their order.
using Records = ::fixy::FixedList<watch::endpoint_id, watch::endpoint_capacity>;

// Claims records until the table gives none, and keeps each record that a
// claim took.  Complexity: linear in the capacity of the table.
void fill_the_table(Records& records) noexcept {
    ::foundation::core::Site const site{};
    for (;;) {
        watch::endpoint_id const endpoint =
            watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet);
        if (endpoint == watch::endpoint_id::none) return;
        static_cast<void>(records.append(endpoint).expect("the list holds each record of the table"));
    }
}

// A full table gives the test channel no record.  A rewind of one end of such
// a channel would pass its precondition and leave the peer at End, so the
// mint ends the process.  Each handle of the body is closed or detached, so
// a mint that accepts the full table lets the child exit with the code 0.
void test_channel_on_a_full_table_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            Records records{};
            fill_the_table(records);
            auto [left_end, right_end] = s::mint_test_channel<s::End>(test, LeftWire{}, RightWire{});
            auto rewound = s::HandleFactory::rewind<Once, void>(std::move(left_end));
            std::move(rewound).detach(s::detach_reason::TestInstrumentation{});
            static_cast<void>(std::move(right_end).close());
        },
        kNoRecord);
    pass(test, "  test_channel_on_a_full_table_is_refused: PASSED\n");
}

// The table fills after the mint of a channel, so the rewind of the channel
// finds no record for its two new ends.  A later rewind of one rewound end
// alone would pass its precondition, so the rewind of the channel ends the
// process.
void rewind_of_a_channel_on_a_full_table_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            auto [left_end, right_end] = s::mint_test_channel<s::End>(test, LeftWire{}, RightWire{});
            Records records{};
            fill_the_table(records);
            auto [left_again, right_again] =
                s::HandleFactory::rewind_channel<s::End, void>(std::move(left_end), std::move(right_end));
            auto rewound = s::HandleFactory::rewind<Once, void>(std::move(left_again));
            std::move(rewound).detach(s::detach_reason::TestInstrumentation{});
            static_cast<void>(std::move(right_again).close());
        },
        kNoRecord);
    pass(test, "  rewind_of_a_channel_on_a_full_table_is_refused: PASSED\n");
}

// Releases each record that the list keeps.
void release_each_record(Records const& records) noexcept {
    for (watch::endpoint_id const endpoint : records) {
        watch::release(endpoint);
    }
}

// The count of the claimed records stops at the capacity.  A test door puts
// the count at the last value of its word while each record is live.  The
// next two claims give no record.  A count that wraps would give the second
// claim record 1, which a session holds, and walks of the table would stop
// after record 1.  The registry of the watch is the door: no public door
// writes the count.
void claim_count_does_not_wrap(::fixy::TestRunnerCtx const& test) {
    Records records{};
    fill_the_table(records);
    watch::detail::g_registry.next_unused.store_release(~std::uint32_t{0});
    ::foundation::core::Site const site{};
    bool const is_first_refused =
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet)
        == watch::endpoint_id::none;
    bool const is_second_refused =
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet)
        == watch::endpoint_id::none;
    std::uint32_t const live = watch::live_count();
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, records.size() == watch::endpoint_capacity && "the table did not fill");
    CRUCIBLE_TEST_ASSERT(test, is_first_refused && is_second_refused && "a claim on a full table took a record");
    CRUCIBLE_TEST_ASSERT(test, live == watch::endpoint_capacity && "a walk of the table missed live records");
    pass(test, "  claim_count_does_not_wrap: PASSED\n");
}

// The text that a child of a fork prints after it took a record.
constexpr ::fixy::TextView kChildClaimed{"the child of a fork took a record"};

// The hook of a fork forgets each record of the parent in the child, so the
// child takes the records again, also when the parent held each record.  The
// child ends with a report after a claim that took a record.  A claim that
// gives no record lets the child exit with the code 0, and the test fails.
void child_of_a_fork_takes_records_again(::fixy::TestRunnerCtx const& test) {
    static_cast<void>(watch::mint_watch_hooks(::fixy::ColdInitCtx{::foundation::effects::testing::init()}));
    Records records{};
    fill_the_table(records);
    expect_dies(
        test,
        [] noexcept {
            ::foundation::core::Site const site{};
            if (watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet)
                != watch::endpoint_id::none) {
                ::fixy::fatal("the child of a fork took a record");
            }
        },
        kChildClaimed);
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, records.size() == watch::endpoint_capacity && "the table did not fill");
    pass(test, "  child_of_a_fork_takes_records_again: PASSED\n");
}

}  // namespace

int main() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    test_channel_on_a_full_table_is_refused(test);
    rewind_of_a_channel_on_a_full_table_is_refused(test);
    claim_count_does_not_wrap(test);
    child_of_a_fork_takes_records_again(test);
    return 0;
}
