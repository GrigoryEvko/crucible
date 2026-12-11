#pragma once

// A nested sub-protocol: Do<Sub, Next, As<SubRole, CallerRole>...> calls the
// protocol Sub as one step of the caller, then goes on with Next (the do of
// Scribble).
//
//   struct Asker {};
//   struct Teller {};
//   using Ask = Select<Sender<Asker>, Send<PeerMsg<Teller, Question, int>, End>, End>;
//   using Caller = Recv<int, Do<Ask, Send<bool, End>, As<Asker, Client>, As<Teller, Server>>>;
//
// Do is an alias, not a node: it inlines Sub at its place, with each role of
// Sub renamed to the role of the caller that its As names, and composes Next
// at each End of Sub (compose_t of fixy/session/Protocol.h).  So no walk, no
// handle and no mint of the layer learns a new node.
//
// The roles of a protocol are the roles that the note of each choice names
// (Sender<Role>) and the role that the rule of a payload names as its peer,
// as the peer of a keyed message or of a crash label.  The protocol of a
// named state is renamed into a new named state, which the fold names.  The
// protocol that a hand-off carries keeps its roles: they are the roles of
// another session.
//
// The build refuses, each with a named diagnostic:
//   Do_Sub_Open           Sub holds a Continue or a Var that it does not bind,
//                         which would bind a loop of the caller
//   Do_Sub_Ill_Formed     Sub is not well-formed alone
//   Do_Sub_Never_Returns  Sub reaches no End, so Next could never run
//   Do_Role_Unknown       an As names a role that Sub does not name
//   Do_Role_Unmapped      a role of Sub has no As.  An unmapped role that
//                         shares a name with a role of the caller would bind
//                         to it in silence, so the map is total
//   Do_Role_Map_Not_Injective
//                         one role of Sub is mapped two times, or two roles
//                         of Sub go to one role of the caller

#include <fixy/session/Classification.h>
#include <fixy/session/Fold.h>
#include <fixy/session/Protocol.h>

#include <cstddef>
#include <meta>

namespace fixy::session {

// One pair of a role map: the role of the sub-protocol and the role of the
// caller that it becomes.
template <typename SubRole, typename CallerRole>
struct As {
    using sub_role = SubRole;
    using caller_role = CallerRole;
};

namespace detail::sub_protocol {

namespace tr = ::fixy::session::transition;

// The roles of a payload: the peer that its rule names, or none.
[[nodiscard]] consteval std::meta::info peer_of_payload(std::meta::info payload) {
    const payload_lookup rule = payload_rule_of(payload);
    if (!rule.is_found || rule.entry.peer_argument == tr::npos) return {};
    return rule_argument_of(payload, rule.entry.peer_argument);
}

// The roles that a protocol names, each one time: the role of the note of
// each choice and the peer of each payload with a rule that names one.  The
// protocol that a hand-off carries is not entered.  Complexity: one fold,
// linear in the distinct nodes, times the joins of the runs of roles.
struct roles_algebra {
    using result = tr::static_run<std::meta::info>;
    using context = int;

