// The memory policy that the C entries of libcrucible_vessel.so give the recording thread (crucible_read_memory_policy of
// vessel_api.h).
//
//   - The create of a Vigil gives its thread MPOL_LOCAL, and the end of its last Vigil gives the default policy back.
//     With two Vigils, the end of the first one leaves the policy to the second one.
//   - A release of the Vigil gives the policy back.  The next hold gives none, also not on the same thread.
//   - A thread that ends the Vigil of another thread keeps its own policy.
//   - A policy of the program stays, and the word names it.
//   - A refusal of the kernel is no error: the Vigil records, and the word names the refusal.
//   - The word of a Vigil that ended is stale.
//
// On a host with one memory node, the word is ONE_NODE, and no entry changes a policy.

#include "../vessel/torch/vessel_api.h"
#include "filtered_call.h"
#include "memory_policy_probe.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <utility>

namespace {

using ::crucible::test::has_memory_policy;
using ::crucible::test::prefer_first_node;
using ::fixy::numa::ThreadPolicyKind;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

constexpr std::uint64_t kSchema = 0x5CA1E0001ULL;

constexpr CrucibleConfiguration kConfiguration{
    .version = CRUCIBLE_CONFIGURATION_VERSION,
    .size = sizeof(CrucibleConfiguration),
    .perf_reports = CRUCIBLE_PERF_REPORTS_NONE,
    .tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH,
    .memory_helper = CRUCIBLE_MEMORY_HELPER_AUTOMATIC,
    .pad0 = 0,
    .pmu_period_hardware = 0,
    .pmu_period_dynamic = 0,
    .pmu_period_software = 0,
    .recording_pause_ms = 10000,
    .host_profiles = nullptr,
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[policy-of-recording-thread]: the case calls the entries of the vessel library as a C caller does, and reads the policy that they leave")
namespace {
[[nodiscard]] std::uint32_t create_into(CrucibleHandle& handle) noexcept {
    return crucible_create(0, &kConfiguration, &handle);
}
[[nodiscard]] std::uint32_t read_into(CrucibleHandle handle, std::uint32_t& word) noexcept {
    return crucible_read_memory_policy(handle, &word);
}
[[nodiscard]] std::uint32_t destroy(CrucibleHandle handle) noexcept { return crucible_destroy(handle); }
[[nodiscard]] std::uint32_t release_claim(CrucibleHandle handle) noexcept { return crucible_release_claim(handle); }
[[nodiscard]] CrucibleDispatchResult record_op(CrucibleHandle handle) noexcept {
    return crucible_dispatch_op(handle, kSchema, 0, 0, nullptr, 0);
}
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] CrucibleHandle create_vigil() noexcept {
    CrucibleHandle handle = 0;
    CRUCIBLE_FATAL_INVARIANT(create_into(handle) == CRUCIBLE_HANDLE_LIVE);
    return handle;
}

void end_vigil(CrucibleHandle handle) noexcept { CRUCIBLE_FATAL_INVARIANT(destroy(handle) == CRUCIBLE_HANDLE_LIVE); }

void release_vigil(CrucibleHandle handle) noexcept {
    CRUCIBLE_FATAL_INVARIANT(release_claim(handle) == CRUCIBLE_HANDLE_LIVE);
}

// The CRUCIBLE_MEMORY_POLICY_* word of the Vigil on the calling thread.
[[nodiscard]] std::uint32_t policy_word_of(CrucibleHandle handle) noexcept {
    std::uint32_t word = 0;
    CRUCIBLE_FATAL_INVARIANT(read_into(handle, word) == CRUCIBLE_HANDLE_LIVE);
    return word;
}

// Runs the body on a new thread, because a policy and a filter belong to their thread.
template <class Body>
void run_on_a_thread(Body body) {
    ::fixy::thread::run_joined(grant_bg(), ::fixy::thread::ThreadOptions{}, std::move(body))
        .expect("the host starts the thread of the case");
}

// True when the host has more than one memory node, so a create changes the policy.
[[nodiscard]] bool changes_policies() noexcept {
    CrucibleHandle const handle = create_vigil();
    std::uint32_t const word = policy_word_of(handle);
    bool const is_one_node = word == CRUCIBLE_MEMORY_POLICY_ONE_NODE;
    CRUCIBLE_FATAL_INVARIANT(is_one_node || word == CRUCIBLE_MEMORY_POLICY_LOCAL);
    CRUCIBLE_FATAL_INVARIANT(has_memory_policy(is_one_node ? ThreadPolicyKind::first_touch : ThreadPolicyKind::local));
    end_vigil(handle);
    CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    return !is_one_node;
}

void the_last_vigil_ends_the_policy() {
    run_on_a_thread([]() noexcept {
        CrucibleHandle const first = create_vigil();
        CrucibleHandle const second = create_vigil();
        CRUCIBLE_FATAL_INVARIANT(policy_word_of(first) == CRUCIBLE_MEMORY_POLICY_LOCAL);
        end_vigil(first);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::local));
        CRUCIBLE_FATAL_INVARIANT(policy_word_of(second) == CRUCIBLE_MEMORY_POLICY_LOCAL);
        std::uint32_t untouched = 7;
        CRUCIBLE_FATAL_INVARIANT(read_into(first, untouched) == CRUCIBLE_HANDLE_STALE && untouched == 7);
        end_vigil(second);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

void a_release_gives_the_policy_back() {
    run_on_a_thread([](auto const& ctx) noexcept {
        CrucibleHandle const handle = create_vigil();
        release_vigil(handle);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
        // The read of the word claims the Vigil again.
        CRUCIBLE_FATAL_INVARIANT(policy_word_of(handle) == CRUCIBLE_MEMORY_POLICY_NOT_JOINED);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
        release_vigil(handle);
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, [handle]() noexcept {
            CRUCIBLE_FATAL_INVARIANT(prefer_first_node());
            CRUCIBLE_FATAL_INVARIANT(policy_word_of(handle) == CRUCIBLE_MEMORY_POLICY_NOT_JOINED);
            end_vigil(handle);
            CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
        }).expect("the host starts the other thread");
    });
}

void a_policy_of_the_program_stays() {
    run_on_a_thread([]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(prefer_first_node());
        CrucibleHandle const handle = create_vigil();
        CRUCIBLE_FATAL_INVARIANT(policy_word_of(handle) == CRUCIBLE_MEMORY_POLICY_OF_PROGRAM);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
        end_vigil(handle);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::preferred));
    });
}

