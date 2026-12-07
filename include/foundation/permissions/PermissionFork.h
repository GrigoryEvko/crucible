#pragma once

// Encodes the parallel composition rule of concurrent separation logic:
//
//   {P1} C1 {Q1}   ...   {Pn} Cn {Qn}
//   ─────────────────────────────────────────────────
//   {P1 * ... * Pn} (C1 || ... || Cn) {Q1 * ... * Qn}
//
// The parent permission splits into disjoint children, one per body.
// The children stay in the frame of the fork.  Each body borrows its own
// child through a WriteView, and once every body has finished, the fork
// combines the children that it kept into the parent.  Disjointness is
// settled when the split statement is checked, so no two bodies can reach
// the same region.
//
// A body never holds a child token.  A body that held one could move it
// out of the fork, and the parent that the fork gives back would then
// exist beside a live child: two exclusive tokens over one region.  A
// body that returns its token does not close this route.  A token is
// empty, so a moved-from token is a valid token of the same type, and a
// body can return one after it moved the real one away.  The view has no
// copy and no move, and only the write borrow door constructs one, so
// nothing that a body does with its view yields a token.  The fork
// rebuilds the parent with mint_permission_combine_n, which consumes the
// children that the split gave, so the rebuild is the combine of a split
// and nothing else.
//
// This header starts no thread.  It holds the view, the write borrow door
// with_write_view, the checks of a fork, and the arm that runs the bodies
// one after another on the calling thread.  The arm that runs each body on
// a thread of its own is mint_permission_fork of
// fixy/concurrent/PermissionFork.h, above the thread door of fixy/os.  The
// layer above chooses between the two arms, because this layer carries no
// cost model.
//
// A callable's own noexcept specification is all that is checked here.
// The fixy::atom::ctrl::throws atom is above this layer.
// fixy/concurrent/Spawn.h refuses a callable whose type carries it.
//
// Value of a body
//   A body gives a value, or gives nothing.  The borrow gives the value back
//   beside the token, in a Record of the value and the token.  A fork gives
//   the parent alone when no body gives a value.  Else it gives a Record of
//   the value of each body, in child order, with Unit for a body that gives
//   nothing, and the parent last.  So a body gives its result back and
//   writes no state of its caller.  A value holds no borrow.  The arm on
//   threads keeps each value in an Option slot until the join, and the slot
//   takes the value by assignment, so a linear value is refused.  The arm on
//   threads also asks that each value is Sendable, because the value crosses
//   from the thread of its body to the caller.  The inline arm builds the
//   values in a braced list, in child order, with no slot.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Index.h>
#include <foundation/core/Record.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <new>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace foundation::permissions {

namespace detail {

// The only code that constructs a WriteView.  It has no member that
// returns a view: a view exists only as a local of lend, for the time that
// the body runs.
struct write_view_door;

}  // namespace detail

// The proof that a body holds: exclusive access to one region for the
// time that the body runs.  It carries the brand of the token that the
// door lends, so it names that region and no other region of the tag.
//
// No copy and no move, so no view leaves the body that the door lends it
// to, and only the door constructs one.  With every copy and move deleted
// and the default constructor private, no constructor is trivial.  The
// destructor is user-provided because GCC 16 counts a deleted member as
// trivial and would call the class trivially copyable, so std::bit_cast
// would build a view from a byte.  A destructor that is not trivial
// refuses std::bit_cast and std::start_lifetime_as.  It compiles to
// nothing, because the class is empty.
//
// A body cannot keep its view in an object of the caller: the store check
// of each door (StoresNoBorrowOutside of foundation/core/CaptureStore.h)
// refuses a body that stores a borrow in an object that it captures by
// reference.  What stays open, as for ReadView: a body can store a pointer
// to its view in an object of static storage duration, which it does not
// capture.  The pointer dangles when the body returns.  It proves nothing
// that a door reads, because no door takes a view by pointer and no door
// turns a view into a token.
template <typename Tag, typename Brand>
class [[nodiscard]] WriteView {
    static_assert(PermissionTag<Tag>, "WriteView<Tag, Brand>: Tag must be an empty non-union class type, as a "
                                      "Permission tag is.");
    static_assert(::foundation::brand::IsBrand<Brand>, "WriteView<Tag, Brand>: Brand must be an empty class type: "
                                                       "the brand of the token that the door lends.");

public:
    using tag_type = Tag;
    using brand_type = Brand;

