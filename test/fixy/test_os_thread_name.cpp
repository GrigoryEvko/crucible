// The name of a thread of the thread door of fixy/os/ThreadTasks.h, and its
// route in a build with a sanitizer (the sanitizers of
// foundation/os/Syscall.h).
//
// The door names each thread of a start through prctl(PR_SET_NAME).
// ThreadSanitizer and AddressSanitizer keep the name of each thread for their
// reports, and only their interceptors of prctl and pthread_setname_np take
// it.  So a build with one of the two gives the call to prctl of the C
// library.
//
// Each case runs in a child of the child door of fixy/os/Process.h.  The
// child starts two threads with one name, and the parent holds no thread at
// a fork.  The child then makes its sanitizer name the threads:
//   - AddressSanitizer describes a block that the first thread allocated, and
//     it names the thread.
//   - ThreadSanitizer reports two writes to one word, which the two threads
//     give through the access hook of the sanitizer with no order between
//     them.  The first thread waits until the second one wrote, so no edge of
//     the thread door at the end of a thread orders the two writes.  The
//     report names each thread, and the tsan preset ends the child at the
//     report (halt_on_error=1).  No thread writes the word, so the case holds
//     no data race.
//   - In a build with no sanitizer, each thread reads its name back through
//     the C library.
// The probe names its threads through prctl of the C library, and it runs
// first, so a missing interceptor fails at the probe before the route runs.
// The door case then names its threads through the thread door.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The steps of a thread and of the child of a case, and the names of the
// threads of the probe and of the door case (the region below).
void mark_named_thread(std::uint8_t index) noexcept;
void describe_named_threads(::fixy::thread::ThreadName const& name) noexcept;
void start_probe_threads() noexcept;
[[nodiscard]] ::fixy::thread::ThreadName probe_name() noexcept;
[[nodiscard]] ::fixy::TextView probe_text() noexcept;
[[nodiscard]] ::fixy::thread::ThreadName door_name() noexcept;
[[nodiscard]] ::fixy::TextView door_text() noexcept;

// True in a build whose sanitizer names a thread in its output.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
constexpr bool kSanitizerNamesThreads = true;
#else
constexpr bool kSanitizerNamesThreads = false;
#endif

// The exit code of the child of a case: the code of a child of
// ThreadSanitizer that ends at its report, or zero.
#if defined(__SANITIZE_THREAD__)
constexpr std::uint8_t kCaseExitCode = 66;
#else
constexpr std::uint8_t kCaseExitCode = 0;
#endif

// Starts a child that runs BODY, and gives its report after its end.
template <class Body>
[[nodiscard]] fp::ChildReport run_child(Body&& body) {
    fp::Child child = fp::spawn_child(kTest, std::forward<Body>(body)).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// The child gives its exit code, and its output names the threads in a build
// with a sanitizer.
void expect_named_output(fp::ChildReport const& report, ::fixy::TextView name) {
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kCaseExitCode));
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(report.output(), name).is_some() == kSanitizerNamesThreads);
}

// The probe of the interceptors of prctl: two threads of the C library name
// themselves through prctl of the C library, and the sanitizer names them.
void test_prctl_of_the_c_library_names_the_threads() {
    fp::ChildReport const report = run_child([] noexcept {
        start_probe_threads();
        describe_named_threads(probe_name());
    });
    expect_named_output(report, probe_text());
}

