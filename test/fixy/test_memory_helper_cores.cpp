// The facts that decide about the memory helper of a program that states no setting (the setting and the cores of
// fixy/os/MemoryHelper.h).
//
//   - The base registers the barrier of the process before its first thread.  It does not with the setting off, with one
//     CPU, or in a process that has a second thread.
//   - A process in which the base started no thread gets no helper.  After such a start, the next large map starts one,
//     also when that thread ended before.
//   - A process that holds less than 256 MiB gets no helper.
//   - A process that holds more in spans of 16 MiB gets no helper.  A map of 32 MiB then starts one.
// Each next case has a second thread that sleeps, and it maps spans of 256 MiB and more.
//   - A process with one CPU gets no helper, and it reads no CPU limit.
//   - A process with one CPU that asks for the helper gets one.  When it goes back to its cores, the helper ends.
//   - A process with two CPUs gets a helper, which reads the CPU limit one time for the process.
//   - A process with two CPUs and a CPU limit of less than two has a helper only for the time of that read, and no
//     later take starts a second one.  When it asks for the helper, it gets one that stays.
//   - A process that pins itself to one CPU after its start gets a helper, and its child does not.
//   - A child of a process that never had a helper gets one of its own.
//   - A child whose fork came inside a change to automatic gets no helper with one CPU.
//
// Each case is a new start of this program with the CPUs of the case, because the start step reads the mask.  A
// test can set no CPU limit with no right to its cgroup.  So a wrapper of the linker stands before the read of the
// limit and gives the answer of the case.

#include <fixy/os/MemoryHelper.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Tagged.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Time.h>
#include <foundation/Quarantine.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/List.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/ProcessBarrier.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;
namespace sc = ::fixy::atom::syscall;
using ::foundation::algebra::lattices::AffinityMask;
using pages::HelperCores;
using pages::MemoryHelper;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr ::fixy::BgLoadCtx kSetter{eff::testing::bg()};
constexpr fp::WaitLimit kLongestCase{60000};

// The CPU limit of the case, and the reads of it.
enum class PlantedLimit : std::uint8_t {
    none,
    less_than_two_cpus,
};
constinit core::Atomic<PlantedLimit> planted_limit{PlantedLimit::none};
constinit core::Atomic<std::uint32_t> limit_reads{0};

// Counts one read of the limit against two CPUs, and gives the answer of the case.
[[nodiscard]] bool answer_read_of_limit(std::uint32_t cpus) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, cpus == 2);
    static_cast<void>(limit_reads.fetch_add_acq_rel(1));
    return planted_limit.load_acquire() == PlantedLimit::less_than_two_cpus;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-cpu-limit]: the linker wrap of the read of the CPU limit gives the limit of the case")
extern "C" bool __wrap__ZN4fixy6cgroup6detail23has_less_cpu_time_than_Ej(std::uint32_t cpus) noexcept;

bool __wrap__ZN4fixy6cgroup6detail23has_less_cpu_time_than_Ej(std::uint32_t cpus) noexcept {
    return answer_read_of_limit(cpus);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] HelperCores cores() noexcept { return pages::memory_helper_counts().cores; }

// Spans with the bytes of a class.  The test writes none of them, so it takes address space only.
constexpr ::fixy::ByteCount kPastTheLimit{std::size_t{512} << 20};
constexpr ::fixy::ByteCount kBelowTheLimit{std::size_t{128} << 20};
constexpr ::fixy::ByteCount kSmallMap{std::size_t{16} << 20};
static_assert(kPastTheLimit > pages::kAutomaticStartBytes && kBelowTheLimit < pages::kAutomaticStartBytes);
static_assert(kBelowTheLimit > pages::kHelperStartBytes && kSmallMap < alloc::kLargeMapBytes);

[[nodiscard]] alloc::NodeSpan take_span(::fixy::ByteCount bytes) noexcept {
    return alloc::mint_node_span(eff::testing::test().alloc, alloc::SpanRequest{bytes, os::Placement{}})
        .expect("the host maps a span of the test");
}