    WriteView(const WriteView&) = delete("a WriteView lives in the frame of its body. A copy could outlive the join");
    WriteView(WriteView&&) = delete("a WriteView lives in the frame of its body. A move could carry it out");
    WriteView& operator=(const WriteView&) = delete("a WriteView binds one body. Assignment would rebind it");
    WriteView& operator=(WriteView&&) = delete("a WriteView binds one body. Assignment would rebind it");

    constexpr ~WriteView() {}

    static void* operator new(std::size_t) = delete("a WriteView lives in the frame of its body, not on the heap");
    static void* operator new[](std::size_t) = delete("a WriteView lives in the frame of its body, not on the heap");
    static void* operator new(std::size_t,
                              std::align_val_t) = delete("a WriteView lives in the frame of its body, not on the heap");
    static void* operator new[](std::size_t, std::align_val_t) =
        delete("a WriteView lives in the frame of its body, not on the heap");
    static void operator delete(void*) = delete;
    static void operator delete[](void*) = delete;
    static void operator delete(void*, std::align_val_t) = delete;
    static void operator delete[](void*, std::align_val_t) = delete;

private:
    // A proof that is built from nothing is not a proof.  Only the door
    // reaches this constructor.
    constexpr WriteView() noexcept {}

    friend struct detail::write_view_door;
};

template <typename Ctx, typename Parent, typename... Children>
concept CtxFitsPermissionForkInline = ::foundation::effects::IsExecCtx<Ctx> && CtxAdmitsPermission<Parent, Ctx>
                                   && (CtxAdmitsPermission<Children, Ctx> && ...) && SplitsInto<Parent, Children...>;

namespace detail {

// The body of one borrow, and of one child of a fork.  Each arm of a fork
// keeps one copy of each body and calls that copy as an lvalue, so the
// check calls the decayed type as an lvalue too: the body that the check
// admits is the body that runs.
template <typename Callable, typename Child, typename Brand, typename Ctx>
concept PermissionForkBody =
    std::is_invocable_v<std::decay_t<Callable>&, WriteView<Child, Brand> const&, Ctx const&>
    && std::is_nothrow_invocable_v<std::decay_t<Callable>&, WriteView<Child, Brand> const&, Ctx const&>;

// True when the two tuples are std::tuple, and each body borrows the view
// of its own child, of the parent's brand, with the context, without
// throwing.  A pack of bodies whose length is not the length of the
// children takes nothing.  The test is a function that is not a template,
// so no translation unit can specialize it to start a body that cannot
// take its child.  Its lists are std::vector copies.  A ReflectionList here
// costs each includer about 17 M instructions, and a caller gives
// reflections that are no constants.
[[nodiscard]] consteval bool each_body_takes_its_child(std::meta::info ctx, std::meta::info brand,
                                                       std::meta::info children_tuple,
                                                       std::meta::info callables_tuple) {
    const std::meta::info children_type = std::meta::dealias(children_tuple);
    const std::meta::info callables_type = std::meta::dealias(callables_tuple);
    const bool are_tuples = std::meta::has_template_arguments(children_type)
                         && std::meta::has_template_arguments(callables_type)
                         && std::meta::template_of(children_type) == (^^std::tuple)
                         && std::meta::template_of(callables_type) == (^^std::tuple);
    if (!are_tuples) return false;
    const std::vector<std::meta::info> children = std::meta::template_arguments_of(children_type);
    const std::vector<std::meta::info> callables = std::meta::template_arguments_of(callables_type);
    if (children.size() != callables.size()) return false;
    for (std::size_t index = 0; index < children.size(); ++index) {
        if (!std::meta::extract<bool>(
                std::meta::substitute(^^PermissionForkBody, {callables[index], children[index], brand, ctx}))) {
            return false;
        }
    }
    return true;
}

// A static_assert message assembled at compile time, so one check can
// name the arm it fires for.  The buffer is sized for the longest
// message below; the text past the terminator is never read.
class fork_diagnostic {
public:
    consteval fork_diagnostic(bool spawn, std::string_view rest) noexcept {
        append(spawn ? "mint_permission_fork" : "mint_permission_fork_inline");
        append(rest);
    }
    [[nodiscard]] consteval std::size_t size() const noexcept { return length; }
    [[nodiscard]] consteval char const* data() const noexcept { return text.data(); }

private:
    consteval void append(std::string_view part) noexcept {
        for (char c : part) {
            if (length < text.size()) text[length++] = c;
        }
    }

