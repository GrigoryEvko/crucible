// The order of the steps of a session of a Vigil (session_steps.h), on steps
// that count the live resources and fail at a chosen step.
//
// A failed open leaves nothing behind: for each step of the open that fails
// in turn, the open gives the status of that step and names it, and no Vigil
// stays live and the TLS state is clear.  Such an open also decides nothing
// about the memory of the tensors.  An open with each step gives the
// handle and the eager word, it gives the memory value of its configuration to
// the process one time while it holds its Vigil, and its close ends each
// resource.  A close that
// stops at the end of the Vigil keeps the Vigil, and a second close ends only
// the Vigil.  A
// block with an option bit that has no name or a pad word that is not zero is
// refused, and the open and the close write nothing.

#include "../vessel/torch/session_steps.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The handle and the eager word that the steps give.
constexpr CrucibleHandle kHandle = 0x101;
constexpr uint32_t kEagerWord = 4;

// A step code that no step of a session has, for a block that the entry must
// not write.
constexpr uint8_t kUnwrittenStep = 9;

// The record of the configuration of each block of the test.  The create of
// the steps makes a Vigil only for this record, so a case reads that the open
// gives the record of its block to the create.
constexpr CrucibleConfiguration kConfiguration{
    .version = CRUCIBLE_CONFIGURATION_VERSION,
    .size = sizeof(CrucibleConfiguration),
    .perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES,
    .tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_CRUCIBLE,
    .memory_helper = CRUCIBLE_MEMORY_HELPER_AUTOMATIC,
    .pad0 = 0,
    .pmu_period_hardware = 0,
    .pmu_period_dynamic = 0,
    .pmu_period_software = 0,
    .recording_pause_ms = 10000,
    .host_profiles = nullptr,
};

// The steps of a session in the test.  Each step changes a count of the live
// resources.  The step of the open at fail_at, and the step of the close at
// close_fail_at, give refusal and change nothing.
struct CountingSteps {
    uint8_t fail_at = CRUCIBLE_SESSION_STEP_DONE;
    uint8_t close_fail_at = CRUCIBLE_SESSION_STEP_DONE;
    uint32_t refusal = CRUCIBLE_HANDLE_WRONG_THREAD;
    int live_vigils = 0;
    bool is_mode_set = false;
    bool is_context_set = false;
    // How many times the open gave the memory value of the record to the
    // process on a live Vigil.
    int settled = 0;

    [[nodiscard]] uint32_t status_of(uint8_t step, uint8_t failing_step) const noexcept {
        return step == failing_step ? refusal : uint32_t{CRUCIBLE_HANDLE_LIVE};
    }
    [[nodiscard]] uint32_t read_eager_numerics(uint32_t& eager) noexcept {
        const uint32_t status = status_of(CRUCIBLE_SESSION_STEP_EAGER_NUMERICS, fail_at);
        if (status == CRUCIBLE_HANDLE_LIVE) eager = kEagerWord;
        return status;
    }
    [[nodiscard]] uint32_t create(uint32_t eager, const CrucibleSession& session, CrucibleHandle& handle) noexcept {
        const uint32_t status = status_of(CRUCIBLE_SESSION_STEP_CREATE, fail_at);
        if (status == CRUCIBLE_HANDLE_LIVE && eager == kEagerWord && session.configuration == &kConfiguration) {
            ++live_vigils;
            handle = kHandle;
        }
        return status;
    }
    [[nodiscard]] uint32_t set_record_mode() noexcept {
        const uint32_t status = status_of(CRUCIBLE_SESSION_STEP_TLS_MODE, fail_at);
        if (status == CRUCIBLE_HANDLE_LIVE) is_mode_set = true;
        return status;
    }
    [[nodiscard]] uint32_t set_context(CrucibleHandle handle) noexcept {
        const uint32_t status = status_of(CRUCIBLE_SESSION_STEP_TLS_CONTEXT, fail_at);
        if (status == CRUCIBLE_HANDLE_LIVE && handle == kHandle) is_context_set = true;
        return status;
    }
    void settle_tensor_memory(uint32_t wanted) noexcept {
        if (live_vigils == 1 && wanted == kConfiguration.tensor_memory) ++settled;
    }
    void clear_tls() noexcept {
        is_mode_set = false;
        is_context_set = false;
    }
    [[nodiscard]] uint32_t destroy(CrucibleHandle handle) noexcept {
        const uint32_t status = status_of(CRUCIBLE_SESSION_STEP_DESTROY, close_fail_at);
        if (status == CRUCIBLE_HANDLE_LIVE && handle == kHandle) --live_vigils;
        return status;
    }

    [[nodiscard]] bool holds_nothing() const noexcept { return live_vigils == 0 && !is_mode_set && !is_context_set; }
};

// A block with each option, and a step that no entry writes.
[[nodiscard]] CrucibleSession full_session() noexcept {
    return CrucibleSession{.handle = 0,
                           .eager_numerics = 0,
                           .options = CRUCIBLE_SESSION_OPTION_RECORD,
                           .step = kUnwrittenStep,
                           .pad0 = 0,
                           .configuration = &kConfiguration};
}

