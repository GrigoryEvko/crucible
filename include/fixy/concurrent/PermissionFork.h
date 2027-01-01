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
#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/ChannelOwner.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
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
// time, each called one time (foundation/Closure.h).  The mint asks the store
// gate in its constraint.
inline constexpr ::foundation::closure::DoorPolicy fork_body_policy{::foundation::closure::Crossing::ConcurrentThreads,
                                                                    ::foundation::closure::QttGrade::One,
                                                                    ::foundation::closure::BodyStores::AskedByTheDoor};

// The check of one body of the fork on threads, as a static_assert whose
// message is the verdict.
template <typename Body>
consteval void check_fork_body_() noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, fork_body_policy, "mint_permission_fork");
    static_assert(verdict.is_admitted(), verdict);
}

// The call site that names the value types of a fork, and that a deleted twin
// of the mint reads the bodies with.  The value of a body with the context of
// its real site has the type of its value with the context of this site (the
// clause of the mint), so the result of a fork names no scope brand, and a
// caller that wraps the fork, such as mint_spawn of fixy/concurrent/Spawn.h,
// spells it.  A twin gives no result, so it takes no scope brand.
struct reference_site_ final {};

template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack, typename Order>
struct thread_fork_;

// The facts of a fork on threads whose child of the index I gets the context
// fixy::thread::body_context_t<Ctx, Site, I> (the context of a child).  Each
// fact is a consteval function, so a fact that the clause of the mint does
// not reach is never computed.
template <typename Ctx, typename Site, typename Brand, typename... Children, typename... Bodies, std::size_t... Is>
struct thread_fork_<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                    ::foundation::permissions::detail::fork_pack_<Bodies...>, std::index_sequence<Is...>> {
    // True when each body takes the view of its child and the context of its
    // thread.
    [[nodiscard]] static consteval bool bodies_fit() noexcept {
        return (::foundation::permissions::detail::PermissionForkBody<Bodies, Children, Brand,
                                                                      ::fixy::thread::body_context_t<Ctx, Site, Is>>
                && ...);
    }

    // True when the value of each body crosses from its thread to the fork,
    // and has the type of its value at the reference site.
    [[nodiscard]] static consteval bool values_fit() noexcept {
        return (
            (ThreadForkValue<::foundation::permissions::detail::write_view_result_t<
                 Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>>
             && std::is_same_v<::foundation::permissions::detail::write_view_result_t<
                                   Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>,
                               ::foundation::permissions::detail::write_view_result_t<
                                   Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, reference_site_, Is>>>)
            && ...);
    }
};

template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack, typename Order>
struct thread_fork_values_;

// The value types of a fork whose bodies fit.  They are apart from the facts,
// so a check of a body that does not fit computes no value type.
template <typename Ctx, typename Site, typename Brand, typename... Children, typename... Bodies, std::size_t... Is>
struct thread_fork_values_<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                           ::foundation::permissions::detail::fork_pack_<Bodies...>, std::index_sequence<Is...>> {
    // The result of the fork: the parent alone when no body gives a value,
    // else a Record of the value of each body, in child order, and the parent
    // last.
    template <typename Parent>
    using joined = std::conditional_t<
        (std::is_void_v<::foundation::permissions::detail::write_view_result_t<
             Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>>
         && ...),
        ::foundation::permissions::Permission<Parent, Brand>,
        ::foundation::core::Record<::foundation::permissions::detail::fork_value_t<
                                       Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>...,
                                   ::foundation::permissions::Permission<Parent, Brand>>>;

    // The slot of the value of each body, which the thread of the body
    // writes.
    using slots = ::foundation::core::Record<::foundation::core::Option<::foundation::permissions::detail::fork_value_t<
        Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>>...>;
};

template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack>
struct thread_fork_of_;