void a_refusal_is_no_error() {
    run_on_a_thread([]() noexcept {
        if (!::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::set_mempolicy,
                                            .mask = 0,
                                            .error = ::fixy::some(::foundation::os::Errno::eperm)}))
            return;
        CrucibleHandle const handle = create_vigil();
        CRUCIBLE_FATAL_INVARIANT(policy_word_of(handle) == CRUCIBLE_MEMORY_POLICY_REFUSED);
        CRUCIBLE_FATAL_INVARIANT(record_op(handle).action == CRUCIBLE_ACTION_RECORD);
        end_vigil(handle);
        CRUCIBLE_FATAL_INVARIANT(has_memory_policy(ThreadPolicyKind::first_touch));
    });
}

}  // namespace

int main() {
    // A run under numactl, or in a container that refuses the calls, has no default policy to test.
    if (!has_memory_policy(ThreadPolicyKind::first_touch)) {
        ::fixy::check::pass(kTest, "test_vessel_memory_policy: [skipped] the thread has no readable default policy\n");
        return 0;
    }
    if (changes_policies()) {
        the_last_vigil_ends_the_policy();
        a_release_gives_the_policy_back();
        a_policy_of_the_program_stays();
        a_refusal_is_no_error();
    }
    ::fixy::check::pass(kTest, "test_vessel_memory_policy: PASSED\n");
    return 0;
}
