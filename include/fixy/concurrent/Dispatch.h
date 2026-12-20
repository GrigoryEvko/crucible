#pragma once

// The dispatch door: the door at the boundary of an outside dispatcher, such
// as the dispatcher of PyTorch, that runs the body of one dispatch.
//
//   run_dispatch(ctx, body)   opens a dispatch window on the calling thread,
//                             calls body(ctx) one time, closes the window,
//                             and gives the value of the body
//
// Window
//     The body of a dispatch reaches its owners through outside data, such as
//     the Vigil that the thread-local pointer of PyTorch names, so no walk of
//     its type sees them.  A flag of the calling thread carries the proof
//     instead: the door sets it when it opens the window and clears it when the
//     window closes.  A call of the door that finds the flag set is a nested
//     dispatch.  It ends the process: the inner body reaches the owners of the
//     outer body again through the outside data, so it could open a second
//     frame of an owner whose frame the outer body holds open.  The flag is the
//     one run-time check of the door, and it sits at an outside entry.
//
// Body
//     The body takes the context, and it runs one time as an rvalue: the door
//     takes it by move into its own frame and gives it to the once door
//     call_once of foundation/Linear.h.  The door mints no key.  A body that
//     opens frames of an owner holds a holder of its own key (Keyed of
//     foundation/core/Keyed.h), or reaches one through the outside data.  The
//     gate of a frame of a holder refuses a body that reaches the holder, so a
//     dispatch that a frame body starts gets no holder of that frame through a
//     capture.
//
// Gate
//     The context of the call has a branded foreground source, which only a
//     producer claim and the test witness build.  Such a source moves to no
//     other thread, so no body of a door that starts a thread holds one, and a
//     dispatch opens only on the thread of a claim.
//
// Redispatch
//     The record kernel of the vessel runs the operation through a redispatch
//     to PyTorch first, and each operation of that redispatch enters the
//     record kernel again on the same thread (call_recording of
//     vessel/torch/record_kernel.h, the nest depth of VigilOpNest).  The
//     dispatch to the Vigil runs after the redispatch returns.  So the window
//     holds only the dispatch to the Vigil, and never the redispatch: a nested
//     record during the redispatch opens and closes its own window before the
//     outer window opens.
//
// Flag
//     The flag is one bool of the static TLS of each thread.  It is the static
//     local of a private member function of the window, so only the
//     constructor and the destructor of a window write it.  It has the
//     initial-exec model, so an open and a close cost one load and two stores
//     relative to the thread pointer and no call.  CRUCIBLE_PROCESS_WIDE makes
//     one flag of each thread for the process, also when two shared libraries
//     open windows.  The refusal of a nested dispatch is a cold function of
//     src/fixy/concurrent/Dispatch.cpp.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace fixy::dispatch {

namespace detail {

// Ends the process for a dispatch that opens inside a dispatch window of the
// same thread (the window).
[[noreturn]] CRUCIBLE_COLD void refuse_nested_dispatch_() noexcept;

// The window of one dispatch on the calling thread: the constructor opens it,
// and the destructor closes it.  It has no copy and no move, so it stays in
// the frame of the door.  A private member function holds the flag as its
// static local, so only a window changes it, and no body closes the window of
// its door.
class [[nodiscard]] DispatchWindow_ final {
public:
    DispatchWindow_() noexcept {
        bool& is_in_dispatch_window = flag_of_thread_();
        // The check stands for fact 2 of foundation/Brand.h, because no type tells two runs of one site apart.
        if (is_in_dispatch_window) [[unlikely]] {
            refuse_nested_dispatch_();
        }
        is_in_dispatch_window = true;
    }

    DispatchWindow_(DispatchWindow_ const&) = delete("a dispatch window belongs to the frame of its door");
    DispatchWindow_& operator=(DispatchWindow_ const&) = delete("a dispatch window belongs to the frame of its door");
    ~DispatchWindow_() noexcept { flag_of_thread_() = false; }

private:
    // The flag of the calling thread: true while the thread is inside a
    // dispatch window (the flag).
    [[nodiscard]] CRUCIBLE_PROCESS_WIDE static bool& flag_of_thread_() noexcept {
        [[gnu::tls_model("initial-exec")]] constinit thread_local bool is_in_dispatch_window = false;
        return is_in_dispatch_window;
    }
};

}  // namespace detail

// A context that opens a dispatch: an execution context whose source is a
// branded foreground source (the gate).
template <typename Ctx>
concept CtxOpensDispatch =
    ::foundation::effects::IsCtx<Ctx> && ::foundation::effects::IsBrandedForeground<typename Ctx::cap_type>;

// A body of the dispatch door for the context Ctx: a class that is not a
// reference and not const, and that runs one time as an rvalue with the
// context, with no throw (the body).
template <typename Body, typename Ctx>
concept DispatchBody =
    ::foundation::linear::OnceClosure<Body, Ctx const&> && ::foundation::linear::OnceNothrowClosure<Body, Ctx const&>;

// Opens a dispatch window on the calling thread, calls the body one time with
// the context, closes the window, and gives the value of the body (the
// window).  A call inside a window of the same thread ends the process.
template <typename Ctx, typename Body>
    requires(!std::is_lvalue_reference_v<Body>) && CtxOpensDispatch<Ctx> && DispatchBody<Body, Ctx>
auto run_dispatch(Ctx const& ctx, Body&& body) noexcept {
    detail::DispatchWindow_ const window{};
    return ::foundation::linear::call_once(static_cast<Body&&>(body), ctx);
}

// A body that the caller names as an lvalue stays an object of the caller,
// which could call it again past the window.
template <typename Ctx, typename Body>
    requires std::is_lvalue_reference_v<Body>
void run_dispatch(Ctx const& /*ctx*/, Body&& /*body*/) =
    delete("run_dispatch takes its body by move: write the lambda in the call, or pass std::move(body)");

}  // namespace fixy::dispatch
