// The names of the threads of the background pipeline of a Vigil.
//
// A Vigil starts its pipeline thread, and the pipeline thread starts the four
// stage threads.  Each thread takes its name at its start, from the thread
// door (BackgroundThread::pipeline_thread_name and the four names of the
// stages), before it runs its stage.  The publish of a region is the work of
// the last stage, and that stage runs on the output of each other stage.  So
// after a region is published, each of the five threads has its name.  The
// test lists /proc/self/task with the directory door of the base, and reads
// the name of each thread from its file comm with the file door: each of the
// five names names one thread while the Vigil lives, and no thread after its
// end.
//
// The join of a thread returns after the kernel clears the thread id of the
// thread, and the kernel removes the thread from /proc/self/task later, when
// it releases the task.  So a thread that a join ended can stay in the
// listing for a short time, longer on a loaded host.  Before the Vigil starts
// and after its end, the test waits until the listing holds no thread of each
// name, and it fails with the name only after a bound of sleeps.

#include "vigil_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include "vigil_harness.h"

#include <cstdint>

namespace {

using crucible::BackgroundThread;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The five names of the threads of the pipeline.
constexpr ::fixy::FixedArray<::fixy::thread::ThreadName, 5> kPipelineNames{
    BackgroundThread::pipeline_thread_name, BackgroundThread::drain_thread_name,   BackgroundThread::detect_thread_name,
    BackgroundThread::build_thread_name,    BackgroundThread::publish_thread_name,
};

// The bytes of the path of the file comm of a task: "/proc/self/task/", the
// name of the task, and "/comm".
constexpr std::size_t kCommPathBytes = 1 + 15 + ::foundation::os::kMaxEntryNameBytes + 5;

// The characters of a thread name, without the zero bytes after them.
[[nodiscard]] ::fixy::FixedText<::fixy::thread::ThreadName::capacity>
text_of(::fixy::thread::ThreadName const& name) noexcept {
    ::fixy::FixedText<::fixy::thread::ThreadName::capacity> text{};
    for (char const character : name.text) {
        if (character == '\0') break;
        bool const is_kept = text.append(character).is_ok();
        CRUCIBLE_TEST_ASSERT(kTest, is_kept);
    }
    return text;
}

// The count of the threads of the process whose name is name.  The kernel
// gives each name with a line feed after it.  A task that ends during the
// listing has no file comm, and it counts no name.  Complexity: linear in the
// threads of the process.
[[nodiscard]] std::uint32_t count_threads_named(::fixy::thread::ThreadName const& name) noexcept {
    ::fixy::FixedText<::fixy::thread::ThreadName::capacity> const wanted = text_of(name);
    std::uint32_t count = 0;
    auto count_task = [&count, &wanted](::foundation::os::DirectoryEntry const& entry) noexcept {
        ::foundation::os::AbsolutePathText<kCommPathBytes> const path =
            ::foundation::os::join_absolute_path<kCommPathBytes>(::fixy::TextLiteral{"proc/self/task/"}, entry.name(),
                                                                 ::fixy::TextLiteral{"/comm"});
        ::fixy::FixedText<32> comm{};
        if (::foundation::os::read_file(kTest.cap().io, kTest.cap().block, path.c_text(), comm).is_err()) {
            return ::foundation::os::Visit::proceed;
        }
        ::fixy::TextView const read = comm.view();
        ::fixy::TextView const named =
            ::fixy::ends_with(read, ::fixy::TextView{"\n"}) ? read.prefix_up_to(read.size() - 1) : read;
        if (named == wanted.view()) ++count;
        return ::foundation::os::Visit::proceed;
    };
    bool const is_listed = ::foundation::os::for_each_entry(kTest.cap().io, kTest.cap().block, kTest.cap().nondet,
                                                            "/proc/self/task", count_task)
                               .is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_listed);
    return count;
}

// The sleep between two listings of the wait for the end of the threads of a
// name: 100 us.
constexpr std::uint64_t kEndPollNanos = 100000;

// The bound of the sleeps of the wait: 20000 sleeps of kEndPollNanos, 2 s in
// all, far more than the kernel takes to release a task.
constexpr std::uint64_t kEndSleeps = 20000;

// Waits until /proc/self/task lists no thread whose name is name.  The wait
// runs on the engine of foundation/os/WaitEngine.h with the zero budget,
// because a read is a listing of procfs and no load of a word: it reads the
// count one time, then sleeps kEndPollNanos between two reads, so the thread
// that ends can run.  After kEndSleeps sleeps, it ends the test with the
// name.  Complexity: one listing of /proc/self/task for each read.
void wait_until_no_thread_named(::fixy::thread::ThreadName const& name) noexcept {
    auto const has_none = [&name]() noexcept { return count_threads_named(name) == 0; };
    auto const pause = ::fixy::time::mint_bounded_sleep<kEndPollNanos>(kTest);
    std::uint64_t sleeps = 0;
    auto const sleep = [&sleeps, &name, &pause]() noexcept {
        if (++sleeps > kEndSleeps) [[unlikely]] {
            ::fixy::FixedText<::fixy::thread::ThreadName::capacity> const shown = text_of(name);
            ::fixy::fatal("test_vigil_thread_names: /proc/self/task still lists the thread {} after {} sleeps of the "
                          "wait for its end\n",
                          shown.view(), kEndSleeps);
        }
        CRUCIBLE_TEST_ASSERT(kTest, pause.sleep_for(kEndPollNanos).is_ok());
        return ::foundation::os::ParkOutcome::woke;
    };
    static_cast<void>(
        ::foundation::os::WaitEngine::spin_then_park(::foundation::os::WaitBudget::zero(), has_none, sleep));
}

// Waits until /proc/self/task lists no thread of the pipeline.
void wait_until_no_pipeline_thread() noexcept {
    for (::fixy::thread::ThreadName const& name : kPipelineNames.view())
        wait_until_no_thread_named(name);
}

}  // namespace

namespace test_vigil {

void test_each_pipeline_thread_has_its_name() {
    // The Vigils of the cases before this case ended, and the listing can
    // still hold a thread of their pipelines.
    wait_until_no_pipeline_thread();
    {
        crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        divrig::feed_one_region(vigil, 0);
        crucible::test::flush_and_wait_region_published(kTest, vigil);
        for (::fixy::thread::ThreadName const& name : kPipelineNames.view())
            CRUCIBLE_TEST_ASSERT(kTest, count_threads_named(name) == 1);
    }
    // The end of the Vigil joins each thread of its pipeline, and the kernel
    // then removes each thread from the listing.
    wait_until_no_pipeline_thread();
    ::fixy::check::pass(kTest, "each thread of the pipeline of a Vigil has its name, and none is left after the end\n");
}

}  // namespace test_vigil