// Each step of the open fails in turn.  The open gives the status of that
// step and names it, writes the handle 0, and leaves nothing live.
void test_failed_open_leaves_nothing() {
    for (const uint8_t step :
         ::fixy::FixedArray<uint8_t, 4>{CRUCIBLE_SESSION_STEP_EAGER_NUMERICS, CRUCIBLE_SESSION_STEP_CREATE,
                                        CRUCIBLE_SESSION_STEP_TLS_MODE, CRUCIBLE_SESSION_STEP_TLS_CONTEXT}) {
        CountingSteps steps{.fail_at = step};
        CrucibleSession session = full_session();
        session.handle = kHandle;
        CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::open_session(steps, session) == CRUCIBLE_HANDLE_WRONG_THREAD);
        CRUCIBLE_TEST_ASSERT(kTest, session.step == step);
        CRUCIBLE_TEST_ASSERT(kTest, session.handle == 0);
        CRUCIBLE_TEST_ASSERT(kTest, steps.holds_nothing() && steps.settled == 0);
    }
}

// An open with each step holds one Vigil and the TLS state, and its close
// ends each of them.
void test_open_then_close_ends_each_resource() {
    CountingSteps steps{};
    CrucibleSession session = full_session();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::open_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, session.step == CRUCIBLE_SESSION_STEP_DONE);
    CRUCIBLE_TEST_ASSERT(kTest, session.handle == kHandle && session.eager_numerics == kEagerWord);
    CRUCIBLE_TEST_ASSERT(kTest, steps.live_vigils == 1 && steps.settled == 1);
    CRUCIBLE_TEST_ASSERT(kTest, steps.is_mode_set && steps.is_context_set);

    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, session.step == CRUCIBLE_SESSION_STEP_DONE && session.handle == 0);
    CRUCIBLE_TEST_ASSERT(kTest, steps.holds_nothing());
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, steps.holds_nothing());
}

// An open with no option reads the eager word and creates the Vigil, and it
// sets no TLS state.
void test_open_with_no_option_only_creates() {
    CountingSteps steps{};
    CrucibleSession session{.handle = 0,
                            .eager_numerics = 0,
                            .options = 0,
                            .step = kUnwrittenStep,
                            .pad0 = 0,
                            .configuration = &kConfiguration};
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::open_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, session.handle == kHandle && steps.live_vigils == 1 && steps.settled == 1);
    CRUCIBLE_TEST_ASSERT(kTest, !steps.is_mode_set && !steps.is_context_set);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, steps.holds_nothing());
}

// A close that stops at the end of the Vigil keeps the Vigil and the handle,
// and it clears the TLS state.  A second close ends only the Vigil.
void test_stopped_close_ends_the_rest_once() {
    CountingSteps steps{};
    CrucibleSession session = full_session();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::open_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    steps.close_fail_at = CRUCIBLE_SESSION_STEP_DESTROY;
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_WRONG_THREAD);
    CRUCIBLE_TEST_ASSERT(kTest, session.step == CRUCIBLE_SESSION_STEP_DESTROY && session.handle == kHandle);
    CRUCIBLE_TEST_ASSERT(kTest, steps.live_vigils == 1 && !steps.is_mode_set && !steps.is_context_set);
    steps.close_fail_at = CRUCIBLE_SESSION_STEP_DONE;
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_LIVE);
    CRUCIBLE_TEST_ASSERT(kTest, session.handle == 0 && steps.holds_nothing());
}

// The open and the close refuse the block session, write nothing, and run no
// step.
void check_refused(CrucibleSession session) {
    CountingSteps steps{};
    const CrucibleSession given = session;
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::open_session(steps, session) == CRUCIBLE_HANDLE_REFUSED);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::vessel::close_session(steps, session) == CRUCIBLE_HANDLE_REFUSED);
    CRUCIBLE_TEST_ASSERT(kTest, session.step == given.step && session.handle == given.handle);
    CRUCIBLE_TEST_ASSERT(kTest, session.options == given.options && session.eager_numerics == given.eager_numerics);
    CRUCIBLE_TEST_ASSERT(kTest, steps.holds_nothing());
}

// A block with an option bit that has no name, or with a pad word that is not
// zero, is refused, and the open and the close write nothing.
void test_broken_block_is_refused() {
    CrucibleSession unnamed = full_session();
    unnamed.options = 2;
    check_refused(unnamed);
    CrucibleSession padded = full_session();
    padded.pad0 = 1;
    check_refused(padded);
}

}  // namespace

int main() {
    test_failed_open_leaves_nothing();
    test_open_then_close_ends_each_resource();
    test_open_with_no_option_only_creates();
    test_stopped_close_ends_the_rest_once();
    test_broken_block_is_refused();
    ::fixy::check::pass(kTest, "test_vessel_session_steps: PASS\n");
    return 0;
}
