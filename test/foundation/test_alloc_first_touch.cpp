// The placement of the pages of the owners of the base (the balancing of
// foundation/os/PageSource.h).
//
//   - A PageBox, a PageArray and a ReservedRing hold the policy first_touch from
//     their mint on, as the kernel tells it for the first and the last byte.  A box
//     that takes a span of the cache holds it too.
//   - A bind of a reservation gives first_touch.  The policy stays after a decommit
//     and after the next touch of a page.
//   - A child of a fork reads the same policy for the objects of its parent.
//   - A kernel with no NUMA and a filter of the system calls refuse the bind.  Each
//     mint then gives its object as before, and the range has no policy of its own.
//
// The policy of a range tells nothing about the count of the nodes, so each case holds on
// a host with one node too.  A kernel with no NUMA serves no policy, and the test then
// runs the refused cases alone.

#include <foundation/alloc/PageOwners.h>
#include <foundation/alloc/ReservedRing.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "limited_child.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::numa::RangePolicyKind;

// The exit code of a child on a host that refuses a filter of its system calls.
constexpr std::uint8_t kNoFilter = 4;

constexpr std::size_t kWords = 4096;
constexpr std::uint64_t kStamp = 0x5A5A;
using Words = ::fixy::FixedArray<std::uint64_t, kWords>;

// The one class that reaches the bytes of its ring.
class RingOwner final {
public:
    explicit RingOwner(TestRunnerCtx const& test) noexcept
        : ring_{alloc::mint_reserved_ring<std::uint64_t, RingOwner>(test.cap().alloc, alloc::RingRecords{kWords},
                                                                    alloc::RingRecords{kWords / 4})
                    .expect("the host reserves and commits a small ring")} {}

    [[nodiscard]] ::fixy::View<std::uint8_t> storage() & noexcept { return ring_.storage(); }

private:
    alloc::ReservedRing<std::uint64_t, RingOwner> ring_;
};

[[nodiscard]] alloc::PageBox<Words> box_or_end(TestRunnerCtx const& test) noexcept {
    return alloc::mint_page_box<Words>(test.cap().alloc, os::ReserveAlignment::page, alloc::value_init_build<Words>)
        .expect("the host maps a box");
}

[[nodiscard]] alloc::PageArray<std::uint64_t, kWords> array_or_end(TestRunnerCtx const& test) noexcept {
    return alloc::mint_zero_page_array<std::uint64_t, kWords>(test.cap().alloc, os::ReserveAlignment::page)
        .expect("the host maps an array");
}

// The kind of the policy that the kernel holds for the bytes, or none when it holds a policy with a
// node or refuses the read.
[[nodiscard]] ::fixy::Option<RangePolicyKind> policy_of(TestRunnerCtx const& test,
                                                        ::fixy::View<std::uint8_t> bytes) noexcept {
    return ::fixy::numa::read_range_memory_policy(test, bytes)
        .match(
            [](::fixy::numa::RangeMemoryPolicy policy) noexcept {
                return policy.nodes.is_empty() ? ::fixy::some(policy.kind)
                                               : ::fixy::Option<RangePolicyKind>{::fixy::none};
            },
            [](::fixy::numa::RangePolicyRefusal) noexcept { return ::fixy::Option<RangePolicyKind>{::fixy::none}; });
}

[[nodiscard]] bool has_policy(TestRunnerCtx const& test, ::fixy::View<std::uint8_t> bytes,
                              RangePolicyKind kind) noexcept {
    return policy_of(test, bytes) == ::fixy::some(kind);
}

void test_owners_hold_the_policy(TestRunnerCtx const& test) {
    RingOwner ring{test};
    CRUCIBLE_TEST_ASSERT(test, has_policy(test, ring.storage(), RangePolicyKind::first_touch));
    alloc::PageArray<std::uint64_t, kWords> array = array_or_end(test);
    CRUCIBLE_TEST_ASSERT(test, has_policy(test, array.storage(), RangePolicyKind::first_touch));
    // The second box takes the span of the first one when the kernel put that span on the node of
    // the thread, and it maps a new one in each other case.
    for (int turn = 0; turn < 2; ++turn) {
        alloc::PageBox<Words> box = box_or_end(test);
        CRUCIBLE_TEST_ASSERT(test, has_policy(test, box.storage(), RangePolicyKind::first_touch));
    }
    ::fixy::check::pass(test, "a ring, an array and a box hold the policy first_touch from their mint on\n");
}

