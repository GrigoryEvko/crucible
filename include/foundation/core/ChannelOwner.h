#pragma once

// The gates on a body that can end a channel under one of its sides.
//
//   ReachesNoOwnerOf<Body, Channel>   the body of a frame door ends no channel of
//                                     the class through its captures
//   EndNoChannelOfAnother<Bodies...>  no body of one call ends a channel that
//                                     another body of the call names
//
// A side of a channel touches it after it stored its end, and the other side can
// be awake and see that end first (the owner of the channel of
// fixy/concurrent/PermissionedChannel.h).  So the owner of a channel stands outside
// both sides.  A frame door asks the first gate of its body.  A door that runs two
// bodies at the same time asks the second one, because there one body can own the
// channel and the other one can hold a side of it.
//
// Both gates judge by type.  So the first one also refuses an owner of a different
// channel of the class, and the second one also refuses a body that owns a different
// channel of a class that another body names.
//
// The gates do not see these owners:
//   - An owner in static storage that the body names with no capture.
//   - An owner that an object names through a borrow of its own.
//   - An owner in a mutable member of an object that the body names as const.
//   - An owner that states no by_arguments{} of foundation/Transfer.h, such as
//     std::unique_ptr or std::optional.
//   - An owner of a class with a public channel_form of its own, which counts as a
//     part of a channel.
//   - An owner in a HandoffSlot that one shared body takes out on one thread while a
//     second thread calls the same body.  The second gate compares two bodies, and not
//     two calls of one body.
//
// The second gate finds a name of a channel at each depth, also behind a borrow that an
// object holds.
//
// Complexity: linear in the types that the captures name and hold, at compile time
// only.  A unit keeps one answer of each capture type for each channel, and only a
// body that reaches an owner of some channel asks for a class.

#include <foundation/Transfer.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

namespace detail {

// A pointer to a class that states the form of a channel converts to this class:
// a channel, an end of a channel, or a handle or a token of an end.
struct ChannelPartTest final {
    template <class Class>
        requires requires { Class::channel_form; }
    consteval ChannelPartTest(Class*) noexcept {}
};

// A pointer to a channel converts to this class, and a pointer to an end or to a
// handle of a channel does not: only a channel names the tag of its whole.
struct ChannelTest final {
    template <class Class>
        requires requires {
            Class::channel_form;
            typename Class::whole_tag;
        }
    consteval ChannelTest(Class*) noexcept {}
};

[[nodiscard]] consteval bool passes_channel_test_(std::meta::info type, std::meta::info test) {
    return std::meta::is_convertible_type(std::meta::add_pointer(type), test);
}

// What a part of a body names: the part itself, or the object behind its reference,
// its pointer or its borrow.  is_const tells whether the name gives only a read of
// the object, and is_held tells that the body holds the object itself.
struct NamedObject final {
    std::meta::info type{};
    bool is_const = false;
    bool is_held = false;
};

// The object that a part of a body names.  A pointer and a borrow behind a reference
// give their object too.  The constness of that object decides, and not the constness
// of its name: a const pointer and a const Ref still give a write.  Only a const borrow
// with refers_deep{} gives const access.  A pointer and a borrow are no nodes of a walk,
// so no kept answer of them is older than the definition of the class of their object.
// A pointer to a function names no object, and it gives a null type.
[[nodiscard]] consteval NamedObject named_object_of_(TypePart const& part) {
    namespace tr = ::foundation::transfer;
    bool const was_const = part.has(PartFact::was_const);
    std::meta::info const type = ::foundation::reflect::bare_type(std::meta::remove_all_extents(part.type));
    if (std::meta::is_pointer_type(type)) {
        std::meta::info const target = std::meta::dealias(std::meta::remove_pointer(type));
        if (std::meta::is_function_type(target)) return NamedObject{};
        return NamedObject{::foundation::reflect::bare_type(target), std::meta::is_const_type(target), false};
    }
    if (is_class_or_union_(type) && std::meta::is_complete_type(type) && ::foundation::reflect::has_annotations(type)) {
        tr::detail::BorrowTarget const borrow = tr::detail::borrow_target_of(type);
        if (borrow.is_found) {
            bool const gives_a_read = was_const && tr::detail::states(type, ^^tr::refers_deep);
            return NamedObject{borrow.node.type, borrow.node.was_const || gives_a_read, false};
        }
    }
    return NamedObject{type, was_const, !part.has(PartFact::was_reference)};
}

// True when the named object is a part of the body: the body holds it, or it is a closure,
// whose captures the body can use through its call.
[[nodiscard]] consteval bool is_in_the_body_(NamedObject const& named) {
    return named.is_held || (named.type != std::meta::info{} && is_closure_class_(named.type));
}

// Lists the type in the region, unless it is null or the unit only declares its class,
// as the class of a handle of a C library.  No code of the unit can end a channel in an
// object of such a class.
consteval void list_defined_(TypeWalk& walk, std::meta::info type, WalkRegion region) {
    if (type == std::meta::info{}) return;
    WalkNode const node = reached_node_(type, region);
    if (node.may_read || !is_class_or_union_(node.type)) walk.push(node);
}

// Lists a part of a class in the region, with its kept parts when the parent gave them.
consteval void list_part_(TypeWalk& walk, TypePart const& part, WalkRegion region) {
    if (part.kept != std::meta::info{}) {
        walk.push_held(part, region);
    } else {
        list_defined_(walk, part.type, region);
    }
}

// How a class holds a part: in its own bytes, or in storage that it owns.
enum class HeldIn : unsigned char {
    its_bytes,
    owned_storage,
};

// Calls take(part, HeldIn) for each part of the class of the node: each base and each member,
// or the value of a payload cell, which stands in raw words with no member that names it.  An
// owner gives the arguments that it owns, and no member, because its members are the address
// of its storage.  A borrow gives nothing, because named_object_of_ follows it.  The kept
// parts give all of that with no second reflection.  They trust a mark only in the base, so an
// owner outside the base takes the second read.
template <class Take>
consteval void read_held_(TypeWalk& walk, WalkNode const& node, Take const& take) {
    namespace tr = ::foundation::transfer;
    if (is_closure_class_(node.type)) {
        for (::foundation::reflect::TypeNode const& capture : walk.direct_parts(node)) {
            unsigned char facts = 0;
            if (capture.was_reference) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_reference));
            if (capture.was_const) facts = static_cast<unsigned char>(facts | bit_of_(PartFact::was_const));
            take(TypePart{.type = capture.type, .facts = facts}, HeldIn::its_bytes);
        }
        return;
    }
    TypeParts const parts = walk.open(node);
    if (walk.is_stopped() || parts.is_borrow) return;
    PartRun const run = parts.run();
    if (parts.states_by_arguments) {
        for (std::size_t index = 0; index < parts.argument_count; ++index) {
            if (run[index].has(PartFact::is_owned)) take(run[index], HeldIn::owned_storage);
        }
        return;
    }
    if (parts.is_payload_cell) {
        take(TypePart{.type = parts.first_argument}, HeldIn::its_bytes);
        return;
    }
    tr::detail::OwnedArguments const own = tr::detail::StatedMarks{node.type}.owned();
    if (own.is_stated()) {
        for (::foundation::reflect::TypeNode const& argument : tr::detail::owned_argument_nodes(node.type, own)) {
            take(TypePart{.type = argument.type}, HeldIn::owned_storage);
        }
        return;
    }
    for (std::size_t index = parts.member_start; index < parts.size; ++index)
        take(run[index], HeldIn::its_bytes);
}

