#pragma once

// The proof of the global ids of the calling thread (crucible/perf/GlobalId.h).
//
// A sense gives its programs the global ids of the process and of the thread
// that they watch.  A wrong id gives no error: the programs then count a
// different task of the host, or nothing.  So a load takes a GlobalTask, and
// only GlobalTaskDoor of crucible/perf/detail/BpfHub.h makes one.
//
// The source
//   The program of caller_ids.bpf.c returns the word of
//   bpf_get_current_pid_tgid.  The kernel runs it in the thread that asks for
//   the run, so the word holds the ids of that thread.  judge_caller_word
//   judges the word one time, and after it no code asks again.
//
// The life
//   A GlobalTask lives in the frame of its door.  It has no copy and no move,
//   so no object keeps it.  A child of a fork has other ids, and it gets them
//   from its own call of the door.  A second thread does the same.

#include <crucible/perf/GlobalId.h>

#include <fixy/Core.h>
#include <foundation/Pinned.h>

#include <cstdint>

namespace crucible::perf::detail {

// The context of the program of caller_ids.bpf.c.  Its layout is the wire
// contract with struct caller_ids_args there.
struct CallerIdsArgs {
    // The id of the process in the high half and the id of the thread in the
    // low half.  A program that did not run leaves zero.
    std::uint64_t pid_tgid = 0;
};

// The limit of the ids of a 64-bit kernel: PID_MAX_LIMIT of
// include/linux/threads.h.  Each id is below it.
inline constexpr std::uint32_t kPidLimit = std::uint32_t{4} * 1024 * 1024;

// The reason that a word names no thread of a process.
enum class CallerWordRefusal : std::uint8_t {
    // An id of zero, which only the idle task has.
    idle_task = 1,
    // An id at the limit or above it, such as the half of an error word.
    past_the_limit,
};

// The two ids of a judged word.
struct CallerIds {
    GlobalProcessId process{};
    GlobalThreadId thread{};
};

// The ids of word, the word that the program wrote.
[[nodiscard]] constexpr ::fixy::Result<CallerIds, CallerWordRefusal> judge_caller_word(std::uint64_t word) noexcept {
    auto const process = ::fixy::wrapping_narrow<std::uint32_t>(word >> 32U);
    auto const thread = ::fixy::wrapping_narrow<std::uint32_t>(word);
    bool const is_idle = process == 0 || thread == 0;
    bool const is_past_the_limit = process >= kPidLimit || thread >= kPidLimit;
    if (is_idle || is_past_the_limit) {
        return ::fixy::err(is_idle ? CallerWordRefusal::idle_task : CallerWordRefusal::past_the_limit);
    }
    return CallerIds{.process = GlobalProcessId{process}, .thread = GlobalThreadId{thread}};
}

class GlobalTaskDoor;

// The global ids of the thread that called the door (the head of this file).
class GlobalTask final : ::foundation::NonMovable<GlobalTask> {
public:
    [[nodiscard]] GlobalProcessId process() const noexcept { return ids_.process; }
    [[nodiscard]] GlobalThreadId thread() const noexcept { return ids_.thread; }

private:
    friend class GlobalTaskDoor;
    explicit GlobalTask(CallerIds ids) noexcept : ids_{ids} {}

    CallerIds ids_;
};

// The borrow of a GlobalTask in the frame of its door.
using GlobalTaskRef = ::fixy::Ref<GlobalTask const>;

}  // namespace crucible::perf::detail