    std::array<char, 256> text{};
    std::size_t length = 0;
};

// The check that each arm makes after its constraint.  The constraint of
// each mint refuses a count mismatch and a body that cannot take its child
// first.  The split that a fork delegates to asserts the pairwise-distinct
// check again, and asserting it here makes the diagnostic name the arm.
template <bool Spawn, typename... Children>
consteval void permission_fork_check_() noexcept {
    static_assert(tags_are_distinct({^^Children...}),
                  fork_diagnostic(Spawn, Spawn ? ": Child region tags must be PAIRWISE DISTINCT — "
                                                 "forking two threads with Permission<A> each would alias "
                                                 "region A and produce a data race."
                                               : ": Child region tags must be PAIRWISE DISTINCT — "
                                                 "two bodies with Permission<A> each would alias region A."));
}

// The type that a body of a borrow gives, void included (the value of a
// body).
template <typename Body, typename Tag, typename Brand, typename Ctx>
using lent_result_t = std::invoke_result_t<std::decay_t<Body>&, WriteView<Tag, Brand> const&, Ctx const&>;

// The value of a body in the result of a fork: what the body gives, or Unit
// for a body that gives nothing (the value of a body, body_value_t of
// foundation/core/Choice.h).
template <typename Body, typename Tag, typename Brand, typename Ctx>
using fork_value_t = ::foundation::core::body_value_t<lent_result_t<Body, Tag, Brand, Ctx>>;

// A type that a body of a borrow can give (the value of a body): void, or a
// part of a Record that holds no borrow and that an Option takes by
// assignment.
template <typename Given>
concept LentValue = std::is_void_v<Given>
                 || (::foundation::core::RecordElement<Given> && ::foundation::core::HoldsNoBorrow<Given>
                     && ::foundation::core::DroppablePayload<Given>);

struct write_view_door {
    // Complexity: the cost of the body.  The frame holds the token and one
    // empty view, so the door adds no instruction when it is inlined.  A
    // body that gives a value gives it back beside the token (the value of a
    // body).
    template <typename Ctx, typename Tag, typename Brand, typename Body>
    [[nodiscard]] static constexpr auto lend(Ctx const& ctx, Permission<Tag, Brand>&& token, Body& body) noexcept {
        Permission<Tag, Brand> held{std::move(token)};
        WriteView<Tag, Brand> const view{};
        using Given = lent_result_t<Body, Tag, Brand, Ctx>;
        if constexpr (std::is_void_v<Given>) {
            ::foundation::linear::call_lent(body, view, ctx);
            return held;
        } else {
            Given value = ::foundation::linear::call_lent(body, view, ctx);
            return ::foundation::core::Record<Given, Permission<Tag, Brand>>{std::move(value), std::move(held)};
        }
    }
};

// The pack of the child tags and the pack of the bodies of one fork.
template <typename... Types>
struct fork_pack_ {};

template <typename Ctx, typename Parent, typename Brand, typename ChildPack, typename BodyPack>
struct fork_result_;

// The result of a fork (the value of a body): the parent alone when no body
// gives a value, else a Record of the value of each body, in child order,
// and the parent last.
template <typename Ctx, typename Parent, typename Brand, typename... Children, typename... Bodies>
struct fork_result_<Ctx, Parent, Brand, fork_pack_<Children...>, fork_pack_<Bodies...>> {
    static constexpr bool gives_nothing = (std::is_void_v<lent_result_t<Bodies, Children, Brand, Ctx>> && ...);
    using type = std::conditional_t<
        gives_nothing, Permission<Parent, Brand>,
        ::foundation::core::Record<fork_value_t<Bodies, Children, Brand, Ctx>..., Permission<Parent, Brand>>>;
};

// One lend of the inline arm of a fork whose bodies give values: the door
// lends the child to the body, the token goes back into the child, and the
// value of the body is the result, with Unit for a body that gives nothing
// (the value of a body).
template <typename Ctx, typename Tag, typename Brand, typename Body>
[[nodiscard]] constexpr fork_value_t<Body, Tag, Brand, Ctx> lend_value_(Ctx const& ctx, Permission<Tag, Brand>& child,
                                                                        Body& body) noexcept {
    if constexpr (std::is_void_v<lent_result_t<Body, Tag, Brand, Ctx>>) {
        child = write_view_door::lend(ctx, std::move(child), body);
        return ::foundation::core::Unit{};
    } else {
        auto [value, back] = write_view_door::lend(ctx, std::move(child), body);
        child = std::move(back);
        return std::move(value);
    }
}

// One lend of the arm on threads of a fork whose bodies give values: the
// value goes into the slot of the body, which the thread of the body
// writes, and the token comes back (the value of a body).
template <typename Ctx, typename Tag, typename Brand, typename Body>
[[nodiscard]] constexpr Permission<Tag, Brand>
lend_into_(Ctx const& ctx, Permission<Tag, Brand>&& token, Body& body,
           ::foundation::core::Option<fork_value_t<Body, Tag, Brand, Ctx>>& slot) noexcept {
    using Value = fork_value_t<Body, Tag, Brand, Ctx>;
    if constexpr (std::is_void_v<lent_result_t<Body, Tag, Brand, Ctx>>) {
        Permission<Tag, Brand> back = write_view_door::lend(ctx, std::move(token), body);
        slot = ::foundation::core::Option<Value>::some(::foundation::core::Unit{});
        return back;
    } else {
        auto [value, back] = write_view_door::lend(ctx, std::move(token), body);
        slot = ::foundation::core::Option<Value>::some(std::move(value));
        return std::move(back);
    }
}

// The Record of a fork on threads whose bodies give values: each value in
// child order, and the rebuilt parent last.  The join of the threads comes
// before the read of each slot.
template <typename Result, typename Values, typename Rebuilt, std::size_t... Is>
[[nodiscard]] constexpr Result fork_values_(Values& values, Rebuilt&& rebuilt,
                                            std::index_sequence<Is...> /*order*/) noexcept {
    return Result{std::move(values.at(::foundation::core::index<Is>())).expect("each body of the fork ran one time")...,
                  std::move(rebuilt)};
}

}  // namespace detail