    template <class Child>
    consteval result terminal(const tr::node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result back(const tr::node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result step(const tr::node& view, context ctx, const Child& child) const {
        const result below = child(view.next, ctx);
        if (view.entry.payload_is_protocol) return below;
        const std::meta::info peer = peer_of_payload(view.payload);
        return peer == std::meta::info{} ? below : tr::join_runs(tr::run_of_one(peer), below);
    }
    template <class Child>
    consteval result choice(const tr::node& view, context ctx, const Child& child) const {
        result roles = view.note_role == std::meta::info{} ? result{} : tr::run_of_one(view.note_role);
        for (const std::meta::info branch : view.branches)
            roles = tr::join_runs(roles, child(branch, ctx));
        return roles;
    }
    template <class Child>
    consteval result binder(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result wrapper(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result marker(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval result named(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    consteval result unregistered(const tr::node&, context) const { return {}; }
};

[[nodiscard]] consteval tr::static_run<std::meta::info> roles_of(std::meta::info protocol) {
    require_acyclic_names(protocol);
    return tr::fold(protocol_registry, protocol, roles_algebra{}, 0);
}

// True when the protocol reaches a terminal that composition replaces, the
// End where the caller goes on.  A back node goes back into a loop, so it
// reaches no End of its own.  Complexity: one fold, linear in the distinct
// nodes.
struct returns_algebra {
    using result = bool;
    using context = int;

    template <class Child>
    consteval bool terminal(const tr::node& view, context, const Child&) const {
        return !view.entry.absorbs_suffix;
    }
    template <class Child>
    consteval bool back(const tr::node&, context, const Child&) const {
        return false;
    }
    template <class Child>
    consteval bool step(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool choice(const tr::node& view, context ctx, const Child& child) const {
        for (const std::meta::info branch : view.branches) {
            if (child(branch, ctx)) return true;
        }
        return false;
    }
    template <class Child>
    consteval bool binder(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool wrapper(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool marker(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    template <class Child>
    consteval bool named(const tr::node& view, context ctx, const Child& child) const {
        return child(view.next, ctx);
    }
    consteval bool unregistered(const tr::node&, context) const { return false; }
};

// The role of Sub that an As pair names, and the role of the caller that it
// becomes.
[[nodiscard]] consteval std::meta::info sub_role_of(std::meta::info pair) {
    return std::meta::dealias(tr::template_arguments_run(std::meta::dealias(pair))[0]);
}

[[nodiscard]] consteval std::meta::info caller_role_of(std::meta::info pair) {
    return std::meta::dealias(tr::template_arguments_run(std::meta::dealias(pair))[1]);
}

// The role of the caller that a role of Sub becomes under the map, which is
// a type that lists the As pairs as its template arguments, or the role
// itself when no pair names it.
[[nodiscard]] consteval std::meta::info mapped_role(std::meta::info map, std::meta::info role) {
    for (const std::meta::info pair : tr::template_arguments_run(map)) {
        if (sub_role_of(pair) == role) return caller_role_of(pair);
    }
    return role;
}

// The specialization `type` with its argument at `place` renamed.
// Complexity: linear in the arguments and in the map.
[[nodiscard]] consteval std::meta::info with_argument_renamed(std::meta::info type, std::size_t place,
                                                              std::meta::info map) {
    tr::stack<std::meta::info> arguments{};
    std::size_t index = 0;
    for (const std::meta::info argument : tr::template_arguments_run(std::meta::dealias(type))) {
        tr::push(arguments, index == place ? mapped_role(map, std::meta::dealias(argument)) : argument);
        ++index;
    }
    return std::meta::substitute(std::meta::template_of(std::meta::dealias(type)), arguments);
}

// The protocol with each role renamed under the map: the note of each choice
// and the peer of each payload.  The protocol that a hand-off carries keeps
// its roles.  A named state becomes the named state of the renamed protocol,
// which the fold names.  Complexity: one fold, linear in the distinct nodes.
struct rename_algebra {
    using result = std::meta::info;
    using context = int;
    std::meta::info registry{};
    std::meta::info map{};

    template <class Child>
    consteval std::meta::info terminal(const tr::node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info back(const tr::node& view, context, const Child&) const {
        return view.type;
    }
    template <class Child>
    consteval std::meta::info step(const tr::node& view, context ctx, const Child& child) const {
        const std::meta::info next = child(view.next, ctx);
        if (view.entry.payload_is_protocol) return std::meta::substitute(view.entry.shape, {view.payload, next});
        const payload_lookup rule = payload_rule_of(view.payload);
        const bool has_peer = rule.is_found && rule.entry.peer_argument != tr::npos;
        const std::meta::info payload =
            has_peer ? with_argument_renamed(view.payload, rule.entry.peer_argument, map) : view.payload;
        return std::meta::substitute(view.entry.shape, {payload, next});
    }
    template <class Child>
    consteval std::meta::info choice(const tr::node& view, context ctx, const Child& child) const {
        tr::stack<std::meta::info> mapped{};
        for (const std::meta::info branch : view.branches)
            tr::push(mapped, child(branch, ctx));
        tr::node renamed = view;
        if (view.annotation != std::meta::info{}) renamed.annotation = with_argument_renamed(view.annotation, 0, map);
        return tr::detail::rebuild_choice(registry, renamed, view.entry.shape, mapped);
    }
    template <class Child>
    consteval std::meta::info binder(const tr::node& view, context ctx, const Child& child) const {
        return tr::detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info wrapper(const tr::node& view, context ctx, const Child& child) const {
        return tr::detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info marker(const tr::node& view, context ctx, const Child& child) const {
        return tr::detail::rebuild_over(view, view.entry.shape, child(view.next, ctx));
    }
    template <class Child>
    consteval std::meta::info named(const tr::node& view, context ctx, const Child& child) const {
        return tr::detail::fold_named(registry, view, view.entry.shape, child(view.next, ctx), *this, ctx);
    }
    consteval std::meta::info unregistered(const tr::node& view, context) const { return view.type; }
};

// The list of the As pairs of one call, as one type.
template <class... Maps>
struct role_map {};

// The first rule that a call breaks, or none.
enum class do_fault : std::uint8_t {
    none,
    sub_open,
    sub_ill_formed,
    sub_never_returns,
    role_unknown,
    role_unmapped,
    role_map_not_injective
};

[[nodiscard]] consteval bool is_as_pair(std::meta::info pair) {
    const std::meta::info named = std::meta::dealias(pair);
    return std::meta::has_template_arguments(named) && std::meta::template_of(named) == ^^As;
}

// The first rule that the call of `sub` under `map` breaks, or none.  The
// checks of Sub come before the checks of the map.  Complexity: the folds of
// Sub, and the product of the count of the pairs and of the roles.
[[nodiscard]] consteval do_fault fault_of_call(std::meta::info sub, std::meta::info map) {
    if (tr::has_open_back(protocol_registry, sub)) return do_fault::sub_open;
    if (!well_formed_of(sub, ^^void)) return do_fault::sub_ill_formed;
    if (!tr::fold(protocol_registry, sub, returns_algebra{}, 0)) return do_fault::sub_never_returns;
    const tr::static_run<std::meta::info> roles = roles_of(sub);
    const tr::static_run<std::meta::info> pairs = tr::template_arguments_run(map);
    for (const std::meta::info pair : pairs) {
        if (!is_as_pair(pair)) return do_fault::role_unknown;
        if (!tr::run_holds(roles, sub_role_of(pair))) return do_fault::role_unknown;
    }
    for (const std::meta::info role : roles) {
        bool is_mapped = false;
        for (const std::meta::info pair : pairs)
            is_mapped = is_mapped || sub_role_of(pair) == role;
        if (!is_mapped) return do_fault::role_unmapped;
    }
    for (std::size_t first = 0; first < pairs.size(); ++first) {
        for (std::size_t second = first + 1; second < pairs.size(); ++second) {
            if (sub_role_of(pairs[first]) == sub_role_of(pairs[second])
                || caller_role_of(pairs[first]) == caller_role_of(pairs[second]))
                return do_fault::role_map_not_injective;
        }
    }
    return do_fault::none;
}

template <typename Sub, typename Next, typename... Maps>
struct do_view {
private:
    static constexpr do_fault fault = fault_of_call(^^Sub, ^^role_map<Maps...>);
    static_assert(fault != do_fault::sub_open,
                  "fixy::session::diagnostic [Do_Sub_Open]: the sub-protocol holds a Continue or a Var that it does "
                  "not bind, so it would bind a loop of the caller.  Close each loop of the sub-protocol inside it.");
    static_assert(fault != do_fault::sub_ill_formed,
                  "fixy::session::diagnostic [Do_Sub_Ill_Formed]: the sub-protocol is not well-formed alone.  "
                  "is_well_formed_v and ensure_recursion_well_formed name the fault.");
    static_assert(fault != do_fault::sub_never_returns,
                  "fixy::session::diagnostic [Do_Sub_Never_Returns]: the sub-protocol reaches no End, so the protocol "
                  "after the call could never run.  Give the sub-protocol an exit, or write it with no Do.");
    static_assert(fault != do_fault::role_unknown,
                  "fixy::session::diagnostic [Do_Role_Unknown]: an As names a role that the sub-protocol does not "
                  "name, or a map argument is no As.  Map only the roles that the notes and the keyed messages of "
                  "the sub-protocol name.");
    static_assert(fault != do_fault::role_unmapped,
                  "fixy::session::diagnostic [Do_Role_Unmapped]: a role of the sub-protocol has no As.  An unmapped "
                  "role that shares a name with a role of the caller would bind to it in silence, so map each role.");
    static_assert(fault != do_fault::role_map_not_injective,
                  "fixy::session::diagnostic [Do_Role_Map_Not_Injective]: one role of the sub-protocol is mapped two "
                  "times, or two roles of the sub-protocol go to one role of the caller.");

    static consteval std::meta::info renamed() {
        if (fault != do_fault::none) return ^^End;
        return tr::fold(protocol_registry, ^^Sub, rename_algebra{protocol_registry, ^^role_map<Maps...>}, 0);
    }

public:
    using type = compose_t<typename[:renamed():], Next>;
};

}  // namespace detail::sub_protocol

// The call of Sub as one step, with each role of Sub renamed by its As, and
// Next after each End of Sub.
template <typename Sub, typename Next, typename... Maps>
using Do = typename detail::sub_protocol::do_view<Sub, Next, Maps...>::type;

}  // namespace fixy::session