// The door names its two threads, and the sanitizer names them through the
// route.
void test_the_door_names_the_threads() {
    fp::ChildReport const report = run_child([] noexcept {
        auto first = []() noexcept -> int {
            mark_named_thread(0);
            return 0;
        };
        auto second = []() noexcept -> int {
            mark_named_thread(1);
            return 0;
        };
        static_cast<void>(::fixy::thread::run_joined(WorkerCtx{eff::testing::bg()},
                                                     ::fixy::thread::ThreadOptions{.name = door_name()},
                                                     std::move(first), std::move(second))
                              .expect("the door starts two named threads"));
        describe_named_threads(door_name());
    });
    expect_named_output(report, door_text());
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[thread-name-of-libc]: the oracle names threads through prctl of the C library, reads the names back, and makes the sanitizer describe the threads, whose names the route of the door gives")
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sys/prctl.h>

#if defined(__SANITIZE_ADDRESS__)
extern "C" void __asan_describe_address(void* address);
#endif
#if defined(__SANITIZE_THREAD__)
extern "C" void __tsan_write4(void* address);
#endif

namespace {

// The name of the probe threads, and of the threads of the door case.
constexpr char kProbeName[] = "probe-name";
constexpr char kDoorName[] = "door-name";

// The block of the first thread, the word of the access hook, and the name
// that each thread read back.  Each thread writes only its own element, and
// the join orders the writes before the reads.
[[maybe_unused]] void* g_block = nullptr;
[[maybe_unused]] int g_word = 0;
char g_names[2][16]{};

// The marks of the two threads, which they read and write with relaxed
// atomic access only, so the sanitizer takes no happens-before edge from
// them.  The first thread gives its write to the word and then waits until
// the second thread gave its own.  The thread door orders the end of one
// thread before the start of a later one through its own atomic words, and
// a first thread that ended before the start of the second one would order
// the two writes, with no report.
int g_first_marked = 0;
int g_second_marked = 0;

// Waits until the word holds a value other than zero.
void wait_for_mark(int const& mark) noexcept {
    while (__atomic_load_n(&mark, __ATOMIC_RELAXED) == 0) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

::fixy::thread::ThreadName probe_name() noexcept { return ::fixy::thread::ThreadName{kProbeName}; }
::fixy::TextView probe_text() noexcept { return ::fixy::TextView{kProbeName}; }
::fixy::thread::ThreadName door_name() noexcept { return ::fixy::thread::ThreadName{kDoorName}; }
::fixy::TextView door_text() noexcept { return ::fixy::TextView{kDoorName}; }

void mark_named_thread(std::uint8_t index) noexcept {
    CRUCIBLE_FATAL_INVARIANT(::pthread_getname_np(::pthread_self(), g_names[index], sizeof g_names[index]) == 0);
#if defined(__SANITIZE_ADDRESS__)
    if (index == 0) g_block = std::malloc(16);
#endif
    if (index == 1) wait_for_mark(g_first_marked);
#if defined(__SANITIZE_THREAD__)
    __tsan_write4(&g_word);
#endif
    if (index == 0) {
        __atomic_store_n(&g_first_marked, 1, __ATOMIC_RELAXED);
        wait_for_mark(g_second_marked);
    } else {
        __atomic_store_n(&g_second_marked, 1, __ATOMIC_RELAXED);
    }
}

void describe_named_threads(::fixy::thread::ThreadName const& name) noexcept {
#if defined(__SANITIZE_ADDRESS__)
    __asan_describe_address(g_block);
#endif
    for (char const* const read : g_names) {
        CRUCIBLE_FATAL_INVARIANT(std::strcmp(read, name.c_str()) == 0);
    }
}

// The body of a probe thread: the name through prctl of the C library, then
// the mark of the thread.
void* run_probe_thread(void* index) noexcept {
    CRUCIBLE_FATAL_INVARIANT(::prctl(PR_SET_NAME, kProbeName) == 0);
    mark_named_thread(static_cast<std::uint8_t>(__builtin_bit_cast(std::uintptr_t, index)));
    return nullptr;
}

void start_probe_threads() noexcept {
    ::pthread_t first{};
    ::pthread_t second{};
    CRUCIBLE_FATAL_INVARIANT(::pthread_create(&first, nullptr, &run_probe_thread, nullptr) == 0);
    CRUCIBLE_FATAL_INVARIANT(
        ::pthread_create(&second, nullptr, &run_probe_thread, __builtin_bit_cast(void*, std::uintptr_t{1})) == 0);
    CRUCIBLE_FATAL_INVARIANT(::pthread_join(first, nullptr) == 0);
    CRUCIBLE_FATAL_INVARIANT(::pthread_join(second, nullptr) == 0);
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The probe runs first, so a missing interceptor fails at the probe before
// the route of the door runs.
int main() {
    test_prctl_of_the_c_library_names_the_threads();
    test_the_door_names_the_threads();
    ::fixy::check::pass(kTest, "test_os_thread_name: all cases passed\n");
    return 0;
}
