#pragma once

// The arm of the parallel composition rule that runs each body on a thread
// of its own.
//
// foundation/permissions/PermissionFork.h holds the view, the write borrow
// door with_write_view, the checks of a fork and the arm that runs the
// bodies one after another on the calling thread.  This header holds the
// arm that starts one thread for each child through the thread door of
// fixy/os/ThreadTasks.h, and joins each thread before it rebuilds the
// parent.  The context must own the background effect, the authority to
// start threads.
//
// One thread for each child, started and joined inside the call.  That
// suits a few children with long bodies, and bodies that wait on each
// other, such as the two sides of a channel.  It is the wrong shape for
// many short tasks.
//
// The children stay in the frame of the fork.  The fork builds a copy of
// each body on the calling thread, in child order.  The thread of a child
// moves its body out of the fork, borrows its child through
// with_write_view, and puts the child back, so the body lives on its own
// thread and ends there.  A body never holds a token
// (foundation/permissions/PermissionFork.h).  When a thread of the fork
// cannot start, no body runs (the errors of fixy/os/ThreadTasks.h), the
// children combine back into the parent, and the fork gives a RefusedFork
// with the error number and the parent.  The bodies can wait on each other,
// so the fork cannot run them one after another in place of the threads.

#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail {

// A type that a body of the fork on threads can give (the value of a body of
// foundation/permissions/PermissionFork.h): a value that the borrow takes,
// and that crosses from the thread of its body to the fork.
template <typename Given>
concept ThreadForkValue =
    std::is_void_v<Given>
    || (::foundation::permissions::detail::LentValue<Given> && ::foundation::transfer::Sendable<Given>);

// The policy of a body of the fork on threads: sibling bodies run at the same
// time, each called one time (foundation/Closure.h).
inline constexpr ::foundation::closure::DoorPolicy fork_body_policy{::foundation::closure::Crossing::ConcurrentThreads,
                                                                    ::foundation::closure::QttGrade::One, false};

// The check of one body of the fork on threads, as a static_assert whose
// message is the verdict.
template <typename Body>
consteval void check_fork_body_() noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, fork_body_policy, "mint_permission_fork");
    static_assert(verdict.is_admitted(), verdict);
}

}  // namespace detail

// The fit of the arm that starts threads: the fit of the inline arm, and a
// context that owns the background effect.  The thread of each child copies
// the context, so the context moves to another thread: it is Sendable
// (foundation/Transfer.h), as the context of a stage is.
template <typename Ctx, typename Parent, typename... Children>
concept CtxFitsPermissionFork = ::foundation::permissions::CtxFitsPermissionForkInline<Ctx, Parent, Children...>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Bg>
                             && ::foundation::transfer::Sendable<Ctx>;

// The refusal of a fork whose threads did not start (the errors of
// fixy/os/ThreadTasks.h): the error number of the start that failed, and the
// parent.  No body ran, so the children combined back into the parent, and
// the caller holds the region again.
template <typename Parent, typename Brand>
class RefusedFork final {
public:
    constexpr RefusedFork(::foundation::os::Errno error,
                          ::foundation::permissions::Permission<Parent, Brand>&& parent) noexcept
        : error_{error}, parent_{std::move(parent)} {}

    // The error number of the start that failed.
    [[nodiscard]] constexpr ::foundation::os::Errno error() const noexcept { return error_; }

    // The parent, out of a refusal that the caller gives up.
    [[nodiscard]] constexpr ::foundation::permissions::Permission<Parent, Brand> take_parent() && noexcept {
        return std::move(parent_);
    }

private:
    ::foundation::os::Errno error_{};
    [[no_unique_address]] ::foundation::permissions::Permission<Parent, Brand> parent_;
};

// The value of mint_permission_fork: the result of the fork of
// foundation/permissions/PermissionFork.h, or the refusal of its start.  The
// two packs are the fork_pack_ of the children and of the decayed bodies.
template <typename Ctx, typename Parent, typename Brand, typename ChildPack, typename BodyPack>
using thread_fork_result_t =
    ::foundation::core::Result<::foundation::permissions::fork_result_t<Ctx, Parent, Brand, ChildPack, BodyPack>,
                               RefusedFork<Parent, Brand>>;

