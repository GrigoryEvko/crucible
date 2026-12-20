// The watch of fixy/session/Watch.h when its table of endpoints is full.
//
// The precondition of the rewind of a channel reads the marks of the records
// of its two ends.  So a channel whose ends can rewind needs a record for each
// end: the mint of a test channel and the rewind of a channel give a refusal
// with the two Resources when the table has no free record, and they start no
// channel that the watch does not see.  A refusal keeps no record that it
// took, also when the table had one free record for the first end.
//
// The count of the records that a claim took stops at the capacity of the
// table, so a claim on a full table gives no record, also when the count
// is at the last value of its word.  A child of a fork forgets the records
// of its parent, and it takes them again.  A key that the child took from
// its parent then changes no record of a session of the child.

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
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
struct RightWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};

// The text of each claim that fills the table.  A claim takes its text as a
// template argument, so the text is an object of static storage.
constexpr ::foundation::core::TextView kFillerText{"a record that fills the table"};

// The records that the claims of a full table took, in their order.
using Records = ::fixy::FixedList<watch::endpoint_id, watch::endpoint_capacity>;

// Claims records until the table gives none, and keeps each record that a
// claim took.  Complexity: linear in the capacity of the table.
void fill_the_table(Records& records) noexcept {
    ::foundation::core::Site const site{};
    for (;;) {
        watch::endpoint_id const endpoint =
            watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet);
        if (!watch::names_a_record(endpoint)) return;
        static_cast<void>(records.append(endpoint).expect("the list holds each record of the table"));
    }
}

// Releases each record that the list keeps.
void release_each_record(Records const& records) noexcept {
    for (watch::endpoint_id const endpoint : records) {
        watch::release(endpoint);
    }
}

// True when the refusal gives back the two Resources of the call: their
// words are the words that the caller gave.
template <typename Refusal>
[[nodiscard]] bool gives_back_the_resources(Refusal refusal, int left_words, int right_words) noexcept {
    auto [left, right] = std::move(refusal).take_resources();
    return left.words == left_words && right.words == right_words;
}

// A full table gives the test channel no record.  A later rewind of the
// channel would find two marks that name no peer and refuse a correct pair,
// so the mint gives the refusal with the two Resources, and it takes no
// record.
void test_channel_on_a_full_table_is_refused(::fixy::TestRunnerCtx const& test) {
    Records records{};
    fill_the_table(records);
    std::uint32_t const live_before = watch::live_count();
    const bool is_refused =
        s::mint_test_channel<s::End>(test, LeftWire{3}, RightWire{4})
            .match(
                [](auto ends) noexcept {
                    static_cast<void>(std::move(ends.self).close());
                    static_cast<void>(std::move(ends.peer).close());
                    return false;
                },
                [](auto refusal) noexcept { return gives_back_the_resources(std::move(refusal), 3, 4); });
    std::uint32_t const live_after = watch::live_count();
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, is_refused && "a test channel on a full table started");
    CRUCIBLE_TEST_ASSERT(test, live_before == live_after && "a refused test channel kept a record");
    pass(test, "  test_channel_on_a_full_table_is_refused: PASSED\n");
}

// The table has one free record.  The mint of a test channel takes it for
// the first end and finds none for the second.  The refusal releases the one
// record that the mint took, so the count of the live records stays, and a
// later claim takes the free record again.
void test_channel_with_one_free_record_is_refused(::fixy::TestRunnerCtx const& test) {
    Records records{};
    fill_the_table(records);
    watch::release(records.take_last().expect("the full table holds records"));
    std::uint32_t const live_before = watch::live_count();
    const bool is_refused =
        s::mint_test_channel<s::End>(test, LeftWire{5}, RightWire{6})
            .match(
                [](auto ends) noexcept {
                    static_cast<void>(std::move(ends.self).close());
                    static_cast<void>(std::move(ends.peer).close());
                    return false;
                },
                [](auto refusal) noexcept { return gives_back_the_resources(std::move(refusal), 5, 6); });
    std::uint32_t const live_after = watch::live_count();
    ::foundation::core::Site const site{};
    watch::endpoint_id const again =
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet);
    const bool is_free_again = watch::names_a_record(again);
    watch::release(again);
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, is_refused && "a test channel with one free record started");
    CRUCIBLE_TEST_ASSERT(test, live_before == live_after && "a refused test channel kept the record that it took");
    CRUCIBLE_TEST_ASSERT(test, is_free_again && "the record that a refused channel took stayed claimed");
    pass(test, "  test_channel_with_one_free_record_is_refused: PASSED\n");
}