// A class with a trivial move holds no owner, because the move of an owner empties its
// source, and it holds no channel, because a channel does not move.  The test is not the
// one of a trivially copyable class, which GCC gives also to a class with no move.
[[nodiscard]] consteval bool holds_no_channel_(std::meta::info type) {
    return std::meta::is_trivially_move_constructible_type(type);
}

// The predicate "a body can end a channel".  A hit is a channel that an owner of
// storage owns, such as a Box, when the body can write the owner.  The channel can also
// lie by value in a class that the owner owns.  With a target, only a channel of that
// class is a hit.
//
// Regions
//   captured  the bytes of the body, and what an owner in them owns.  Each part gives
//             the object that it names (named_object_of_) when the body can write it.
//             A closure behind a capture is a part of the body, so it stays here
//   object    an object that a capture names, and each part that it holds by
//             value.  A channel is no hit here, because a channel does not move,
//             so a reference to it ends nothing
//   owned     an object that an owner of captured or of object owns, and each part
//             that it holds by value.  A channel is a hit here
//
// The walk goes one borrow deep: it follows no borrow that an object holds.  So a
// capture of this costs the parts of its class, and not each class that the
// object can reach.
struct ReachesChannelOwner final {
    static constexpr WalkRegion captured = WalkRegion::first;
    static constexpr WalkRegion object = WalkRegion::second;
    static constexpr WalkRegion owned = WalkRegion::third;

    std::meta::info target{};

    // A capture can hold a borrow, so the walk reads it also when its move is trivial.
    [[nodiscard]] static consteval bool is_free(WalkNode const& node) {
        return node.region != captured && node.may_read && holds_no_channel_(node.type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        WalkRegion const region = node.region;
        if (std::meta::is_array_type(type)) {
            list_defined_(walk, std::meta::remove_all_extents(type), region);
            return false;
        }
        if (!is_class_or_union_(type) || is_free(node)) return false;
        // An end, a handle or a token of a channel owns no channel, and a channel is clear
        // while no owner owns it.
        if (passes_channel_test_(type, ^^ChannelPartTest)) {
            return region == owned && passes_channel_test_(type, ^^ChannelTest)
                && (target == std::meta::info{} || type == target);
        }
        read_held_(walk, node, [&walk, region](TypePart const& part, HeldIn place) consteval {
            if (region == captured) {
                NamedObject const named = named_object_of_(part);
                if (is_in_the_body_(named)) {
                    list_defined_(walk, named.type, captured);
                } else if (!named.is_const) {
                    list_defined_(walk, named.type, object);
                }
            }
            if (part.has(PartFact::was_reference)) return;
            if (region == owned || place == HeldIn::owned_storage) {
                list_part_(walk, part, owned);
            } else if (region == object && !part.has(PartFact::was_const) && !part.has(PartFact::is_plain)) {
                // A plain part holds no owner at any depth.
                list_part_(walk, part, object);
            }
        });
        return walk.is_stopped();
    }
};

// The predicate "a body names a channel that the body ender can end".  A hit is a
// channel behind a reference, a pointer or a borrow of the body, when ender reaches an
// owner of a channel of its class.  Const names count too, because an end of the channel
// races with each read of it.  An end, a handle or a token with a form of its own is no
// name: the frame door that gave it refused an owner of its channel in its body.
//
// Regions
//   captured  the bytes of the body, and what an owner in them owns.  A channel that the
//             body itself owns is no hit, because no other body names it here
//   object    an object that a capture names, each part that it holds, and each object that
//             an owner in it owns.  A channel is a hit here
//
// The walk follows each borrow at each depth, because a body can use a side through an
// object that borrows the channel.  It runs only for a body beside one that reaches an
// owner, so a call with no owner pays nothing for it.
struct NamesChannelOf final {
    static constexpr WalkRegion captured = WalkRegion::first;
    static constexpr WalkRegion object = WalkRegion::second;