// The clause names the gate of the context, the count of the bodies, the
// body of each child, and the gates of each body (FrameGates of
// foundation/core/DoorGates.h).  The fork calls its copy of each body with no
// consume, so a body holds no linear value by value: the fork gives each
// child its token through the WriteView of its body.  The fork owns a copy of
// each body, so a body stores no borrow in an object of the caller that it
// captures by reference, and the caller reads none after the join.  The body
// of each child is the test of each_body_takes_its_child of foundation,
// written as a fold of the concept that that test substitutes, so the clause
// names no tuple.  A concept cannot be specialized, so no translation unit
// can admit a body that cannot take its child.  The fold reads the bodies
// only when the counts agree.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && (::foundation::permissions::detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
          && (detail::ThreadForkValue<::foundation::permissions::detail::lent_result_t<Callables, Children, Brand, Ctx>>
              && ...)
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                   ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>
mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept;

// The threads of a fork.  Starting threads is the work of the mint, so only
// the mint may reach it.  Each member is private and static, the mint is
// the only friend, and the class is final and cannot be built, so no other
// scope can call a member, derive to reach one, or take one's address.
//
// The friend declaration repeats the constraint of the mint exactly,
// because the language requires it.
class PermissionForkThreads final : ::foundation::NoObject<PermissionForkThreads> {
    template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
        requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && (::foundation::permissions::detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
              && (detail::ThreadForkValue<
                      ::foundation::permissions::detail::lent_result_t<Callables, Children, Brand, Ctx>>
                  && ...)
              && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
    friend thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>
    mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         Callables&&... callables) noexcept;

    // What the thread of one child reads: its token in the frame of the
    // fork, the context of the fork and the copy of its body.  The fork waits
    // in the join, so it does not touch them while the thread reads them.
    template <typename Child, typename Brand, typename Ctx, typename Body>
    struct child_frame_ {
        using Value = ::foundation::permissions::detail::fork_value_t<Body, Child, Brand, Ctx>;

        ::foundation::permissions::Permission<Child, Brand>* child = nullptr;
        Ctx const* ctx = nullptr;
        Body* body = nullptr;
        ::foundation::core::Option<Value>* value = nullptr;

        // Runs on the thread of the child.  The thread moves the body out
        // of the fork and copies the context, so each lives on the thread
        // and ends there.  The value of the body goes into the slot of the
        // child, which the join orders before the read of the fork.  A body
        // that moves storage: only this thread empties the erased frame.
        [[= ::foundation::linear::moves_own_storage{}]] static void
            run(::foundation::core::ErasedAddress frame) noexcept {
            child_frame_ const& source = ::foundation::core::detail::restore_erased_<child_frame_>(frame);
            Body moved_body = std::move(*source.body);
            Ctx const child_ctx = *source.ctx;
            *source.child = ::foundation::permissions::detail::lend_into_(child_ctx, std::move(*source.child),
                                                                          moved_body, *source.value);
        }
    };

    // Starts one thread for each frame and joins each thread, or gives the
    // error of a start that failed, and then no body ran (the errors of
    // fixy/os/ThreadTasks.h).  The frames are parameters of this function,
    // so they live until each thread has joined.
    template <typename... Frames>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_and_join_(Frames... frames) noexcept {
        ::fixy::thread::detail::thread_task tasks[sizeof...(Frames)]{
            ::fixy::thread::detail::thread_task{::foundation::core::mint_erased_address(frames), &Frames::run}...};
        return ::fixy::thread::detail::run_thread_tasks(::foundation::core::detail::view_of_array_(tasks),
                                                        ::fixy::thread::ThreadOptions{});
    }

    template <typename... Types>
    struct pack_ {};

    template <typename Brand, typename Ctx, typename ChildPack, typename BodyPack>
    struct fork_bodies_;