// The mebibytes of the takes below, each one of another class.  So each take maps memory.  A span from a stack starts
// no helper, and its take writes each of its bytes.  With the first one, the process holds the bytes of the limit.
constexpr ::fixy::FixedArray<std::uint32_t, 6> kMebibytesOfTakes{256U, 512U, 1024U, 128U, 64U, 32U};
static_assert((std::size_t{256} << 20) >= pages::kAutomaticStartBytes.raw());
constinit core::Atomic<std::uint32_t> large_takes{0};

// Takes a span that maps memory, and tells if the helper runs then.  A process makes at most six such takes.
[[nodiscard]] bool has_helper_after_a_take() noexcept {
    std::uint32_t const number = large_takes.fetch_add_acq_rel(1);
    auto const place = ::fixy::Index<6>::check(number).expect("the case makes at most six large takes");
    std::uint64_t const maps = alloc::process_span_counts().fresh_maps;
    alloc::NodeSpan const span = take_span(::fixy::ByteCount{std::size_t{kMebibytesOfTakes.at(place)} << 20});
    CRUCIBLE_TEST_ASSERT(kTest, alloc::process_span_counts().fresh_maps == maps + 1);
    return pages::has_memory_helper();
}

// Waits until the condition holds.  The bound ends a case whose helper does nothing.
template <class Condition>
void wait_until(Condition const& condition) noexcept {
    constexpr std::uint64_t kMillisecond = 1000000;
    constexpr std::uint32_t kMostWaits = 10000;
    for (std::uint32_t waits = 0; !condition(); ++waits) {
        CRUCIBLE_TEST_ASSERT(kTest, waits < kMostWaits && "the helper did not do its work");
        static_cast<void>(::fixy::time::mint_bounded_sleep<kMillisecond>(kSetter).sleep_for(kMillisecond));
    }
}

// The process starts with the CPUs of its mask, and nothing read the CPU limit yet.
void require_fresh_start(HelperCores expected) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, cores() == expected && limit_reads.load_acquire() == 0);
}

// A second thread that sleeps up to the end of its case.
constinit core::Atomic<std::uint32_t> has_case_ended{0};
[[nodiscard]] ::fixy::thread::OwnedThread start_second_thread() noexcept {
    return ::fixy::thread::mint_owned_thread(
               kSetter, ::fixy::thread::ThreadOptions{},
               [] noexcept { wait_until([] noexcept { return has_case_ended.load_acquire() != 0; }); })
        .expect("the host starts a second thread");
}

void one_thread_has_no_helper() noexcept {
    require_fresh_start(HelperCores::unread);
    alloc::NodeSpan const first = take_span(kPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && pages::memory_helper_counts().starts == 0);
    has_case_ended.store_release(1);
    start_second_thread().join();
    alloc::NodeSpan const second = take_span(kPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, pages::has_memory_helper() && pages::memory_helper_counts().starts == 1);
}

void little_memory_has_no_helper() noexcept {
    alloc::NodeSpan const little = take_span(kBelowTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && pages::memory_helper_counts().starts == 0);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take());
}

// Small maps pass the bytes of the limit together, and the first large one after them starts the helper.
void small_maps_have_no_helper() noexcept {
    constexpr std::size_t kSmallMaps = 48;
    core::FixedList<alloc::NodeSpan, kSmallMaps> small{};
    for (std::size_t taken = 0; taken < kSmallMaps; ++taken)
        static_cast<void>(small.append(take_span(kSmallMap)).expect("the list has room for each span"));
    CRUCIBLE_TEST_ASSERT(kTest, alloc::process_held_memory.held() > pages::kAutomaticStartBytes);
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && pages::memory_helper_counts().starts == 0);
    alloc::NodeSpan const large = take_span(alloc::kLargeMapBytes);
    CRUCIBLE_TEST_ASSERT(kTest, pages::has_memory_helper());
}

// With the setting off, the first thread registers nothing.  A process with two threads then stays as it is, and the
// same process registers when the second thread ended.
void setting_off_registers_no_barrier() noexcept {
    pages::set_memory_helper(kSetter, MemoryHelper::off);
    ::fixy::thread::OwnedThread second_thread = start_second_thread();
    CRUCIBLE_TEST_ASSERT(kTest, !os::has_process_barrier());
    os::register_process_barrier_of_one_thread();
    CRUCIBLE_TEST_ASSERT(kTest, !os::has_process_barrier());
    has_case_ended.store_release(1);
    std::move(second_thread).join();
#if !defined(__SANITIZE_THREAD__)
    // The kernel counts a thread for a short time after its join.  ThreadSanitizer has a thread of its own.
    wait_until([] noexcept {
        os::register_process_barrier_of_one_thread();
        return os::has_process_barrier();
    });
#endif
}

