// A host that refuses a thread of the background pipeline to crucible_create (vessel_api.h).
//
// The start of a Vigil makes five threads.  The caller starts the pipeline thread, and the pipeline thread starts one
// for each of the four stages.  This program defines pthread_create, so each start of libcrucible_vessel.so goes
// through it.  A case names one of the five starts, and the definition refuses it with EAGAIN, as the C library does
// when the host has no thread left.
//
//   - Each refused start gives NO_THREAD and writes no handle.  The next create works.
//   - A pipeline thread that ends before it tells an outcome gives NO_THREAD too, so the create returns.
//   - After 100 refused creates, the process has the threads and the descriptors of before, and no refusal leaves a
//     mapping behind.
//   - A Vigil that a mint gives in place cannot give an error, so that mint ends the process with its text.
//   - On a host with two memory nodes, a create has its memory policy before its first start, and a refused create
//     leaves the default policy.
//   - A helper value with no name and a pad word that is not zero give REFUSED.  test_vessel_c_entries has the records
//     of older versions.
//   - A create gives the setting of the memory helper of its record to the process, and it keeps the setting after the
//     end of the Vigil.  With OFF, it also ends a helper that runs.  Each other case runs with no helper, because the
//     helper is one start more, at a time that no case knows.

#include "../vessel/torch/vessel_api.h"
#include "memory_policy_probe.h"
#include "threads_at_rest.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/MemoryHelper.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The threads that one create starts.
constexpr std::uint32_t kStartsOfOneCreate = 5;

// What happens at the start of the case.
enum class AtTheStart : std::uint8_t {
    refuse,
    end_the_starter,
};

// The starts up to the one of the case, which counts too, or zero for no case.  A create makes its starts one after
// the other, so one thread at a time counts.
constinit ::fixy::Atomic<std::uint32_t> starts_to_the_case{0};
constinit ::fixy::Atomic<AtTheStart> at_the_start{AtTheStart::refuse};

// The starts of a thread with MPOL_LOCAL, and the starts of a thread with another policy.
constinit ::fixy::Atomic<std::uint32_t> starts_with_the_policy{0};
constinit ::fixy::Atomic<std::uint32_t> starts_with_no_policy{0};