    // The copy of each body is a parameter of this constructor, so it lives
    // until each thread has joined.  The caller gives the bodies in a braced
    // list, which builds them left to right, so the fork copies the bodies on
    // the calling thread in child order, as the inline arm does.  The start
    // keeps the error of the threads, which the caller reads.
    template <typename Brand, typename Ctx, typename... Children, typename... Bodies>
    struct fork_bodies_<Brand, Ctx, pack_<Children...>, pack_<Bodies...>> {
        fork_bodies_(Ctx const& ctx,
                     ::foundation::core::Option<
                         ::foundation::permissions::detail::fork_value_t<Bodies, Children, Brand, Ctx>>&... values,
                     ::foundation::permissions::Permission<Children, Brand>&... children, Bodies... bodies) noexcept
            : start_{
                  start_and_join_(child_frame_<Children, Brand, Ctx, Bodies>{&children, &ctx, &bodies, &values}...)} {}

        // The start of the threads: no error, or the error of a start that
        // failed.
        [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
        start() const noexcept {
            return start_;
        }

    private:
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> start_;
    };

    // The children carry the parent's brand, the views carry it into the
    // bodies, and the combine carries it back out, so the region that
    // returns is the one that went in.
    template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    static thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>
    run_(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
         Callables&&... callables) noexcept {
        using Joined = ::foundation::permissions::fork_result_t<
            Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
            ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>;
        using Forked = ::foundation::core::Result<Joined, RefusedFork<Parent, Brand>>;
        ::foundation::permissions::detail::permission_fork_check_<true, Children...>();
        auto&& [... child] = ::foundation::permissions::mint_permission_split_n<Children...>(ctx, std::move(parent));
        ::foundation::core::Record<::foundation::core::Option<
            ::foundation::permissions::detail::fork_value_t<std::decay_t<Callables>, Children, Brand, Ctx>>...>
            values{};
        auto& [... value] = values;
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const started =
            fork_bodies_<Brand, Ctx, pack_<Children...>, pack_<std::decay_t<Callables>...>>{
                ctx, value..., child..., std::forward<Callables>(callables)...}
                .start();
        // The children never left this frame.  The combine consumes each
        // of them, and it checks the manifest and the brand again.  A start
        // that failed ran no body, so the combine gives the parent back.
        if (started.is_err()) {
            return Forked{::foundation::core::err(RefusedFork<Parent, Brand>{
                started.err().expect("a refused start holds its error"),
                ::foundation::permissions::mint_permission_combine_n<Parent>(ctx, std::move(child)...)})};
        }
        if constexpr (std::same_as<Joined, ::foundation::permissions::Permission<Parent, Brand>>) {
            return Forked{::foundation::permissions::mint_permission_combine_n<Parent>(ctx, std::move(child)...)};
        } else {
            return Forked{::foundation::permissions::detail::fork_values_<Joined>(
                values, ::foundation::permissions::mint_permission_combine_n<Parent>(ctx, std::move(child)...),
                std::index_sequence_for<Children...>{})};
        }
    }
};

template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && (::foundation::permissions::detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
          && (detail::ThreadForkValue<::foundation::permissions::detail::lent_result_t<Callables, Children, Brand, Ctx>>
              && ...)
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                   ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>
mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept {
    (::foundation::linear::lend_kept(callables), ...);
    (detail::check_fork_body_<std::remove_cvref_t<Callables>>(), ...);
    return PermissionForkThreads::run_<Children...>(ctx, std::move(parent), std::forward<Callables>(callables)...);
}

// A fork with a body that holds a linear value by value binds to this
// overload, so the refusal gives its reason (LinearBody of
// foundation/core/DoorGates.h), as for the inline fork of
// foundation/permissions/PermissionFork.h.  The two arms of mint_spawn of
// fixy/concurrent/Spawn.h then take one set of bodies.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires(::foundation::core::LinearBody<std::decay_t<Callables>> || ...)
             && CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
             && (::foundation::permissions::detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
void mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                          Callables&&... callables) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A fork whose bodies hold no linear value, with a body that stores a borrow
// outside its call, binds to this overload, so the refusal gives its reason
// (StoringBody of foundation/core/DoorGates.h).
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires ::foundation::core::ArmsHoldNoLinearValue<std::decay_t<Callables>...>
              && (::foundation::core::StoringBody<std::decay_t<Callables>> || ...)
              && CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && (::foundation::permissions::detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
void mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                          Callables&&... callables) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace fixy::concurrent