void one_cpu_has_no_helper() noexcept {
    require_fresh_start(HelperCores::one);
    CRUCIBLE_TEST_ASSERT(kTest, !has_helper_after_a_take() && !has_helper_after_a_take());
    CRUCIBLE_TEST_ASSERT(kTest, pages::memory_helper_counts().starts == 0 && limit_reads.load_acquire() == 0);
}

// The second thread started before the program asked, so nothing registered the barrier.
void one_cpu_has_the_helper_that_it_asks_for() noexcept {
    require_fresh_start(HelperCores::one);
    CRUCIBLE_TEST_ASSERT(kTest, !os::has_process_barrier());
    pages::set_memory_helper(kSetter, MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take());
    pages::set_memory_helper(kSetter, MemoryHelper::automatic);
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && !has_helper_after_a_take());
}

void two_cpus_have_a_helper() noexcept {
    require_fresh_start(HelperCores::unread);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take());
    wait_until([] noexcept { return cores() == HelperCores::two_or_more; });
    CRUCIBLE_TEST_ASSERT(kTest, pages::has_memory_helper());
    pages::set_memory_helper(kSetter, MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_helper_after_a_take());
    pages::set_memory_helper(kSetter, MemoryHelper::automatic);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take() && limit_reads.load_acquire() == 1);
}

void a_small_limit_has_no_helper() noexcept {
    require_fresh_start(HelperCores::unread);
    planted_limit.store_release(PlantedLimit::less_than_two_cpus);
    // The one helper can end before this thread looks.
    static_cast<void>(has_helper_after_a_take());
    wait_until([] noexcept { return !pages::has_memory_helper(); });
    CRUCIBLE_TEST_ASSERT(kTest, cores() == HelperCores::one);
    for (std::uint32_t take = 0; take < 5; ++take)
        CRUCIBLE_TEST_ASSERT(kTest, !has_helper_after_a_take());
    CRUCIBLE_TEST_ASSERT(kTest, pages::memory_helper_counts().starts == 1 && limit_reads.load_acquire() == 1);
}

void a_small_limit_has_the_helper_that_it_asks_for() noexcept {
    require_fresh_start(HelperCores::unread);
    planted_limit.store_release(PlantedLimit::less_than_two_cpus);
    pages::set_memory_helper(kSetter, MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take() && limit_reads.load_acquire() == 0);
}

// Gives the calling thread the first CPUs of its mask, for the rest of its process.  False when it has fewer.
[[nodiscard]] bool can_take_cpus(std::uint32_t count) noexcept {
    AffinityMask const own =
        ::fixy::sched::read_affinity(kSetter, ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(kSetter))
            .expect("the kernel gives the CPUs of the thread");
    AffinityMask taken{};
    for (::fixy::CpuIndex const cpu : own) {
        if (taken.popcount() == count) break;
        for (AffinityMask const& one : ::foundation::algebra::lattices::mask_of_cpu(cpu))
            taken = ::foundation::algebra::lattices::AffinityLattice::join(taken, one);
    }
    if (taken.popcount() != count) return false;
    ::fixy::sched::change_affinity_to_mask(kSetter, ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(kSetter),
                                           taken)
        .expect("the thread can use the CPUs of its mask");
    return true;
}

