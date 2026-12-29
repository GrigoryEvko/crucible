// The compile-time checks of crucible/warden/PreemptionCounter.h.

#include <crucible/warden/PreemptionCounter.h>

#include <concepts>
#include <type_traits>

namespace crucible::warden {

// The last lines of a status text of Linux 7.2.
static_assert(involuntary_switches_of("Name:\tmain\nMems_allowed_list:\t0\nvoluntary_ctxt_switches:\t31\n"
                                      "nonvoluntary_ctxt_switches:\t1846\n")
              == ::fixy::some(PreemptionCount{1846}));
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t0\n") == ::fixy::some(PreemptionCount{0}));
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t18446744073709551615\n")
              == ::fixy::some(PreemptionCount{~std::uint64_t{0}}));

// A text with no count gives no value, and never zero.
static_assert(involuntary_switches_of("").is_none());
static_assert(involuntary_switches_of("Name:\tmain\nvoluntary_ctxt_switches:\t31\n").is_none());
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t\n").is_none());
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t12x\n").is_none());
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t18446744073709551616\n").is_none());

// A line with no newline is a line that the room of the text cut.  12 can be the start of
// 12999, so it is no count.
static_assert(involuntary_switches_of("nonvoluntary_ctxt_switches:\t12").is_none());
static_assert(involuntary_switches_of("Name:\tmain\nnonvoluntary_ctxt_switches:\t18446744073709551615").is_none());

// The name of a thread is a text of the program.  The kernel writes it after the key
// Name on its own line, so a name that spells the key of the count is no count.
static_assert(involuntary_switches_of("Name:\tnonvoluntary_ctxt_switches:\t7\nnonvoluntary_ctxt_switches:\t3\n")
              == ::fixy::some(PreemptionCount{3}));

// The last id of the line NSpid is the id of the thread in its own namespace.  The first
// one is the id in the namespace of the folder.
static_assert(is_status_of("Pid:\t41\nNSpid:\t41\n", RecordingThread{41}));
static_assert(is_status_of("NSpid:\t9041\t800\t41\n", RecordingThread{41}));
static_assert(!is_status_of("NSpid:\t41\t800\n", RecordingThread{41}));
static_assert(!is_status_of("NSpid:\t41\t9\n", RecordingThread{41}));
static_assert(!is_status_of("NSpid:\t\n", RecordingThread{41}));
static_assert(!is_status_of("NSpid:\t41x\n", RecordingThread{41}));
// A kernel with no pid namespaces writes no such line.
static_assert(is_status_of("Name:\tmain\nPid:\t41\n", RecordingThread{41}));

// A bare number is no count, and no count is a first or a next one with no word of it.
static_assert(!std::is_convertible_v<std::uint64_t, PreemptionCount>
              && !std::is_convertible_v<PreemptionCount, CountedPreemptions>
              && !std::is_convertible_v<FirstCount, NextCount> && !std::is_convertible_v<NextCount, FirstCount>);

// A read opens a file and can wait in the kernel.  The hot foreground, the observe
// context of a clock alone and the drain context do not read.
static_assert(CtxFitsPreemptionRead<::fixy::InitLoadCtx> && CtxFitsPreemptionRead<::fixy::BgLoadCtx>
              && CtxFitsPreemptionRead<::fixy::TestRunnerCtx>);
static_assert(!CtxFitsPreemptionRead<::fixy::HotFgCtx> && !CtxFitsPreemptionRead<::fixy::BgObserveCtx>
              && !CtxFitsPreemptionRead<::fixy::BgDrainCtx> && !CtxFitsPreemptionRead<int>);

// One counter owns its two files.
static_assert(!std::is_copy_constructible_v<PreemptionCounter>
              && std::is_nothrow_move_constructible_v<PreemptionCounter>);

}  // namespace crucible::warden