template <typename Ctx, typename Site, typename Brand, typename... Children, typename... Bodies>
struct thread_fork_of_<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                       ::foundation::permissions::detail::fork_pack_<Bodies...>> {
    using type =
        thread_fork_<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                     ::foundation::permissions::detail::fork_pack_<Bodies...>, std::index_sequence_for<Children...>>;
    using values = thread_fork_values_<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                       ::foundation::permissions::detail::fork_pack_<Bodies...>,
                                       std::index_sequence_for<Children...>>;
};

// The value types of a fork with the context Ctx at the call site Site.
template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack>
using thread_fork_values_t = typename thread_fork_of_<Ctx, Site, Brand, ChildPack, BodyPack>::values;

// The facts of a fork with the context Ctx at the call site Site.  The counts
// of the two packs agree.
template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack>
using thread_fork_t = typename thread_fork_of_<Ctx, Site, Brand, ChildPack, BodyPack>::type;

}  // namespace detail

// The context that the body of the child of the index Index of a fork with
// the context Ctx gets, at the site that names the value types of a fork (the
// context of a child).  The gate of a door that wraps the fork reads a body
// with it.  A body that takes its context as auto takes the context of each
// real site too.
template <typename Ctx, std::size_t Index>
using fork_child_context_t = ::fixy::thread::body_context_t<Ctx, detail::reference_site_, Index>;

// The fit of the arm that starts threads: the fit of the inline arm, and a
// context that owns the background effect, from which the fork mints the
// context of the thread of each child (the context of a child).  The context
// owns Alloc too, because the join of the children posts the open envelopes of
// the heap of the caller (the wait of the caller of fixy/os/ThreadTasks.h).  No
// context moves to another thread.
template <typename Ctx, typename Parent, typename... Children>
concept CtxFitsPermissionFork = ::foundation::permissions::CtxFitsPermissionForkInline<Ctx, Parent, Children...>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Bg>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
                             && ::foundation::effects::CtxGivesThreadContexts<Ctx>;

// True when the body of each child of a fork with the context Ctx at the call
// site Site takes the view of its child and the context of its thread.  The
// counts agree, so the facts exist.
template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack>
concept ForkBodiesTakeTheirChildren = detail::thread_fork_t<Ctx, Site, Brand, ChildPack, BodyPack>::bodies_fit();

// True when the value of each body crosses from its thread to the fork.
template <typename Ctx, typename Site, typename Brand, typename ChildPack, typename BodyPack>
concept ForkBodyValuesCross = detail::thread_fork_t<Ctx, Site, Brand, ChildPack, BodyPack>::values_fit();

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

// The value of mint_permission_fork with the context Ctx at the call site
// Site: the result of the fork, which has the shape of the result of the fork
// of foundation/permissions/PermissionFork.h, or the refusal of its start.
// The two packs are the fork_pack_ of the children and of the decayed bodies.
template <typename Ctx, typename Parent, typename Brand, typename ChildPack, typename BodyPack>
using thread_fork_result_t =
    ::foundation::core::Result<typename detail::thread_fork_values_t<Ctx, detail::reference_site_, Brand, ChildPack,
                                                                     BodyPack>::template joined<Parent>,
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
//
// Context of a child: the thread of the child of the index I mints the
// context fixy::thread::body_context_t<Ctx, Site, I> from the context of the
// fork, and gives it to the body of that child only (fixy/os/ThreadTasks.h,
// the context of a body).  Site is the scope brand of the call, so the result
// holds no value of it.  The children of one index of a fork in a loop have
// one brand: the brand proves a thread of that child of that call site.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
          ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept;

// The same fork, whose caller knows where its threads begin (ThreadBegin of
// fixy/os/ThreadTasks.h), such as mint_spawn of fixy/concurrent/Spawn.h, which
// knows the bytes of its children.  The threads of the fork above begin near the
// calling thread.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
          ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, ::fixy::thread::ThreadBegin begin,
                     ::foundation::permissions::Permission<Parent, Brand>&& parent, Callables&&... callables) noexcept;