// Counts one start.  True for the start of the case.
[[nodiscard]] bool is_start_of_the_case() noexcept {
    bool const has_policy = crucible::test::has_memory_policy(::fixy::numa::ThreadPolicyKind::local);
    static_cast<void>((has_policy ? starts_with_the_policy : starts_with_no_policy).fetch_add_acq_rel(1));
    std::uint32_t const left = starts_to_the_case.load_acquire();
    if (left == 0) return false;
    starts_to_the_case.store_release(left - 1);
    return left == 1;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[refused-thread-start]: a definition of pthread_create in the program refuses one start of a library, as the C library does with no thread left")
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>

extern "C" [[gnu::visibility("default")]] int pthread_create(pthread_t* thread, pthread_attr_t const* attributes,
                                                             void* (*routine)(void*), void* argument) noexcept {
    if (is_start_of_the_case()) {
        if (at_the_start.load_acquire() == AtTheStart::end_the_starter) ::pthread_exit(nullptr);
        return EAGAIN;
    }
    using Create = int (*)(pthread_t*, pthread_attr_t const*, void* (*)(void*), void*) noexcept;
    static Create const next = __builtin_bit_cast(Create, ::dlsym(RTLD_NEXT, "pthread_create"));
    return next(thread, attributes, routine, argument);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] constexpr CrucibleConfiguration configuration_with(std::uint32_t memory_helper) noexcept {
    return CrucibleConfiguration{
        .version = CRUCIBLE_CONFIGURATION_VERSION,
        .size = sizeof(CrucibleConfiguration),
        .perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES,
        .tensor_memory = CRUCIBLE_TENSOR_MEMORY_OF_PYTORCH,
        .memory_helper = memory_helper,
        .pad0 = 0,
        .pmu_period_hardware = 0,
        .pmu_period_dynamic = 0,
        .pmu_period_software = 0,
        .recording_pause_ms = 10000,
        .host_profiles = nullptr,
    };
}
constexpr CrucibleConfiguration kWithNoHelper = configuration_with(CRUCIBLE_MEMORY_HELPER_OFF);
constexpr CrucibleConfiguration kWithHelper = configuration_with(CRUCIBLE_MEMORY_HELPER_ON);
constexpr CrucibleConfiguration kWithAutomaticHelper = configuration_with(CRUCIBLE_MEMORY_HELPER_AUTOMATIC);

// The status and the handle of one create.
struct Created {
    std::uint32_t status = CRUCIBLE_HANDLE_LIVE;
    // The bytes before the handle, so the record holds no padding byte.
    std::uint32_t rest_word = 0;
    CrucibleHandle handle = 0;
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[refused-create]: the case calls the create and the destroy of the vessel library as a C caller does")
namespace {
[[nodiscard]] std::uint32_t create_into(CrucibleHandle& handle, CrucibleConfiguration const& configuration) noexcept {
    return crucible_create(0, &configuration, &handle);
}
[[nodiscard]] std::uint32_t destroy_vigil(CrucibleHandle handle) noexcept { return crucible_destroy(handle); }
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] Created create_vigil(CrucibleConfiguration const& configuration) noexcept {
    Created created{};
    created.status = create_into(created.handle, configuration);
    return created;
}

// The create of a program whose host has a thread for each start, and the end of its Vigil.
void create_and_destroy(CrucibleConfiguration const& configuration = kWithNoHelper) noexcept {
    Created const created = create_vigil(configuration);
    CRUCIBLE_TEST_ASSERT(kTest, created.status == CRUCIBLE_HANDLE_LIVE && created.handle != 0);
    CRUCIBLE_TEST_ASSERT(kTest, destroy_vigil(created.handle) == CRUCIBLE_HANDLE_LIVE);
}

// One create whose start of that number meets the case.
void create_with_no_thread(std::uint32_t start, AtTheStart action) noexcept {
    at_the_start.store_release(action);
    starts_to_the_case.store_release(start);
    Created const created = create_vigil(kWithNoHelper);
    CRUCIBLE_TEST_ASSERT(kTest, created.status == CRUCIBLE_HANDLE_NO_THREAD && created.handle == 0);
    // The create met the start of the case, and it made no start after it.
    CRUCIBLE_TEST_ASSERT(kTest, starts_to_the_case.load_acquire() == 0);
}

void each_refused_start_gives_no_vigil() {
    for (std::uint32_t start = 1; start <= kStartsOfOneCreate; ++start) {
        create_with_no_thread(start, AtTheStart::refuse);
        create_and_destroy();
    }
    ::fixy::check::pass(kTest, "  each_refused_start_gives_no_vigil: PASSED\n");
}

// The pipeline thread makes the second start, so it ends there with no word to the create.
void a_lost_pipeline_thread_ends_the_wait() {
    create_with_no_thread(2, AtTheStart::end_the_starter);
    create_and_destroy();
    ::fixy::check::pass(kTest, "  a_lost_pipeline_thread_ends_the_wait: PASSED\n");
}

// The text of /proc/self/maps.  The buffer is static, so a read adds no mapping.
constexpr std::size_t kMapsBytes = std::size_t{4} << 20;
constinit ::foundation::core::FixedText<kMapsBytes> maps_text{};

// The mappings of the process: the lines of the text.  Complexity: O(n) in the bytes of the text.
[[nodiscard]] std::uint64_t count_mappings() noexcept {
    ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/maps", maps_text)
        .expect("the test reads the mappings of its process");
    std::uint64_t lines = 0;
    for (char const character : maps_text.view())
        lines += character == '\n' ? 1U : 0U;
    CRUCIBLE_TEST_ASSERT(kTest, lines > 0);
    return lines;
}

void refused_creates_leave_nothing_behind(crucible::test::ThreadsAtRest const& at_rest) {
    constexpr std::uint32_t kRounds = 20;
    auto const refuse_each_start = [](std::uint32_t rounds) noexcept {
        for (std::uint32_t round = 0; round < rounds; ++round)
            for (std::uint32_t start = 1; start <= kStartsOfOneCreate; ++start)
                create_with_no_thread(start, AtTheStart::refuse);
    };
    // The first creates fill the caches of the C library and of the allocator.
    refuse_each_start(kRounds);
    at_rest.wait_until_reached();
    std::uint64_t const descriptors = crucible::test::count_entries("/proc/self/fd");
    std::uint64_t const mappings = count_mappings();
    refuse_each_start(kRounds);
    at_rest.wait_until_reached();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::count_entries("/proc/self/fd") == descriptors);
    // An allocator can map one more range at each time.  A mapping that one of the five refusals leaves behind gives
    // kRounds more.
    std::uint64_t const mappings_after = count_mappings();
    if (mappings_after >= mappings + kRounds) {
        ::foundation::core::fatal("the process had {} mappings before the refused creates, and it has {} after them",
                                  mappings, mappings_after);
    }
    ::fixy::check::pass(kTest, "  refused_creates_leave_nothing_behind: PASSED\n");
}

// The policy comes before the first start, so no system call of it stands between the start of the pipeline and the return
// of the create.
void a_create_has_its_policy_before_its_first_start() {
    using ::fixy::numa::ThreadPolicyKind;
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    bool const has_two_nodes = ::fixy::numa::read_allowed_numa_nodes(startup).is_ok_and(
        [](::fixy::NumaNodeSet const& nodes) noexcept { return nodes.size() > 1; });
    if (!has_two_nodes || !crucible::test::has_memory_policy(ThreadPolicyKind::first_touch)) {
        ::fixy::check::pass(kTest, "  a_create_has_its_policy_before_its_first_start: [skipped] one memory node, or a "
                                   "policy of the program\n");
        return;
    }
    starts_with_the_policy.store_release(0);
    starts_with_no_policy.store_release(0);
    create_and_destroy();
    CRUCIBLE_TEST_ASSERT(kTest, starts_with_the_policy.load_acquire() == kStartsOfOneCreate);
    CRUCIBLE_TEST_ASSERT(kTest, starts_with_no_policy.load_acquire() == 0);
    for (std::uint32_t start = 1; start <= kStartsOfOneCreate; ++start) {
        create_with_no_thread(start, AtTheStart::refuse);
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::has_memory_policy(ThreadPolicyKind::first_touch));
    }
    ::fixy::check::pass(kTest, "  a_create_has_its_policy_before_its_first_start: PASSED\n");
}

