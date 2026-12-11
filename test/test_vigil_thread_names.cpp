// The names of the threads of the background pipeline of a Vigil.
//
// A Vigil starts its pipeline thread, and the pipeline thread starts the four
// stage threads.  Each thread takes its name at its start, from the thread
// door (BackgroundThread::pipeline_thread_name and the four names of the
// stages), before it runs its stage.  The publish of a region is the work of
// the last stage, and that stage runs on the output of each other stage.  So
// after a region is published, each of the five threads has its name.  The
// test reads the name of each thread of the process from /proc/self/task:
// each of the five names names one thread while the Vigil lives, and no
// thread after its end.

#include "vigil_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "test_harness.h"

#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[kernel-lists-threads]: the kernel lists the threads of the process and their names in /proc")
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace {

// The count of the threads of the process whose name is name.  The kernel
// gives each name with a line feed after it.  Complexity: linear in the
// threads of the process.
std::uint32_t count_threads_named(char const* name) noexcept {
    std::uint32_t count = 0;
    DIR* const tasks = ::opendir("/proc/self/task");
    if (tasks == nullptr) return 0;
    while (dirent const* const entry = ::readdir(tasks)) {
        if (entry->d_name[0] == '.') continue;
        // The prefix, a name of a directory entry (at most 255 bytes) and /comm.
        char path[16 + 256 + 8]{};
        ::snprintf(path, sizeof(path), "/proc/self/task/%s/comm", entry->d_name);
        int const file = ::open(path, O_RDONLY | O_CLOEXEC);
        if (file < 0) continue;
        char text[32]{};
        ssize_t const length = ::read(file, text, sizeof(text) - 1);
        static_cast<void>(::close(file));
        if (length > 0 && text[length - 1] == '\n') text[length - 1] = '\0';
        if (length > 0 && ::strcmp(text, name) == 0) ++count;
    }
    static_cast<void>(::closedir(tasks));
    return count;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using crucible::BackgroundThread;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The five names of the threads of the pipeline.
constexpr ::fixy::FixedArray<::fixy::thread::ThreadName, 5> kPipelineNames{
    BackgroundThread::pipeline_thread_name, BackgroundThread::drain_thread_name,   BackgroundThread::detect_thread_name,
    BackgroundThread::build_thread_name,    BackgroundThread::publish_thread_name,
};

}  // namespace

namespace test_vigil {

void test_each_pipeline_thread_has_its_name() {
    {
        crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        divrig::feed_one_region(vigil, 0);
        crucible::test::flush_and_wait_region_published(kTest, vigil);
        for (::fixy::thread::ThreadName const& name : kPipelineNames.view())
            CRUCIBLE_TEST_ASSERT(kTest, count_threads_named(name.c_str()) == 1);
    }
    // The end of the Vigil joins each thread of its pipeline.
    for (::fixy::thread::ThreadName const& name : kPipelineNames.view())
        CRUCIBLE_TEST_ASSERT(kTest, count_threads_named(name.c_str()) == 0);
    ::fixy::check::pass(kTest, "each thread of the pipeline of a Vigil has its name, and none is left after the end\n");
}

}  // namespace test_vigil