// The result of a fork with the context Ctx, of the parent of Parent and
// Brand, with one body for each child (the value of a body).
template <typename Ctx, typename Parent, typename Brand, typename ChildPack, typename BodyPack>
using fork_result_t = typename detail::fork_result_<Ctx, Parent, Brand, ChildPack, BodyPack>::type;

// The write borrow.  The door takes the token by value category rvalue,
// keeps it in its own frame, gives the body a WriteView by const reference
// and the context, and hands the token back when the body returns.  While
// the body runs, the caller holds no name for the token, so the body
// cannot move it, end it or split it.  The context admits the row of the
// tag, as each mint of the tag asks.
//
// A body that gives nothing gets the token back alone.  A body that gives a
// value gets a Record of the value and the token (the value of a body).  The
// body holds no linear value by value, and it stores no borrow outside the
// call (FrameGates of foundation/core/DoorGates.h).
template <typename Ctx, typename Tag, typename Brand, typename Body>
    requires ::foundation::effects::IsExecCtx<Ctx> && CtxAdmitsPermission<Tag, Ctx>
          && detail::PermissionForkBody<Body, Tag, Brand, Ctx>
          && detail::LentValue<detail::lent_result_t<Body, Tag, Brand, Ctx>> && ::foundation::core::FrameGates<Body>