// The same fork on the threads of an owner, such as ParkedThreads of fixy/os/ParkedThreads.h,
// which stay for the next fork.
template <typename... Children, typename Ctx, ::fixy::thread::KeepsThreads Threads, typename Parent, typename Brand,
          typename... Callables, ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, Threads& threads, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept;

// The threads of a fork.  Starting threads is the work of the mint, so only
// the mint may reach it.  Each member is private and static, the three forms of
// the mint are the only friends, and the class is final and cannot be built, so
// no other scope can call a member, derive to reach one, or take one's address.
//
// Each friend declaration repeats the constraint of its form exactly,
// because the language requires it.
class PermissionForkThreads final : ::foundation::NoObject<PermissionForkThreads> {
    template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
              ::foundation::brand::IsBrand Site>
        requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && ForkBodiesTakeTheirChildren<Ctx, Site, Brand,
                                             ::foundation::permissions::detail::fork_pack_<Children...>,
                                             ::foundation::permissions::detail::fork_pack_<Callables...>>
              && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                     ::foundation::permissions::detail::fork_pack_<Callables...>>
              && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
    friend ::foundation::core::scope_result_t<
        Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                   ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
    mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         Callables&&... callables) noexcept;

    template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
              ::foundation::brand::IsBrand Site>
        requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && ForkBodiesTakeTheirChildren<Ctx, Site, Brand,
                                             ::foundation::permissions::detail::fork_pack_<Children...>,
                                             ::foundation::permissions::detail::fork_pack_<Callables...>>
              && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                     ::foundation::permissions::detail::fork_pack_<Callables...>>
              && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
    friend ::foundation::core::scope_result_t<
        Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                   ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
    mint_permission_fork(Ctx const& ctx, ::fixy::thread::ThreadBegin begin,
                         ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         Callables&&... callables) noexcept;

    template <typename... Children, typename Ctx, ::fixy::thread::KeepsThreads Threads, typename Parent, typename Brand,
              typename... Callables, ::foundation::brand::IsBrand Site>
        requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && ForkBodiesTakeTheirChildren<Ctx, Site, Brand,
                                             ::foundation::permissions::detail::fork_pack_<Children...>,
                                             ::foundation::permissions::detail::fork_pack_<Callables...>>
              && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                     ::foundation::permissions::detail::fork_pack_<Callables...>>
              && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
    friend ::foundation::core::scope_result_t<
        Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                   ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
    mint_permission_fork(Ctx const& ctx, Threads& threads,
                         ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         Callables&&... callables) noexcept;

    // What the thread of one child reads: its token in the frame of the
    // fork, the context of the fork and the copy of its body.  The fork waits
    // in the join, so it does not touch them while the thread reads them.
    // ChildCtx is the context of the thread of the child.
    template <typename Child, typename Brand, typename Ctx, typename ChildCtx, typename Body>
    struct child_frame_ {
        using Value = ::foundation::permissions::detail::fork_value_t<Body, Child, Brand, ChildCtx>;

        ::foundation::permissions::Permission<Child, Brand>* child = nullptr;
        Ctx const* ctx = nullptr;
        Body* body = nullptr;
        ::foundation::core::Option<Value>* value = nullptr;

        // Runs on the thread of the child.  The thread moves the body out
        // of the fork and mints the context of its own thread from the
        // context of the fork, so each lives on the thread and ends there.
        // The value of the body goes into the slot of the child, which the
        // join orders before the read of the fork.  A body that moves
        // storage: only this thread empties the frame.
        [[= ::foundation::linear::moves_own_storage{}]]
            CRUCIBLE_INLINE static void run(child_frame_ const& source) noexcept {
            Body moved_body = std::move(*source.body);
            ChildCtx const child_ctx =
                ::foundation::effects::detail::mint_thread_context_<::foundation::effects::brand_of_t<ChildCtx>>(
                    *source.ctx);
            lend_child_(child_ctx, *source.child, moved_body, *source.value);
        }

    private:
        // Lends the token of the child to the body, and writes the token that the body gives back
        // over the place of the child.  The lend moved the old token out of that place, so the
        // write ends no token that anyone holds.
        [[= ::foundation::linear::drop_door{}]]
            CRUCIBLE_INLINE static void lend_child_(ChildCtx const& child_ctx,
                                                    ::foundation::permissions::Permission<Child, Brand>& place,
                                                    Body& body, ::foundation::core::Option<Value>& slot) noexcept {
            place = ::foundation::permissions::detail::lend_into_(child_ctx, std::move(place), body, slot);
        }
    };

    // Runs each frame on a thread of the source and joins each thread, or gives
    // the error of a start that failed, and then no body ran (the errors of
    // fixy/os/ThreadTasks.h).  The frames are parameters of this function,
    // so they live until each thread has joined.  The tag is for the join.
    template <typename Source, typename... Frames>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_and_join_(::foundation::core::Alloc alloc, Source& source, Frames... frames) noexcept {
        ::fixy::thread::detail::thread_task tasks[sizeof...(Frames)]{
            ::fixy::thread::detail::thread_task{::foundation::core::ErasedCall::of<&Frames::run>(frames)}...};
        return ::fixy::thread::detail::run_tasks_on_(::foundation::core::detail::view_of_array_(tasks), source, alloc);
    }

    template <typename... Types>
    struct pack_ {};

    template <typename Brand, typename Ctx, typename Site, typename ChildPack, typename BodyPack, typename Order>
    struct fork_bodies_;

    // The copy of each body is a parameter of this constructor, so it lives
    // until each thread has joined.  The caller gives the bodies in a braced
    // list, which builds them left to right, so the fork copies the bodies on
    // the calling thread in child order, as the inline arm does.  The start
    // keeps the error of the threads, which the caller reads.  The child of
    // the index I gets the context of its thread (the context of a child).
    template <typename Brand, typename Ctx, typename Site, typename... Children, typename... Bodies, std::size_t... Is>
    struct fork_bodies_<Brand, Ctx, Site, pack_<Children...>, pack_<Bodies...>, std::index_sequence<Is...>> {
        template <typename Source>
        fork_bodies_(Ctx const& ctx, Source& source,
                     ::foundation::core::Option<::foundation::permissions::detail::fork_value_t<
                         Bodies, Children, Brand, ::fixy::thread::body_context_t<Ctx, Site, Is>>>&... values,
                     ::foundation::permissions::Permission<Children, Brand>&... children, Bodies... bodies) noexcept
            : start_{start_and_join_(
                  ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), source,
                  child_frame_<Children, Brand, Ctx, ::fixy::thread::body_context_t<Ctx, Site, Is>, Bodies>{
                      &children, &ctx, &bodies, &values}...)} {}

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
    template <typename Site, typename... Children, typename Ctx, typename Source, typename Parent, typename Brand,
              typename... Callables>
    static thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>
    run_(Ctx const& ctx, Source& source, ::foundation::permissions::Permission<Parent, Brand>&& parent,
         Callables&&... callables) noexcept {
        using Facts =
            detail::thread_fork_values_t<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>;
        using Joined = typename Facts::template joined<Parent>;
        using Forked = ::foundation::core::Result<Joined, RefusedFork<Parent, Brand>>;
        ::foundation::permissions::detail::permission_fork_check_<true, Children...>();
        // The tokens of the children stand in an object with a name, so the rule must-consume sees that
        // the split consumes the parent.
        auto children = ::foundation::permissions::mint_permission_split_n<Children...>(ctx, std::move(parent));
        auto& [... child] = children;
        typename Facts::slots values{};
        auto& [... value] = values;
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const started =
            fork_bodies_<Brand, Ctx, Site, pack_<Children...>, pack_<std::decay_t<Callables>...>,
                         std::index_sequence_for<Children...>>{ctx, source, value..., child...,
                                                               std::forward<Callables>(callables)...}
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

template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
          ::foundation::brand::IsBrand Site>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept {
    (::foundation::linear::lend_kept(callables), ...);
    (detail::check_fork_body_<std::remove_cvref_t<Callables>>(), ...);
    static_assert(::foundation::core::EndNoChannelOfAnother<Callables...>,
                  "mint_permission_fork: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    ::fixy::thread::ThreadOptions const options{.begin =
                                                    ::foundation::core::some(::fixy::thread::ThreadBegin::NearStarter)};
    return PermissionForkThreads::run_<Site, Children...>(ctx, options, std::move(parent),
                                                          std::forward<Callables>(callables)...);
}

template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables,
          ::foundation::brand::IsBrand Site>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, ::fixy::thread::ThreadBegin begin,
                     ::foundation::permissions::Permission<Parent, Brand>&& parent, Callables&&... callables) noexcept {
    (::foundation::linear::lend_kept(callables), ...);
    (detail::check_fork_body_<std::remove_cvref_t<Callables>>(), ...);
    static_assert(::foundation::core::EndNoChannelOfAnother<Callables...>,
                  "mint_permission_fork: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    ::fixy::thread::ThreadOptions const options{.begin = ::foundation::core::some(begin)};
    return PermissionForkThreads::run_<Site, Children...>(ctx, options, std::move(parent),
                                                          std::forward<Callables>(callables)...);
}

template <typename... Children, typename Ctx, ::fixy::thread::KeepsThreads Threads, typename Parent, typename Brand,
          typename... Callables, ::foundation::brand::IsBrand Site>
    requires CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
          && ForkBodiesTakeTheirChildren<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                         ::foundation::permissions::detail::fork_pack_<Callables...>>
          && ForkBodyValuesCross<Ctx, Site, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                                 ::foundation::permissions::detail::fork_pack_<Callables...>>
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, thread_fork_result_t<Ctx, Parent, Brand, ::foundation::permissions::detail::fork_pack_<Children...>,
                               ::foundation::permissions::detail::fork_pack_<std::decay_t<Callables>...>>>
mint_permission_fork(Ctx const& ctx, Threads& threads, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                     Callables&&... callables) noexcept {
    (::foundation::linear::lend_kept(callables), ...);
    (detail::check_fork_body_<std::remove_cvref_t<Callables>>(), ...);
    static_assert(::foundation::core::EndNoChannelOfAnother<Callables...>,
                  "mint_permission_fork: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    static_assert(sizeof...(Children) <= Threads::most_bodies, CRUCIBLE_MORE_BODIES_THAN_SEATS_REFUSAL);
    return PermissionForkThreads::run_<Site, Children...>(ctx, threads, std::move(parent),
                                                          std::forward<Callables>(callables)...);
}

// A fork with a body that holds a linear value by value binds to this
// overload, so the refusal gives its reason (LinearBody of
// foundation/core/DoorGates.h), as for the inline fork of
// foundation/permissions/PermissionFork.h.  The two arms of mint_spawn of
// fixy/concurrent/Spawn.h then take one set of bodies.  The overload tests no
// call of a body, as the twin of call_lent does: ForkBodiesTakeTheirChildren
// refuses a linear body.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires(::foundation::core::LinearBody<std::decay_t<Callables>> || ...)
             && CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
void mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                          Callables&&... callables) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A fork whose bodies hold no linear value, with a body that stores a borrow
// outside its call, binds to this overload, so the refusal gives its reason
// (StoringBody of foundation/core/DoorGates.h).
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires ::foundation::core::ArmsHoldNoLinearValue<std::decay_t<Callables>...>
              && (::foundation::core::StoringBody<std::decay_t<Callables>> || ...)
              && CtxFitsPermissionFork<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && ForkBodiesTakeTheirChildren<Ctx, detail::reference_site_, Brand,
                                             ::foundation::permissions::detail::fork_pack_<Children...>,
                                             ::foundation::permissions::detail::fork_pack_<Callables...>>
void mint_permission_fork(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                          Callables&&... callables) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace fixy::concurrent