template <class Body>
void require_clean_child(Body body) noexcept {
    fp::Child child = fp::spawn_child(kTest, std::move(body)).expect("the test starts a child");
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child");
    if (!report.is_exit_with(0)) core::report(core::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

// The first thread of the base registers the barrier before it, and a child of a fork has the registration too.
void first_thread_registers_the_barrier() noexcept {
    require_fresh_start(HelperCores::unread);
    CRUCIBLE_TEST_ASSERT(kTest, !os::has_process_barrier());
    ::fixy::thread::OwnedThread second_thread = start_second_thread();
    CRUCIBLE_TEST_ASSERT(kTest, os::has_process_barrier());
    require_clean_child(
        [] noexcept { os::register_process_barrier().expect("the process has the registration of its parent").run(); });
    has_case_ended.store_release(1);
    std::move(second_thread).join();
}

void a_later_pin_counts_only_for_a_child() noexcept {
    require_fresh_start(HelperCores::unread);
    CRUCIBLE_TEST_ASSERT(kTest, can_take_cpus(1));
    require_clean_child(&one_cpu_has_no_helper);
    CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take());
    wait_until([] noexcept { return cores() == HelperCores::two_or_more; });
    CRUCIBLE_TEST_ASSERT(kTest, pages::has_memory_helper());
}

// The parent never had a helper, so the fork leaves the child ready.  The base started a thread in the parent, so the C
// library has its slow paths in the child too, and the child gets a helper with its one thread.  ThreadSanitizer
// refuses a thread start in a child of a process with threads.
void child_of_a_process_with_no_helper() noexcept {
    require_fresh_start(HelperCores::unread);
#if !defined(__SANITIZE_THREAD__)
    require_clean_child([] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, has_helper_after_a_take() && pages::memory_helper_counts().starts == 1);
        wait_until([] noexcept { return cores() == HelperCores::two_or_more; });
        pages::set_memory_helper(kSetter, MemoryHelper::off);
        CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && limit_reads.load_acquire() == 1);
    });
#endif
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && has_helper_after_a_take());
}

// The change from on to automatic writes the setting first, and then it silences the start of on.  A fork between the two
// leaves the child with one CPU, the setting automatic and a start that waits at the limit of on.
void child_of_a_change_with_one_cpu() noexcept {
    require_fresh_start(HelperCores::one);
    pages::set_memory_helper(kSetter, MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && pages::memory_helper_counts().starts == 0);
    pages::detail::memory_helper_cell.setting.store_release(MemoryHelper::automatic);
    require_clean_child([] noexcept {
        static_assert(kSmallMap > pages::kHelperStartBytes);
        static_cast<void>(take_span(kSmallMap));
        CRUCIBLE_TEST_ASSERT(kTest, !pages::has_memory_helper() && pages::memory_helper_counts().starts == 0);
    });
    pages::set_memory_helper(kSetter, MemoryHelper::automatic);
}

enum class CaseBody : std::uint8_t {
    first_thread_registers_the_barrier,
    setting_off_registers_no_barrier,
    one_thread_has_no_helper,
    little_memory_has_no_helper,
    small_maps_have_no_helper,
    one_cpu_has_no_helper,
    one_cpu_has_the_helper_that_it_asks_for,
    two_cpus_have_a_helper,
    a_small_limit_has_no_helper,
    a_small_limit_has_the_helper_that_it_asks_for,
    a_later_pin_counts_only_for_a_child,
    child_of_a_process_with_no_helper,
    child_of_a_change_with_one_cpu,
};
struct Case {
    core::TextView name{};
    std::uint32_t cpus = 0;
    CaseBody body = CaseBody::one_cpu_has_no_helper;
};
constexpr ::fixy::FixedArray<Case, 13> kCases{
    Case{"first_thread_registers_the_barrier", 2, CaseBody::first_thread_registers_the_barrier},
    Case{"setting_off_registers_no_barrier", 2, CaseBody::setting_off_registers_no_barrier},
    Case{"one_thread_has_no_helper", 2, CaseBody::one_thread_has_no_helper},
    Case{"little_memory_has_no_helper", 2, CaseBody::little_memory_has_no_helper},
    Case{"small_maps_have_no_helper", 2, CaseBody::small_maps_have_no_helper},
    Case{"one_cpu_has_no_helper", 1, CaseBody::one_cpu_has_no_helper},
    Case{"one_cpu_has_the_helper_that_it_asks_for", 1, CaseBody::one_cpu_has_the_helper_that_it_asks_for},
    Case{"two_cpus_have_a_helper", 2, CaseBody::two_cpus_have_a_helper},
    Case{"a_small_limit_has_no_helper", 2, CaseBody::a_small_limit_has_no_helper},
    Case{"a_small_limit_has_the_helper_that_it_asks_for", 2, CaseBody::a_small_limit_has_the_helper_that_it_asks_for},
    Case{"a_later_pin_counts_only_for_a_child", 2, CaseBody::a_later_pin_counts_only_for_a_child},
    Case{"child_of_a_process_with_no_helper", 2, CaseBody::child_of_a_process_with_no_helper},
    Case{"child_of_a_change_with_one_cpu", 1, CaseBody::child_of_a_change_with_one_cpu},
};

