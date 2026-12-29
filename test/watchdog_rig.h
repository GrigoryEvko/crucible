#pragma once

// The threads, the claims and the counts of a test of the deadline watchdog.
//
// PlantedThreadCounts is a folder in the shape of /proc/self/task, whose counts a test
// writes.  The kernel counts the preemptions of a thread, so a test of a verdict on real counts
// needs a busy CPU and some luck.  A counter of crucible/warden/PreemptionCounter.h
// opens the folder that its caller names.  So a test gives it this folder, plants the
// count of each thread, and knows the verdict.
//
// A file keeps its place when a count is planted again, so a counter that holds it open
// reads the next count.  Plant only while no observation runs.

#include <crucible/warden/PreemptionCounter.h>
#include <crucible/warden/RecordingClaim.h>
#include <crucible/warden/ThreadFolder.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "bounded_wait.h"
#include "scratch_dir.h"

#include <cstdint>
#include <utility>

namespace crucible::test {

// The id of the calling thread, as the watchdog names a thread.
[[nodiscard]] inline ::crucible::warden::RecordingThread this_recording_thread() noexcept {
    constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    return ::crucible::warden::RecordingThread{std::to_underlying(::fixy::process::current_thread(test))};
}

class PlantedThreadCounts final {
public:
    PlantedThreadCounts() noexcept
        : folder_{make_scratch_directory(kTest_).expect("the planted folder opens its scratch directory")} {}

    // The folder, for the start of a counter.
    [[nodiscard]] ::crucible::warden::ThreadFolder folder() const noexcept {
        return ::crucible::warden::ThreadFolder::planted(
            kTest_,
            ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(folder_.path().view()))
                .expect("the path of the scratch directory passes the checks of a path"));
    }

    // Gives thread the count, in a status text whose line NSpid holds the id of thread.
    void plant(::crucible::warden::RecordingThread thread, std::uint64_t count) const noexcept {
        ::fixy::FixedText<24> id{};
        static_cast<void>(::fixy::format(id, "{}", std::to_underlying(thread)).expect("an id fits its text"));
        plant_as(thread, id.view(), count);
    }

    // Gives thread the count, in a status text with the ids of a thread of a different
    // pid namespace, from the outer one to the inner one with a tab between them.
    void plant_as(::crucible::warden::RecordingThread thread, ::fixy::TextView ids,
                  std::uint64_t count) const noexcept {
        ::foundation::os::PathText<32> path{};
        CRUCIBLE_TEST_ASSERT(kTest_, path.append_decimal(std::to_underlying(thread)).is_ok());
        ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const made =
            ::fixy::fs::make_directory_at(kTest_, folder_.ref(), path.c_text());
        CRUCIBLE_TEST_ASSERT(kTest_, made.is_ok() || made.err() == ::fixy::some(::foundation::os::Errno::eexist));
        CRUCIBLE_TEST_ASSERT(kTest_, path.append(::fixy::CText{"/status"}).is_ok());
        ::fixy::FixedText<256> text{};
        static_cast<void>(::fixy::format(text,
                                         "Name:\tplanted\nNSpid:\t{}\nvoluntary_ctxt_switches:\t3\n"
                                         "nonvoluntary_ctxt_switches:\t{}\n",
                                         ids, count)
                              .expect("a planted status fits its text"));
        ::fixy::fs::FileOf<Truncate> const file =
            ::fixy::fs::mint_file_at<Truncate>(kTest_, folder_.ref(), path.c_text())
                .expect("the planted status opens")
                .consume();
        CRUCIBLE_TEST_ASSERT(kTest_, ::fixy::fs::write_full(kTest_, file.ref(), text.view()).is_ok());
    }

private:
    using Truncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    static constexpr ::fixy::TestRunnerCtx kTest_{::foundation::effects::testing::test()};

    ::fixy::fs::TemporaryDirectory folder_{};
};

// The first claim of thread.
[[nodiscard]] constexpr ::crucible::warden::RecordingClaim
claim_of(::crucible::warden::RecordingThread thread) noexcept {
    return ::crucible::warden::RecordingClaim{}.next(thread);
}

// The counter of the threads of this process, beneath the host roots.
[[nodiscard]] inline ::crucible::warden::PreemptionCounter open_counter() noexcept {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    return ::crucible::warden::PreemptionCounter::open(startup, roots.ref(),
                                                       ::crucible::warden::ThreadFolder::of_this_process());
}

// The counter of the threads of planted.
[[nodiscard]] inline ::crucible::warden::PreemptionCounter open_planted(PlantedThreadCounts const& planted) noexcept {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    return ::crucible::warden::PreemptionCounter::open(test, roots.ref(), planted.folder());
}

// The id of a thread that ended, and that the kernel took out of /proc.  A join returns
// when the thread gave its stack back, and the kernel takes the entry of the thread away
// after that.  So this waits until the folder of the thread is gone.
[[nodiscard]] inline ::crucible::warden::RecordingThread id_of_an_ended_thread() noexcept {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<::crucible::warden::RecordingThread> cell{::crucible::warden::kNoRecordingThread};
    bool const is_run = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&cell]() noexcept {
                            cell.store_release(this_recording_thread());
                        }).is_ok();
    CRUCIBLE_TEST_ASSERT(test, is_run);
    ::crucible::warden::RecordingThread const ended = cell.load_acquire();

    ::fixy::FixedText<64> text{};
    static_cast<void>(
        ::fixy::format(text, "/proc/self/task/{}", std::to_underlying(ended)).expect("the path fits its text"));
    ::fixy::AbsolutePath const path =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(text.view()))
            .expect("the path of a thread passes the checks of a path");
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(test, ::fixy::fs::RootPlan{});
    bounded_wait::wait_for("the kernel takes the entry of a joined thread out of /proc/self/task", [&test, &roots,
                                                                                                    &path] {
        return ::fixy::fs::open_directory_at(test, ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots.ref(), path)
                                                       .expect("the set holds the root of /proc"))
                   .err()
            == ::fixy::some(::foundation::os::Errno::enoent);
    });
    return ended;
}

}  // namespace crucible::test
