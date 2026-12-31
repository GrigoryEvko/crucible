#pragma once

// A start and an end of the sense hub that let the caller go on.
//
//   start_sense_hub(ctx, roots, options)
//                  loads the programs on the caller, and attaches them on a thread:
//                  the StartingSenseHub, or no value when the kernel refuses the
//                  load
//   std::move(starting).wait(ctx, roots)
//                  waits for the attach, and gives the SenseHub
//   std::move(starting).end()
//                  gives the start up with no wait: the EndingSenseHub of its hub
//   end_sense_hub(ctx, hub)
//                  ends the hub on a thread: the EndingSenseHub
//   std::move(ending).wait()
//                  waits for the end of the hub
//
// Rights of the thread
//   The thread of a start takes the rights of its caller at the start, and it uses them
//   until the wait.  So a program that gives up its rights waits first.
//     - capset changes one thread.  After a capset of the caller, the thread still has the
//       rights that the caller gave up.
//     - setuid changes each thread of the process.  After it, the kernel refuses the rest of
//       the attaches, so the hub lacks programs, and its ranges say so.
//     - chroot changes the root of the process.  The thread then finds no file of /proc and
//       of /sys, and the wait can give no hub.
//     - unshare(CLONE_NEWUSER) gives einval while the process has a second thread.
//   An EndingSenseHub has such a thread too, until its wait.  After a wait that loaded the next
//   form, the thread can still close the refused one, until the end of the hub.
//
// Why
//   The kernel patches its code for each attached program, and it waits for each CPU
//   at each patch.  At the end of a program it waits for the readers of that program.
//   The two waits grow with the CPUs of the host, and no call of the kernel does many
//   programs in one step.  On a host of 224 CPUs, load_sense_hub keeps its caller for some
//   270 ms and the end of that hub for three seconds.  Here a thread waits in place of the
//   caller.  A start keeps the caller for some 60 ms, the time of the loads, and an end for
//   0.2 ms.
//
// Start
//   The loads tell whether the process has the rights and whether the kernel takes the
//   programs.  They run on the caller, so a refusal comes at once.  A StartingSenseHub
//   has no read and no window.  Only wait() gives the SenseHub, after the attach of each
//   program, so no code reads a counter that no program fills yet.
//
//   A start with no options names the traced functions (kStartOptions), because the hub then
//   ends sooner and each other system call of the host pays nothing.  Their counts begin
//   later than the counts of the tracepoints, about 110 ms later on a host of 224 CPUs.  A
//   caller who needs the counts first names the tracepoints.  Options that the caller gives
//   take the default of LoadOptions, the tracepoints, so kQuietLoad gives the tracepoints
//   too.  A quiet start with the traced functions copies kStartOptions and sets its reports.
//
//   A thread of the program that is in a system call at the end of the attach widens the
//   range of its group by one, and a thread that runs there widens each group of the system
//   calls (LoadOptions.h).  The two threads of the start widen nothing.
//
//   The kernel can refuse the attach of a form that it loaded.  Then wait() loads the next
//   form of the list on its caller, as load_sense_hub does.  The thread closes the refused form
//   beside that, which takes as long as the end of a hub: up to some two seconds on a host of
//   224 CPUs.  The wait does not stand still for it.  The new hub keeps the thread, and the end
//   of that hub waits for it: the wait of its EndingSenseHub, or the destructor of a SenseHub on
//   its caller.  Only when no form comes up, wait() itself waits for the refused one.
//
//   A program that does not want the hub any more gives the start up with end().  The thread
//   then closes the hub, also when it still attaches, and the caller goes on with the
//   EndingSenseHub.
//
// End
//   The thread closes each program and each map.  The hub counts nothing for its caller
//   any more, because the end takes the SenseHub.  A hub that starts while another one ends
//   has programs and maps of its own, and its attach can wait for the end of the other
//   one in the kernel.  It counts the calls of the thread that ends the other hub.
//
// Life
//   No thread outlives its owner, which is a handle or the next hub of a refused form.  So each
//   handle is linear, and the rule must-consume refuses a StartingSenseHub with no wait() and
//   no end(), and an EndingSenseHub with no wait().  Then each line that can stand still for a
//   thread names it.  The wait of an EndingSenseHub whose has_ended() is true takes no time.
//
//   A handle that ends as a plain member of its owner still closes its hub, and its destructor
//   waits for that.  An Option ends the process when it ends with a handle in it, as with each
//   linear value (foundation/core/Choice.h).  So an owner with an Option of a handle takes the
//   handle out before its own end.
//
//   An exit of the process leaves no attach, also while the thread attaches or closes a hub.
//   exit() waits for a handle in a static object, through its destructor.  It runs no destructor
//   for a handle in a frame, and _exit and a signal run none at all.  Then no code of the
//   program waits, and the kernel closes the programs as a part of the exit.  So the process
//   ends later by the time that the end of the hub takes, and its parent sees the exit after the
//   last attach is gone.  The memory of the programs and of the maps can go a little later.
//
//   A child of a fork has a copy of the handle and no thread.  There has_ended() is true, and
//   wait() gives no value at once, with a line that names the reason.
//
//   The child keeps no attach (fixy/os/UnsharedHandle.h).  So the end of the hub in the parent
//   stops each program, also while the child lives.  One attach can stay in the child: the one
//   that the thread opens or closes at the moment of the fork.  Then that one program runs on
//   for a hub that no code reads, until the child ends.  The child also holds copies of the
//   programs and of the maps that a thread works on at the fork, and no handle of the child
//   names them.  They stay loaded until the child ends, and they count nothing.

