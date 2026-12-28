// The compile-time checks of crucible/perf/detail/GlobalTask.h.

#include <crucible/perf/detail/GlobalTask.h>

#include <fixy/os/Process.h>

#include <type_traits>

namespace crucible::perf::detail {

// The two kinds of ids do not mix.
static_assert(!std::is_convertible_v<::fixy::process::ProcessId, GlobalProcessId>);
static_assert(!std::is_convertible_v<::fixy::process::ThreadId, GlobalThreadId>);
static_assert(!std::is_convertible_v<GlobalThreadId, GlobalProcessId>);

// Only the door makes a GlobalTask, and no object keeps one.
static_assert(!std::is_default_constructible_v<GlobalTask> && !std::is_constructible_v<GlobalTask, CallerIds>);
static_assert(!std::is_copy_constructible_v<GlobalTask> && !std::is_move_constructible_v<GlobalTask>);

// The word that the kernel gives for a process and a thread.
consteval std::uint64_t word_of(std::uint32_t process, std::uint32_t thread) {
    return (std::uint64_t{process} << 32U) | thread;
}

// The refusal of a word, or no value for a word that names a thread.
consteval ::fixy::Option<CallerWordRefusal> refusal_of(std::uint64_t word) { return judge_caller_word(word).err(); }

// The high half is the process and the low half is the thread.
static_assert(judge_caller_word(word_of(41, 43)).is_ok_and([](CallerIds ids) noexcept {
    return ids.process == GlobalProcessId{41} && ids.thread == GlobalThreadId{43};
}));
static_assert(judge_caller_word(word_of(kPidLimit - 1, kPidLimit - 1)).is_ok());

// A program that did not run leaves zero, and zero is also the id of the idle
// task.  A filter with it would count each idle switch of the host.
static_assert(refusal_of(0) == ::fixy::some(CallerWordRefusal::idle_task));
static_assert(refusal_of(word_of(0, 43)) == ::fixy::some(CallerWordRefusal::idle_task));
static_assert(refusal_of(word_of(41, 0)) == ::fixy::some(CallerWordRefusal::idle_task));

// The helper gives -EINVAL when the kernel has no current task.
static_assert(refusal_of(~std::uint64_t{0} - 21) == ::fixy::some(CallerWordRefusal::past_the_limit));
static_assert(refusal_of(word_of(kPidLimit, 43)) == ::fixy::some(CallerWordRefusal::past_the_limit));
static_assert(refusal_of(word_of(41, kPidLimit)) == ::fixy::some(CallerWordRefusal::past_the_limit));

}  // namespace crucible::perf::detail