    std::meta::info ender{};

    // A plain class holds no borrow and no owner at any depth.
    [[nodiscard]] static consteval bool is_free(WalkNode const& node) {
        return node.region == object && node.may_read && is_class_or_union_(node.type) && holds_no_channel_(node.type)
            && is_plain_class_(node.type);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        WalkRegion const region = node.region;
        // A pointer, an array and a borrow give their object, also behind another one.
        NamedObject const behind = named_object_of_(TypePart{.type = type});
        if (behind.type != type) {
            list_defined_(walk, behind.type, behind.is_held ? region : object);
            return false;
        }
        if (!is_class_or_union_(type) || is_free(node)) return false;
        if (passes_channel_test_(type, ^^ChannelPartTest)) {
            if (region != object || !passes_channel_test_(type, ^^ChannelTest)) return false;
            KeptTests owners = KeptTests::made_for<ReachesChannelOwner>(type);
            return !::foundation::core::detail::is_clear_root_(ReachesChannelOwner{type}, ender,
                                                               ReachesChannelOwner::captured, owners);
        }
        read_held_(walk, node, [&walk, region](TypePart const& part, HeldIn /*place*/) consteval {
            NamedObject const named = named_object_of_(part);
            list_defined_(walk, named.type, region == captured && is_in_the_body_(named) ? captured : object);
        });
        return walk.is_stopped();
    }
};

// True when no body ends a channel that another one of them names.  Most bodies reach no
// owner of a channel, and then the one kept answer of each capture is the whole cost.
template <class... Bodies>
[[nodiscard]] consteval bool end_no_channel_of_another_() {
    std::meta::info const bodies[] = {std::meta::dealias(^^std::remove_cvref_t<Bodies>)...};
    KeptTests owners = KeptTests::named<ReachesChannelOwner>();
    for (std::size_t ender = 0; ender < sizeof...(Bodies); ++ender) {
        if (std::meta::is_empty_type(bodies[ender])
            || ::foundation::core::detail::is_clear_root_(ReachesChannelOwner{}, bodies[ender],
                                                          ReachesChannelOwner::captured, owners)) {
            continue;
        }
        KeptTests names = KeptTests::made_for<NamesChannelOf>(bodies[ender]);
        for (std::size_t other = 0; other < sizeof...(Bodies); ++other) {
            if (other != ender
                && !::foundation::core::detail::is_clear_root_(NamesChannelOf{bodies[ender]}, bodies[other],
                                                               NamesChannelOf::captured, names)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace detail

// A body that cannot end a channel of the class Channel through its captures
// (ReachesChannelOwner).  The first question names no class, so a unit keeps one
// answer of each capture type for each channel.
template <class Body, class Channel>
concept ReachesNoOwnerOf = ::foundation::core::detail::is_clear_named_root_<detail::ReachesChannelOwner>(
                               ^^std::remove_cvref_t<Body>, detail::ReachesChannelOwner::captured)
                        || ::foundation::core::detail::is_clear_named_root_<detail::ReachesChannelOwner, Channel>(
                               ^^std::remove_cvref_t<Body>, detail::ReachesChannelOwner::captured);

// Bodies that run at the same time, where no body can end a channel that another one
// names (NamesChannelOf).  One body can own a channel that no other body names.
template <class... Bodies>
concept EndNoChannelOfAnother = detail::end_no_channel_of_another_<Bodies...>();

}  // namespace foundation::core

// The end of the reason of a door that runs bodies at the same time.  Each door puts its
// name before it.
#define CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL                                                               \
    "one body of this call can end a channel that another body of the call names, such as through a Box that " \
    "it holds.  The other side can still touch the channel after the first one saw its end.  Keep the owner "  \
    "in the frame around the call, and capture the channel by reference in each body, [&wire = *box].  If "    \
    "a body captures this, capture only the member that it needs (EndNoChannelOfAnother of "                   \
    "foundation/core/ChannelOwner.h)"
