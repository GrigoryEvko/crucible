#pragma once

// The count of the preemptions of the thread that records, as the kernel keeps it.
//
// The kernel counts each switch that takes a thread off its CPU while the thread
// can still run, an involuntary switch.  A park, a sleep or a wait of a thread is
// a voluntary switch and does not count.  The file /proc/self/task/TID/status gives
// the count in its line nonvoluntary_ctxt_switches.  Of the files of a thread, only
// status and sched hold the count, and sched is the larger one.
//
// The read needs no capability and loads no program.
//
// The id of the thread
//   gettid gives the id of a thread in its own pid namespace.  A container that
//   mounts a /proc of its own holds the same ids.  In a container with the /proc of
//   its parent, the id names no thread or a different one.  The line NSpid of the
//   file ends with the id of the thread in its own namespace, so each read compares
//   that id, and the file of a different thread gives no count.  A kernel with no
//   pid namespaces writes no such line, and its ids are the ids of gettid.
//
// The files
//   A counter opens the folder of the threads one time, at the start of the
//   process.  It opens the file of a thread at the first read for a claim and
//   keeps it open, so each later read opens nothing.  The open file names the
//   thread and not its id: after the end of the thread each read fails, also when
//   the kernel gave the id to a new thread.
//
// The claim
//   A counter follows one claim of a recorder (crucible/warden/RecordingClaim.h).
//   The first count of a claim goes on from no count before it, also when the same
//   thread held an earlier claim.  So a read gives a FirstCount or a NextCount, and
//   a reader cannot take the one for the other.
//
// No count
//   Each read that gives no count gives its reason, and no reason is a count of
//   zero.

#include <crucible/warden/RecordingClaim.h>
#include <crucible/warden/ThreadFolder.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::warden {

// The reason that a read gives no count.
enum class NoPreemptionCount : std::uint8_t {
    // No thread records yet, so there is no thread to read.
    no_thread = 1,
    // The counter has no folder of the threads: a host with no /proc, or a
    // counter that no start opened.
    no_task_folder,
    // The thread ended, or the folder never held it.
    thread_ended,
    // The open or the read of the file failed for another reason.
    read_failed,
    // The text of the file has no whole line with a count.
    no_count,
    // The file belongs to a different thread, whose id in the namespace of the
    // folder is the id that the read asked for.
    other_thread,
    // The claim changed while the read ran, so the count can hold preemptions from outside
    // it.
    claim_changed,
};

// The involuntary switches of one thread since its start.
enum class PreemptionCount : std::uint64_t {
};

// The first count of a claim, which goes on from no count before it.
struct FirstCount {
    PreemptionCount count{0};
};

// A count that goes on from the count of the read before it, for the same claim.
struct NextCount {
    PreemptionCount count{0};
};

using CountedPreemptions = ::fixy::OneOf<FirstCount, NextCount>;

// The value of the line of status that starts with key, or no value for a text with no
// such whole line.  The kernel ends each line with a newline.  So a line with none is one
// that the room of the text cut, and its number can lack its last digits.
// Complexity: linear in the text.
[[nodiscard]] constexpr ::fixy::Option<::fixy::TextView> value_of_whole_line(::fixy::TextView status,
                                                                             ::fixy::TextView key) noexcept {
    ::fixy::TextView rest = status;
    while (rest.size() != 0) {
        CRUCIBLE_LET_ELSE(newline, ::fixy::find(rest, '\n'), ::fixy::none);
        ::fixy::TextView const line = rest.window(0, newline).value_or(::fixy::TextView{});
        if (::fixy::starts_with(line, key)) return line.window(key.size(), line.size() - key.size());
        rest = rest.window(newline + 1, rest.size() - newline - 1).value_or(::fixy::TextView{});
    }
    return ::fixy::none;
}

// The involuntary switches that a status text of a thread holds, or no value for a
// text with no such whole line, or with a line that holds no number of 64 bits.
[[nodiscard]] constexpr ::fixy::Option<PreemptionCount> involuntary_switches_of(::fixy::TextView status) noexcept {
    return value_of_whole_line(status, "nonvoluntary_ctxt_switches:\t")
        .and_then([](::fixy::TextView digits) noexcept { return ::fixy::parse<std::uint64_t>(digits).ok(); })
        .map([](std::uint64_t count) noexcept { return PreemptionCount{count}; });
}

// True when status is the text of thread: the last id of its line NSpid is the id of
// thread in the namespace of the thread, or the kernel writes no such line.
[[nodiscard]] constexpr bool is_status_of(::fixy::TextView status, RecordingThread thread) noexcept {
    return value_of_whole_line(status, "NSpid:\t")
        .match(
            [thread](::fixy::TextView ids) noexcept {
                ::fixy::TextView last = ids;
                for (::fixy::Option<std::size_t> tab = ::fixy::find(last, '\t'); tab.is_some();
                     tab = ::fixy::find(last, '\t')) {
                    std::size_t const next = ::fixy::Option<std::size_t>{tab}.value_or(0) + 1;
                    last = last.window(next, last.size() - next).value_or(::fixy::TextView{});
                }
                return ::fixy::parse<std::uint32_t>(last).ok() == ::fixy::some(std::to_underlying(thread));
            },
            []() noexcept { return true; });
}

// A read of a count opens a file at its first call for a claim, and it can wait in
// the kernel.
template <class Ctx>
concept CtxFitsPreemptionRead =
    ::foundation::effects::IsCtx<Ctx> && ::fixy::fs::CtxAdmitsFs<Ctx>
    && ::foundation::effects::CtxAdmits<
        Ctx, ::foundation::effects::Row<::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>>;