void run_body(CaseBody body) noexcept {
    switch (body) {
        case CaseBody::first_thread_registers_the_barrier:
            return first_thread_registers_the_barrier();
        case CaseBody::setting_off_registers_no_barrier:
            return setting_off_registers_no_barrier();
        case CaseBody::one_thread_has_no_helper:
            return one_thread_has_no_helper();
        case CaseBody::little_memory_has_no_helper:
            return little_memory_has_no_helper();
        case CaseBody::small_maps_have_no_helper:
            return small_maps_have_no_helper();
        case CaseBody::one_cpu_has_no_helper:
            return one_cpu_has_no_helper();
        case CaseBody::one_cpu_has_the_helper_that_it_asks_for:
            return one_cpu_has_the_helper_that_it_asks_for();
        case CaseBody::two_cpus_have_a_helper:
            return two_cpus_have_a_helper();
        case CaseBody::a_small_limit_has_no_helper:
            return a_small_limit_has_no_helper();
        case CaseBody::a_small_limit_has_the_helper_that_it_asks_for:
            return a_small_limit_has_the_helper_that_it_asks_for();
        case CaseBody::a_later_pin_counts_only_for_a_child:
            return a_later_pin_counts_only_for_a_child();
        case CaseBody::child_of_a_process_with_no_helper:
            return child_of_a_process_with_no_helper();
        case CaseBody::child_of_a_change_with_one_cpu:
            return child_of_a_change_with_one_cpu();
        default:
            ::fixy::unreachable();
    }
}

// Runs the case of that name, and ends its helper, because ThreadSanitizer reports a thread that nobody joined.
void run_named_case(core::TextView name) noexcept {
    bool has_run = false;
    for (Case const& one : kCases) {
        if (one.name != name) continue;
        has_run = true;
        if (one.body == CaseBody::one_thread_has_no_helper || one.body == CaseBody::first_thread_registers_the_barrier
            || one.body == CaseBody::setting_off_registers_no_barrier) {
            run_body(one.body);
            continue;
        }
        ::fixy::thread::OwnedThread second_thread = start_second_thread();
        run_body(one.body);
        has_case_ended.store_release(1);
        std::move(second_thread).join();
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_run);
    pages::set_memory_helper(kSetter, MemoryHelper::off);
}

// Starts this program again with the CPUs of the calling thread and the name of the case.
void start_case(core::TextView name) noexcept {
    os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    fp::ProgramArguments arguments{};
    arguments.append(name).expect("the name of the case fits the list");
    fp::ProgramPath const self = ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(
                                                                    core::TextView{"/proc/self/exe"}))
                                     .expect("the path of the program is a sanitized path");
    fp::ChildReport const report =
        fp::wait_program_within(fp::start_program(kTest, roots.ref(), self, arguments, fp::ProgramEnvironment{})
                                    .expect("the program starts again"),
                                kLongestCase)
            .expect("the test waits for the program");
    if (!report.is_exit_with(0)) core::report(core::Sink::Err, "the case {} wrote:\n{}\n", name, report.output());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

}  // namespace

int main() {
    ::fixy::os::Args const arguments = ::fixy::os::args();
    if (arguments.size() == 2) {
        run_named_case(arguments.get(1).expect("the test above found the name of the case").view());
        return 0;
    }
    for (Case const& one : kCases) {
        // The child takes the CPUs of the case, so the test keeps its own.
        require_clean_child([&one] noexcept {
            if (can_take_cpus(one.cpus)) {
                start_case(one.name);
            } else {
                CRUCIBLE_TEST_ASSERT(kTest, one.cpus > 1 && "each thread has one CPU");
            }
        });
        core::report(core::Sink::Out, "  {}: PASSED\n", one.name);
    }
    ::fixy::check::pass(kTest, "test_memory_helper_cores: PASSED\n");
    return 0;
}