[[nodiscard]] constexpr auto with_write_view(Ctx const& ctx, Permission<Tag, Brand>&& token, Body&& body) noexcept {
    return detail::write_view_door::lend(ctx, std::move(token), body);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <typename Ctx, typename Tag, typename Brand, typename Body>
    requires ::foundation::effects::IsExecCtx<Ctx> && CtxAdmitsPermission<Tag, Ctx>
              && detail::PermissionForkBody<Body, Tag, Brand, Ctx> && ::foundation::core::LinearBody<Body>
void with_write_view(Ctx const& ctx, Permission<Tag, Brand>&& token,
                     Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that stores a borrow outside the call binds to this overload, so the
// refusal gives its reason (StoringBody of foundation/core/DoorGates.h).  A
// Ref of the view in an object of the caller would name the frame of the
// door after the door returns.
template <typename Ctx, typename Tag, typename Brand, typename Body>
    requires ::foundation::core::StoringBody<Body> && ::foundation::effects::IsExecCtx<Ctx>
              && CtxAdmitsPermission<Tag, Ctx> && detail::PermissionForkBody<Body, Tag, Brand, Ctx>
void with_write_view(Ctx const& ctx, Permission<Tag, Brand>&& token,
                     Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A named token stays with the caller while the body runs, so the body
// could move it or end it through a capture.  The deleted twin refuses a
// named token and a const one, which cannot move into the frame.  It takes
// no token that the caller gives with std::move, so a call that the gate of
// the door refuses names that gate.
template <typename Ctx, typename Token, typename Body>
    requires IsPermission<std::remove_cvref_t<Token>>
              && (std::is_lvalue_reference_v<Token> || std::is_const_v<std::remove_reference_t<Token>>)
void with_write_view(Ctx const&, Token&&, Body&&) =
    delete("with_write_view lends its token to the body and hands the token back.  Pass the token with std::move, "
           "and keep the token that the call returns");

// The bodies run one after another on the calling thread, in child order.
// Each body borrows the view of its own child through with_write_view,
// and the fork combines the children that the door gave back.
//
// The clause names two gates, and folding them behind one name to read as
// a single concept was measured and reverted.  The children half then
// goes through a variable template over a tuple of the child tags, which
// is one atomic constraint, so the compiler stops reporting there: the
// fixtures on this mint lost the conjunct that answered false, the pack
// that does not partition, and named a tuple wrapper instead.  Both
// halves stay spelled here.
//
// A body can give a value (the value of a body).  When a body gives one, the
// fork gives a Record of the value of each body, in child order, and the
// parent last.
//
// The fork owns a copy of each body and calls it with no consume, so each
// body holds no linear value by value.  Each body stores no borrow outside
// its call (FrameGates of foundation/core/DoorGates.h).  A deleted twin
// gives the reason of each refusal.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires CtxFitsPermissionForkInline<Ctx, Parent, Children...>
          && (detail::each_body_takes_its_child(^^Ctx, ^^Brand, ^^std::tuple<Children...>, ^^std::tuple<Callables...>))
          && (detail::LentValue<detail::lent_result_t<Callables, Children, Brand, Ctx>> && ...)
          && (::foundation::core::FrameGates<std::decay_t<Callables>> && ...)
[[nodiscard]] constexpr fork_result_t<Ctx, Parent, Brand, detail::fork_pack_<Children...>,
                                      detail::fork_pack_<std::decay_t<Callables>...>>
mint_permission_fork_inline(Ctx const& ctx, Permission<Parent, Brand>&& parent, Callables&&... callables) noexcept {
    using Result = fork_result_t<Ctx, Parent, Brand, detail::fork_pack_<Children...>,
                                 detail::fork_pack_<std::decay_t<Callables>...>>;
    detail::permission_fork_check_<false, Children...>();
    auto children = mint_permission_split_n<Children...>(ctx, std::move(parent));
    auto bodies = std::tuple<std::decay_t<Callables>...>{std::forward<Callables>(callables)...};
    if constexpr (std::same_as<Result, Permission<Parent, Brand>>) {
        auto& [... child] = children;
        auto& [... body] = bodies;
        // The comma fold runs the bodies in child order.  Each door gives its
        // child back into the place that it took the child from.  The fork
        // owns its copy of each body and runs it one time, so the copy goes
        // to the door by move, and the store check of the door reads it as a
        // body that the caller cannot read.
        ((child = with_write_view(ctx, std::move(child), std::move(body))), ...);
        // The children never left this frame.  The combine consumes each of
        // them, and it checks the split and the brand again.
        return mint_permission_combine_n<Parent>(ctx, std::move(child)...);
    } else {
        auto& [... child] = children;
        auto& [... body] = bodies;
        // A braced list runs its parts in order, so the bodies run in child
        // order, as in the arm above.  Each lend gives the token back into
        // its child, and its value into the Record.
        ::foundation::core::Record<detail::fork_value_t<std::decay_t<Callables>, Children, Brand, Ctx>...> values{
            detail::lend_value_(ctx, child, body)...};
        auto& [... value] = values;
        // The children never left this frame.  The combine runs after the
        // move of each value, in the order of the braced list.
        return Result{std::move(value)..., mint_permission_combine_n<Parent>(ctx, std::move(child)...)};
    }
}

// A fork with a body that holds a linear value by value binds to this
// overload, so the refusal gives its reason (LinearBody of
// foundation/core/DoorGates.h).  The body of each child is the test of
// each_body_takes_its_child, written as a fold of the concept that the test
// substitutes, as the fork on threads of fixy/concurrent/PermissionFork.h
// writes it.  The fold reads the bodies only when the counts agree.
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires(::foundation::core::LinearBody<std::decay_t<Callables>> || ...)
             && CtxFitsPermissionForkInline<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
             && (detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
void mint_permission_fork_inline(Ctx const& ctx, Permission<Parent, Brand>&& parent,
                                 Callables&&... callables) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A fork whose bodies hold no linear value, with a body that stores a borrow
// outside its call, binds to this overload, so the refusal gives its reason
// (StoringBody of foundation/core/DoorGates.h).
template <typename... Children, typename Ctx, typename Parent, typename Brand, typename... Callables>
    requires ::foundation::core::ArmsHoldNoLinearValue<std::decay_t<Callables>...>
              && (::foundation::core::StoringBody<std::decay_t<Callables>> || ...)
              && CtxFitsPermissionForkInline<Ctx, Parent, Children...> && (sizeof...(Children) == sizeof...(Callables))
              && (detail::PermissionForkBody<Callables, Children, Brand, Ctx> && ...)
void mint_permission_fork_inline(Ctx const& ctx, Permission<Parent, Brand>&& parent,
                                 Callables&&... callables) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

namespace row_discipline {
struct write_view;
}  // namespace row_discipline

}  // namespace foundation::permissions

// A view over a region folds the region's row as its payload, as the
// tokens and the read view do, so a view over an IO region is not a view
// over a pure one.
namespace foundation::diag {

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::WriteView<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::write_view,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

}  // namespace foundation::diag