void a_mint_in_place_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            at_the_start.store_release(AtTheStart::refuse);
            starts_to_the_case.store_release(1);
            ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
            [[maybe_unused]] crucible::Vigil const vigil = crucible::mint_vigil(startup, crucible::Vigil::Config{});
        },
        "the host refused a thread of the background pipeline with the error eagain");
    ::fixy::check::pass(kTest, "  a_mint_in_place_ends_the_process: PASSED\n");
}

void a_word_with_no_meaning_is_refused() {
    CRUCIBLE_TEST_ASSERT(kTest, create_vigil(configuration_with(CRUCIBLE_MEMORY_HELPER_AUTOMATIC + 1)).status
                                    == CRUCIBLE_HANDLE_REFUSED);
    CrucibleConfiguration with_pad = kWithNoHelper;
    with_pad.pad0 = 1;
    CRUCIBLE_TEST_ASSERT(kTest, create_vigil(with_pad).status == CRUCIBLE_HANDLE_REFUSED);
    ::fixy::check::pass(kTest, "  a_word_with_no_meaning_is_refused: PASSED\n");
}

// A span of the test.  The first take of a size maps it, and the test writes no byte of it, so it then takes address
// space only.
[[nodiscard]] ::foundation::alloc::NodeSpan take_span(::fixy::ByteCount bytes) noexcept {
    return ::foundation::alloc::mint_node_span(kTest.cap().alloc,
                                               ::foundation::alloc::SpanRequest{bytes, ::foundation::os::Placement{}})
        .expect("the host maps a span of the test");
}

// Past the limit of the setting ON, and less than the held memory that AUTOMATIC asks for.
constexpr ::fixy::ByteCount kWideBytes{std::size_t{32} << 20};
static_assert(kWideBytes > ::fixy::pages::kHelperStartBytes && kWideBytes < ::fixy::pages::kAutomaticStartBytes);

[[nodiscard]] bool has_helper_after_a_wide_take() noexcept {
    ::foundation::alloc::NodeSpan const span = take_span(kWideBytes);
    return ::fixy::pages::has_memory_helper();
}

// The library shares the state of the helper with the test.
void a_create_sets_the_memory_helper() {
    create_and_destroy(kWithHelper);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_wide_take());
    create_and_destroy(kWithNoHelper);
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::pages::has_memory_helper());
    CRUCIBLE_TEST_ASSERT(kTest, !has_helper_after_a_wide_take());
    // The process had the threads of its Vigils, so the helper is not its first thread.  No case took a span of the
    // size of the limit before, so that take maps memory and starts the helper.  A host with one CPU gives the process
    // no helper.  With a CPU limit of less than two, the helper starts and ends itself.
    ::fixy::pages::MemoryHelperCounts const before = ::fixy::pages::memory_helper_counts();
    create_and_destroy(kWithAutomaticHelper);
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::pages::has_memory_helper());
    static_cast<void>(take_span(::fixy::pages::kAutomaticStartBytes));
    bool const has_started = ::fixy::pages::memory_helper_counts().starts == before.starts + 1;
    CRUCIBLE_TEST_ASSERT(kTest, has_started == (before.cores != ::fixy::pages::HelperCores::one));
    ::fixy::check::pass(kTest, "  a_create_sets_the_memory_helper: PASSED\n");
}

}  // namespace

int main() {
    crucible::test::ThreadsAtRest const at_rest{};
    create_and_destroy();
    a_create_has_its_policy_before_its_first_start();
    a_word_with_no_meaning_is_refused();
    a_mint_in_place_ends_the_process();
    each_refused_start_gives_no_vigil();
    refused_creates_leave_nothing_behind(at_rest);
    a_lost_pipeline_thread_ends_the_wait();
    a_create_sets_the_memory_helper();
    ::fixy::check::pass(kTest, "test_vessel_start_refusals: PASSED\n");
    return 0;
}
