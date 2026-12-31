#pragma once

// The report of a started thread to its starter.
//
//   report.rearm()                   the starter, before it starts the thread
//   report.keep_to_the_end(ctx)      the first act of the thread.  It is false when
//                                    the thread cannot keep the report, and the
//                                    report then tells the error number
//   report.tell_started(ctx)         the thread, when its work runs
//   report.tell_refused(ctx, error)  the thread, when a part of its start failed
//   report.wait(ctx)                 the starter: Unit when the work runs, or the
//                                    error number
//   report.outcome()                 the outcome with no wait.  With no word of the
//                                    thread, it is ecanceled
//
// Use
//   A thread that starts more threads, such as the thread of a pipeline, knows only
//   some time after its own start whether its work runs.  The starter waits for the
//   report, so it can give each refused start to its caller.
//
// Three outcomes
//   The thread tells that its work runs, or it tells an error number.  It can also
//   end before it tells one of the two, such as through a cancel of foreign code.  So
//   the thread keeps the report to its end (run_last_at_thread_exit of
//   foundation/os/ThreadExit.h), and the end of a thread that told nothing tells
//   ecanceled.  So each wait ends.  The first word counts, and a later one changes
//   nothing.
//
// Wait
//   The starter spins for kShortSpin of foundation/os/WaitBudget.h, and then it sleeps
//   on the word of the report, whose protocol loses no wake (SleeperWord of
//   foundation/os/SleeperWord.h).  The thread wakes it only when it sleeps.  The start of
//   the thread can take any time.  So the starter posts the open envelopes of its heap
//   before each sleep, and no block of another heap waits in its outbox while it sleeps
//   (foundation/alloc/Outbox.h).  The context owns Alloc for that (CtxMayAwaitStart).
//
// Life
//   The owner of the report joins the thread before the report ends, because the end
//   of the thread reads the report.  The report does not move, because the kernel and
//   the end of the thread reach it by its address.  One thread waits and one thread
//   tells.  A thread keeps one report, because it has one record of its end.
//
// Borrow
//   The record of the end holds the address of the report itself, and no door of the
//   class takes a borrow.  So the class states keeps_own_borrows{} of
//   foundation/core/TypeParts.h, and test/layer/checks/fixy/os/StartReport.cpp pins the
//   list of its doors.
//
// This header is in the layer X3_os of utils/rule-table.txt.  The bodies are in
// src/fixy/os/ThreadTasks.cpp, beside the start of the threads.

#include <fixy/os/Futex.h>
#include <foundation/Pinned.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/TypeParts.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace fixy::thread {

// A context that can wait for the report of a thread: it may use the futex, and it owns
// Alloc for the post of the outbox (the wait).
template <class Ctx>
concept CtxMayAwaitStart = ::fixy::futex::CtxMayUseFutex<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::keeps_own_borrows{}]] StartReport final
    : ::foundation::Pinned<StartReport> {
public:
    StartReport() noexcept : end_{::foundation::core::ErasedCall::of<&StartReport::tell_the_end_>(*this)} {}

    // Takes the outcome of an earlier start back.  No thread keeps the report at the
    // call.
    void rearm() const noexcept;

    // Keeps the report to the end of the calling thread (three outcomes).  False when
    // the C library refused the record of the end, which is then the outcome.
    // Complexity: one call of the C library.
    template <::fixy::futex::CtxMayUseFutex Ctx>
    [[nodiscard]] bool keep_to_the_end(Ctx const& /*ctx*/) const noexcept {
        return keep_();
    }

    // Tells the outcome, and wakes the starter when it sleeps.  Complexity: O(1), and
    // at most one system call.
    template <::fixy::futex::CtxMayUseFutex Ctx>
    void tell_started(Ctx const& /*ctx*/) const noexcept {
        tell_(Word::started, ::foundation::os::Errno::ecanceled);
    }
    template <::fixy::futex::CtxMayUseFutex Ctx>
    void tell_refused(Ctx const& /*ctx*/, ::foundation::os::Errno error) const noexcept {
        tell_(Word::refused, error);
    }

    // Waits for the outcome (the wait).
    template <CtxMayAwaitStart Ctx>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    wait(Ctx const& ctx) const noexcept {
        wait_(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        return outcome();
    }

    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    outcome() const noexcept {
        if (word_.holds<Word::started>()) return ::foundation::core::Unit{};
        return ::foundation::core::err(error_.load_acquire());
    }

private:
    // The word of the report.
    enum class Word : std::uint32_t {
        silent[[= ::foundation::os::waited_on{}]],
        started[[= ::foundation::os::ends_waits{}]],
        refused[[= ::foundation::os::ends_waits{}]],
    };

    [[nodiscard]] bool keep_() const noexcept;
    void tell_(Word word, ::foundation::os::Errno error) const noexcept;
    void wait_(::foundation::core::Alloc alloc) const noexcept;

    // The call of the record of the end, on the ending thread.
    static void tell_the_end_(StartReport& report) noexcept;

    // The two cells are mutable, because each door is const: the starter and the thread
    // share the report, and only the constructor writes the record of the end.
    mutable ::foundation::os::SleeperWord<Word> word_{Word::silent};
    // The error number of a refused start.  The thread writes it before the word.
    mutable ::foundation::core::Atomic<::foundation::os::Errno> error_{::foundation::os::Errno::ecanceled};
    ::foundation::core::ErasedCall const end_;
};

}  // namespace fixy::thread
