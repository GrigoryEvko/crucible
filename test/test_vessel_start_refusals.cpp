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

#include "../vessel/torch/vessel_api.h"
#include "bounded_wait.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>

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

// Counts one start.  True for the start of the case.
[[nodiscard]] bool is_start_of_the_case() noexcept {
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

constexpr CrucibleConfiguration kDefaultConfiguration{
    .version = CRUCIBLE_CONFIGURATION_VERSION,
    .size = sizeof(CrucibleConfiguration),
    .perf_reports = CRUCIBLE_PERF_REPORTS_FAILURES,
    .pad0 = 0,
    .pmu_period_hardware = 0,
    .pmu_period_dynamic = 0,
    .pmu_period_software = 0,
    .host_profiles = nullptr,
};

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
[[nodiscard]] std::uint32_t create_into(CrucibleHandle& handle) noexcept {
    return crucible_create(0, &kDefaultConfiguration, &handle);
}
[[nodiscard]] std::uint32_t destroy_vigil(CrucibleHandle handle) noexcept { return crucible_destroy(handle); }
}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] Created create_vigil() noexcept {
    Created created{};
    created.status = create_into(created.handle);
    return created;
}

// The create of a program whose host has a thread for each start, and the end of its Vigil.
void create_and_destroy() noexcept {
    Created const created = create_vigil();
    CRUCIBLE_TEST_ASSERT(kTest, created.status == CRUCIBLE_HANDLE_LIVE && created.handle != 0);
    CRUCIBLE_TEST_ASSERT(kTest, destroy_vigil(created.handle) == CRUCIBLE_HANDLE_LIVE);
}

// One create whose start of that number meets the case.
void create_with_no_thread(std::uint32_t start, AtTheStart action) noexcept {
    at_the_start.store_release(action);
    starts_to_the_case.store_release(start);
    Created const created = create_vigil();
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

// The entries of a directory of /proc/self.  Complexity: O(n) in the entries.
[[nodiscard]] std::uint64_t count_entries(::foundation::os::AbsoluteCText path) noexcept {
    std::uint64_t entries = 0;
    auto count = [&entries](::foundation::os::DirectoryEntry const& /*entry*/) noexcept {
        ++entries;
        return ::foundation::os::Visit::proceed;
    };
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::foundation::os::for_each_entry(kTest.cap().io, kTest.cap().block, kTest.cap().nondet, path, count).is_ok());
    return entries;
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

void refused_creates_leave_nothing_behind() {
    constexpr std::uint32_t kRounds = 20;
    auto const refuse_each_start = [](std::uint32_t rounds) noexcept {
        for (std::uint32_t round = 0; round < rounds; ++round)
            for (std::uint32_t start = 1; start <= kStartsOfOneCreate; ++start)
                create_with_no_thread(start, AtTheStart::refuse);
    };
    // The first creates fill the caches of the C library and of the allocator.
    refuse_each_start(kRounds);
    std::uint64_t const threads = count_entries("/proc/self/task");
    std::uint64_t const descriptors = count_entries("/proc/self/fd");
    std::uint64_t const mappings = count_mappings();
    refuse_each_start(kRounds);
    CRUCIBLE_TEST_ASSERT(kTest, count_entries("/proc/self/fd") == descriptors);
    // The kernel can show a thread for some time after its join.
    bounded_wait::wait_for("the threads of the refused creates end",
                           [threads]() noexcept { return count_entries("/proc/self/task") == threads; });
    // An allocator can map one more range at each time.  A mapping that one of the five refusals leaves behind gives
    // kRounds more.
    std::uint64_t const mappings_after = count_mappings();
    if (mappings_after >= mappings + kRounds) {
        ::foundation::core::fatal("the process had {} mappings before the refused creates, and it has {} after them",
                                  mappings, mappings_after);
    }
    ::fixy::check::pass(kTest, "  refused_creates_leave_nothing_behind: PASSED\n");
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

}  // namespace

int main() {
    create_and_destroy();
    a_mint_in_place_ends_the_process();
    each_refused_start_gives_no_vigil();
    refused_creates_leave_nothing_behind();
    a_lost_pipeline_thread_ends_the_wait();
    ::fixy::check::pass(kTest, "test_vessel_start_refusals: PASSED\n");
    return 0;
}