// The counter of the preemptions of the thread of one claim at a time.  One thread reads
// it.  A default counter has no folder, and each read of it says so.
class PreemptionCounter {
public:
    PreemptionCounter() noexcept = default;

    // The count of the thread of claim since the start of that thread, or the reason for
    // no count.  A read for a claim other than the one of the last count opens the file
    // of the thread.  A read with no count ends the claim for the counter, so the next
    // read opens the file again and gives a first count.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsPreemptionRead<Ctx>
    [[nodiscard]] ::fixy::Result<CountedPreemptions, NoPreemptionCount> read(Ctx const& ctx,
                                                                             RecordingClaim claim) noexcept {
        bool const goes_on = !claim.is_none() && followed_ == claim;
        followed_ = RecordingClaim{};
        return read_count_(ctx, claim, goes_on).map([this, claim, goes_on](PreemptionCount count) noexcept {
            followed_ = claim;
            return goes_on ? CountedPreemptions{NextCount{count}} : CountedPreemptions{FirstCount{count}};
        });
    }

    // The counter of the threads whose folders stand in threads, beneath a root of roots.
    // A set with no root of that path and a folder that does not open give a counter with
    // no folder.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsPreemptionRead<Ctx>
    [[nodiscard]] static PreemptionCounter open(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                                ThreadFolder const& threads) noexcept {
        using Rooted = ::fixy::fs::RootedPath<::fixy::fs::read_root_rights>;
        PreemptionCounter counter{};
        counter.tasks_ = ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots, threads.path())
                             .match(
                                 [&ctx](Rooted rooted) noexcept {
                                     return ::fixy::fs::open_directory_at(ctx, rooted)
                                         .match([](TaskFolder opened) noexcept { return opened; },
                                                [](::foundation::os::Errno) noexcept { return TaskFolder{}; });
                                 },
                                 [](::foundation::os::RootRefusal) noexcept { return TaskFolder{}; });
        return counter;
    }

private:
    using TaskFolder = ::fixy::fs::DirectoryHandleOf<::fixy::fs::read_root_rights>;
    using StatusFile = ::fixy::fs::FileOf<::fixy::fs::read_only>;

    // The room of a status text.  The text holds a mask of the CPUs and of the memory
    // nodes, so it grows with the host: 1,600 bytes on 224 CPUs.
    static constexpr std::size_t kMostStatusBytes = 8192;

    // The reason that an error of the kernel gives.  An empty handle of the folder gives
    // ebadf with no call.
    [[nodiscard]] static constexpr NoPreemptionCount refusal_of_(::foundation::os::Errno error) noexcept {
        using ::foundation::os::Errno;
        bool const has_ended = error == Errno::esrch || error == Errno::enoent;
        if (has_ended) return NoPreemptionCount::thread_ended;
        return error == Errno::ebadf ? NoPreemptionCount::no_task_folder : NoPreemptionCount::read_failed;
    }

    // The count of the thread of claim, from the open file when the claim goes on.
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] ::fixy::Result<PreemptionCount, NoPreemptionCount> read_count_(Ctx const& ctx, RecordingClaim claim,
                                                                                 bool goes_on) noexcept {
        if (claim.is_none()) return ::fixy::err(NoPreemptionCount::no_thread);
        if (!goes_on) {
            CRUCIBLE_TRY(opened, open_status_(ctx, claim.thread()));
            status_ = std::move(opened);
        }
        return read_open_file_(ctx, claim.thread());
    }

    // The status file of thread beneath the folder of the threads.
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] ::fixy::Result<StatusFile, NoPreemptionCount> open_status_(Ctx const& ctx,
                                                                             RecordingThread thread) const noexcept {
        ::foundation::os::PathText<32> path{};
        bool const is_built =
            path.append_decimal(std::to_underlying(thread)).is_ok() && path.append(::fixy::CText{"/status"}).is_ok();
        if (!is_built) return ::fixy::err(NoPreemptionCount::read_failed);
        return ::fixy::fs::mint_file_at<::fixy::fs::read_only>(ctx, tasks_.ref(), path.c_text())
            .map([](::fixy::Linear<StatusFile> opened) noexcept { return std::move(opened).consume(); })
            .map_err(refusal_of_);
    }

    // The count in the text of status_, from its start, when it is the text of thread.
    // The kernel makes the text at each read.
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] ::fixy::Result<PreemptionCount, NoPreemptionCount>
    read_open_file_(Ctx const& ctx, RecordingThread thread) const noexcept {
        auto [bytes_read, bytes] =
            ::fixy::build_fixed_array<std::byte, kMostStatusBytes>([&ctx, &file = status_](auto run) noexcept {
                return ::fixy::fs::read_full_at(ctx, file.ref(), std::move(run), ::fixy::fs::FileOffset{0});
            });
        CRUCIBLE_TRY(count, std::move(bytes_read).map_err(refusal_of_));
        ::fixy::FixedText<kMostStatusBytes> text{};
        for (std::byte const byte : bytes.view().window(0, count).value_or(::fixy::View<std::byte const>{})) {
            if (text.append(::fixy::bit_cast<char>(byte)).is_err()) break;
        }
        if (!is_status_of(text.view(), thread)) return ::fixy::err(NoPreemptionCount::other_thread);
        return involuntary_switches_of(text.view()).ok_or(NoPreemptionCount::no_count);
    }

    TaskFolder tasks_{};
    StatusFile status_{};
    // The claim of the last count, or no claim after a read with no count.
    RecordingClaim followed_{};
};

}  // namespace crucible::warden