#include <crucible/perf/LoadOptions.h>
#include <crucible/perf/SenseHub.h>

#include <fixy/Core.h>
#include <foundation/Linear.h>

namespace crucible::perf {

namespace detail {

// The part of a handle on the heap: the state of a hub, and the thread that attaches or ends
// it (src/perf/SenseHubStart.cpp).
struct HubJob;

// The door to the constructors of the two handles.  Only start_sense_hub and
// end_sense_hub call it.
struct HubThreadDoor;

}  // namespace detail

// The options of a start that names nothing: the traced functions.
inline constexpr LoadOptions kStartOptions{.system_calls = SystemCallForm::traced_functions};

// A hub that ends on a thread (the end).
class [[nodiscard]][[= ::foundation::linear::linear{}]] EndingSenseHub final {
public:
    EndingSenseHub(EndingSenseHub const&) = delete("one handle owns the thread of an end");
    EndingSenseHub& operator=(EndingSenseHub const&) = delete("one handle owns the thread of an end");
    EndingSenseHub(EndingSenseHub&&) noexcept;
    EndingSenseHub& operator=(EndingSenseHub&&) = delete("an assignment would drop the end that it replaces");
    ~EndingSenseHub();

    // True when the hub ended, and in a child of a fork.  One atomic load.
    [[nodiscard]] bool has_ended() const noexcept;

    // Waits for the end of the hub.  In a child of a fork it returns at once.
    void wait() && noexcept;

private:
    friend struct detail::HubThreadDoor;

    explicit EndingSenseHub(::fixy::Option<::fixy::Box<detail::HubJob>> job,
                            ::fixy::Option<::fixy::Box<detail::HubJob>> refused) noexcept;

    // No job for an end that ran on the caller.
    ::fixy::Option<::fixy::Box<detail::HubJob, ::fixy::HandedOn>> job_;
    // The thread of a refused form that the hub kept.
    ::fixy::Option<::fixy::Box<detail::HubJob, ::fixy::HandedOn>> refused_;
};

// A hub whose programs attach on a thread (the start).
class [[nodiscard]][[= ::foundation::linear::linear{}]] StartingSenseHub final {
public:
    StartingSenseHub(StartingSenseHub const&) = delete("one handle owns the thread of a start");
    StartingSenseHub& operator=(StartingSenseHub const&) = delete("one handle owns the thread of a start");
    StartingSenseHub(StartingSenseHub&&) noexcept;
    StartingSenseHub& operator=(StartingSenseHub&&) = delete("an assignment would drop the start that it replaces");
    ~StartingSenseHub();

    // True when the attach is at its end, so a wait takes no time unless the kernel
    // refused it.  True in a child of a fork, whose copy has no thread.  One atomic load.
    [[nodiscard]] bool has_ended() const noexcept;

    // Waits for the attach, and gives the hub.  No value means that the hub is
    // unavailable, and the reason is already reported.  The hub is the one that
    // load_sense_hub gives, and each read of it is a read of memory on the caller.  A thread is
    // left only after a refused form, which it closes (the start).  The call runs on the thread
    // of the start.
    [[nodiscard]] ::fixy::Option<SenseHub> wait(::fixy::InitLoadCtx const& ctx,
                                                ::foundation::os::RootSetRef const& roots) && noexcept;

    // Gives the start up.  The thread closes the hub, and the call waits for nothing.  The
    // handle of that end is the owner of the thread, and its wait() is the one that waits.  An
    // exit of the process after the call leaves no attach, and only the process ends later (the
    // life).
    [[nodiscard]] EndingSenseHub end() && noexcept;

private:
    friend struct detail::HubThreadDoor;

    explicit StartingSenseHub(LoadOptions const& options, ::fixy::Box<detail::HubJob> job) noexcept;

    // The options of the start, with the form of the programs that the thread attaches.
    LoadOptions options_{};
    // No job after a move or a wait.  The constructors set the member, as in SenseHub.
    ::fixy::Option<::fixy::Box<detail::HubJob, ::fixy::HandedOn>> job_;
};

// The start of the hub (the start).  No value means that the kernel refused the load, or
// that no thread started, and a line on stderr tells which, unless the reports of the
// options are none.
[[nodiscard]] ::fixy::Option<StartingSenseHub> start_sense_hub(::fixy::InitLoadCtx const& ctx,
                                                               ::foundation::os::RootSetRef const& roots,
                                                               LoadOptions const& options = kStartOptions) noexcept;

// The end of hub (the end).  When no thread starts, the end runs on the caller, and the
// handle then holds no thread.
[[nodiscard]] EndingSenseHub end_sense_hub(::fixy::InitLoadCtx const& ctx, SenseHub hub) noexcept;

}  // namespace crucible::perf