// The table fills after the mint of a channel, so the rewind of the channel
// finds no record for its two new ends.  A later rewind of the rewound
// channel would refuse the correct pair, so the rewind gives the refusal
// with the two Resources of the closed ends, and it takes no record.
void rewind_of_a_channel_on_a_full_table_is_refused(::fixy::TestRunnerCtx const& test) {
    auto [left_end, right_end] =
        s::mint_test_channel<s::End>(test, LeftWire{7}, RightWire{8}).expect("the watch has a record for each end");
    Records records{};
    fill_the_table(records);
    std::uint32_t const live_before = watch::live_count();
    const bool is_refused =
        s::HandleFactory::rewind_channel<s::End, void>(std::move(left_end), std::move(right_end))
            .match(
                [](auto ends) noexcept {
                    static_cast<void>(std::move(ends.rewound).close());
                    static_cast<void>(std::move(ends.peer_rewound).close());
                    return false;
                },
                [](auto refusal) noexcept { return gives_back_the_resources(std::move(refusal), 7, 8); });
    std::uint32_t const live_after = watch::live_count();
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, is_refused && "a rewind on a full table started a channel");
    CRUCIBLE_TEST_ASSERT(test, live_before == live_after && "a refused rewind kept a record");
    pass(test, "  rewind_of_a_channel_on_a_full_table_is_refused: PASSED\n");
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
    bool const is_first_refused = !watch::names_a_record(
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet));
    bool const is_second_refused = !watch::names_a_record(
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet));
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
            if (watch::names_a_record(
                    watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet))) {
                ::fixy::fatal("the child of a fork took a record");
            }
        },
        kChildClaimed);
    release_each_record(records);
    CRUCIBLE_TEST_ASSERT(test, records.size() == watch::endpoint_capacity && "the table did not fill");
    pass(test, "  child_of_a_fork_takes_records_again: PASSED\n");
}

// The text that a child of a fork prints when an inherited key changed no
// record of a session of the child.
constexpr ::fixy::TextView kInheritedKeyIdle{"the inherited key changed no record of the child"};

// A handle that a child of a fork took from its parent keeps the key of a
// session of the parent.  The hook of the fork ends that session in the
// child, so the key matches no record of the child, also a record at the
// same index.  The child claims records until one has the index of the key.
// The release, the note of a holder and a wait of the key then change no
// record of the child: the session at that index stays live and keeps no
// holder, the next claim takes a different record, and the thread waits on
// nothing.  The child ends with a report after the checks pass.  A check
// that fails ends the child with a different report, and the test fails.
void inherited_key_changes_no_record_of_the_child(::fixy::TestRunnerCtx const& test) {
    static_cast<void>(watch::mint_watch_hooks(::fixy::ColdInitCtx{::foundation::effects::testing::init()}));
    ::foundation::core::Site const site{};
    watch::endpoint_id const inherited =
        watch::claim<kFillerText>(site, watch::priority::lowest, watch::holder_on_claim::none_yet);
    CRUCIBLE_TEST_ASSERT(test, watch::names_a_record(inherited) && "the parent took no record");
    expect_dies(
        test,
        [inherited] noexcept {
            ::foundation::core::Site const child_site{};
            watch::endpoint_id own = watch::endpoint_id::none;
            for (;;) {
                watch::endpoint_id const taken =
                    watch::claim<kFillerText>(child_site, watch::priority::lowest, watch::holder_on_claim::none_yet);
                if (!watch::names_a_record(taken)) {
                    ::fixy::fatal("no record of the child has the index of the inherited key");
                }
                if (watch::record_index(taken) == watch::record_index(inherited)) {
                    own = taken;
                    break;
                }
            }
            watch::release(inherited);
            if (!watch::is_live(own)) ::fixy::fatal("the release of an inherited key ended a session of the child");
            watch::endpoint_id const next =
                watch::claim<kFillerText>(child_site, watch::priority::lowest, watch::holder_on_claim::none_yet);
            if (watch::record_index(next) == watch::record_index(own)) {
                ::fixy::fatal("two live sessions of the child share one record");
            }
            static_cast<void>(watch::note_holder(inherited));
            if (watch::detail::read_owner_(watch::record_index(own)) != 0) {
                ::fixy::fatal("the note of a holder of an inherited key named a holder of a session of the child");
            }
            {
                watch::wait_scope const wait{inherited};
                std::uint64_t const self = watch::detail::owner_token();
                if (watch::detail::with_thread_(watch::detail::index_of(self),
                                                [](watch::detail::thread_record const& thread) noexcept {
                                                    return thread.blocked_on.load_acquire();
                                                })
                    != 0) {
                    ::fixy::fatal("a wait of an inherited key waits on a record of the child");
                }
            }
            ::fixy::fatal("the inherited key changed no record of the child");
        },
        kInheritedKeyIdle);
    watch::release(inherited);
    pass(test, "  inherited_key_changes_no_record_of_the_child: PASSED\n");
}

}  // namespace

int main() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    test_channel_on_a_full_table_is_refused(test);
    test_channel_with_one_free_record_is_refused(test);
    rewind_of_a_channel_on_a_full_table_is_refused(test);
    claim_count_does_not_wrap(test);
    child_of_a_fork_takes_records_again(test);
    inherited_key_changes_no_record_of_the_child(test);
    return 0;
}