void test_policy_stays_after_a_decommit(TestRunnerCtx const& test) {
    os::Reservation range = os::reserve(::fixy::ByteCount{kWords * sizeof(std::uint64_t)}, os::ReserveAlignment::page)
                                .expect("the host reserves a small range");
    CRUCIBLE_TEST_ASSERT(test, range.bind(range.whole(), os::Placement::first_touch()) == os::Placement::first_touch());
    os::CommittedRange const committed = range.commit(range.whole()).expect("the host commits a small range");
    ::fixy::fill(range.bytes_of(committed), std::uint8_t{0x5A});
    CRUCIBLE_TEST_ASSERT(test, range.decommit(committed, os::PurgeKind::dont_need).is_ok());
    CRUCIBLE_TEST_ASSERT(test, has_policy(test, range.bytes_of(committed), RangePolicyKind::first_touch));
    ::fixy::fill(range.bytes_of(committed), std::uint8_t{0x5A});
    CRUCIBLE_TEST_ASSERT(test, has_policy(test, range.bytes_of(committed), RangePolicyKind::first_touch));
    ::fixy::check::pass(test, "a decommit and the next touch keep the policy of a range\n");
}

void test_child_of_a_fork_holds_the_policy(TestRunnerCtx const& test) {
    RingOwner ring{test};
    alloc::PageBox<Words> box = box_or_end(test);
    box->set(::fixy::index<0>(), kStamp);
    auto const body = [&test, &ring, &box] noexcept {
        CRUCIBLE_TEST_ASSERT(test, has_policy(test, ring.storage(), RangePolicyKind::first_touch));
        CRUCIBLE_TEST_ASSERT(test, has_policy(test, box.storage(), RangePolicyKind::first_touch));
        CRUCIBLE_TEST_ASSERT(test, box->at(::fixy::index<0>()) == kStamp);
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a child of a fork holds the policy of the pages of its parent\n");
}

// Each mint under a filter that gives the error to each mbind.  The child minted nothing before, but
// the cache can hold a span of its parent, which has the policy already.  So the box and the array
// have a size that no other case has.
void test_refused_bind_changes_nothing(TestRunnerCtx const& test, os::Errno refusal) {
    constexpr std::size_t kOtherWords = 3 * kWords;
    using OtherWords = ::fixy::FixedArray<std::uint64_t, kOtherWords>;
    auto const body = [&test, refusal] noexcept {
        bool const is_filtered = ::crucible::test::filter_call(
            {.call = ::crucible::test::FilteredSyscall::mbind, .mask = 0, .error = ::fixy::some(refusal)});
        if (!is_filtered) fp::exit_now(test, kNoFilter);
        // A kernel with no NUMA refuses the read of a policy too.
        auto const has_none = [&test](::fixy::View<std::uint8_t> bytes) noexcept {
            ::fixy::Option<RangePolicyKind> const found = policy_of(test, bytes);
            return found.is_none() || found == ::fixy::some(RangePolicyKind::follows_thread);
        };
        RingOwner ring{test};
        CRUCIBLE_TEST_ASSERT(test, has_none(ring.storage()));
        ::fixy::fill(ring.storage(), std::uint8_t{0x5A});
        auto array =
            alloc::mint_zero_page_array<std::uint64_t, kOtherWords>(test.cap().alloc, os::ReserveAlignment::page)
                .expect("a refused bind refuses no array");
        CRUCIBLE_TEST_ASSERT(test, has_none(array.storage()) && array.at(::fixy::index<kOtherWords - 1>()) == 0);
        auto box = alloc::mint_page_box<OtherWords>(test.cap().alloc, os::ReserveAlignment::page,
                                                    alloc::value_init_build<OtherWords>)
                       .expect("a refused bind refuses no box");
        CRUCIBLE_TEST_ASSERT(test, has_none(box.storage()) && box->at(::fixy::index<kOtherWords - 1>()) == 0);
        os::Reservation range = os::reserve(::fixy::ByteCount{std::size_t{1}}, os::ReserveAlignment::page)
                                    .expect("the host reserves a page");
        CRUCIBLE_TEST_ASSERT(test, range.bind(range.whole(), os::Placement::first_touch()) == os::Placement::unknown());
    };
    fp::ChildReport const report =
        fp::wait(fp::spawn_child(test, body).expect("the test starts a child")).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    ::crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "a refused bind leaves each owner as it is\n");
}

// True when the kernel tells the policy of a range that no bind reached.  So a bind that the door
// gets wrong turns the test red, and it skips no case.
[[nodiscard]] bool serves_policies(TestRunnerCtx const& test) noexcept {
    os::Reservation range =
        os::reserve(::fixy::ByteCount{std::size_t{1}}, os::ReserveAlignment::page).expect("the host reserves a page");
    os::CommittedRange const committed = range.commit(range.whole()).expect("the host commits a page");
    return has_policy(test, range.bytes_of(committed), RangePolicyKind::follows_thread);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    if (serves_policies(test)) {
        test_owners_hold_the_policy(test);
        test_policy_stays_after_a_decommit(test);
        test_child_of_a_fork_holds_the_policy(test);
    } else {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the kernel serves no policy of a range\n");
    }
    // A filter of the system calls gives eperm, and a kernel with no NUMA gives enosys.
    test_refused_bind_changes_nothing(test, os::Errno::eperm);
    test_refused_bind_changes_nothing(test, os::Errno::enosys);
    return 0;
}
