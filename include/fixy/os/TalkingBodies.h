#pragma once

// Bodies of one call of a thread door that talk to each other.
//
//   talk_groups_v<Bodies...>  the group of each body, in the order of the bodies
//   any_body_talks_v<Bodies...>
//                             true when one group holds two bodies or more
//
// Rule
//     Two bodies talk when each of them owns an end of one channel type.  The end
//     of a channel names its channel with the member type channel_type.  A body owns
//     an end that it captures by value, also inside a wrapper that names the end as
//     a type argument, such as a Linear or the handle of a session.  The bodies that
//     talk in one step or in more steps are one group, such as each stage of a
//     chain.  The types of the bodies tell the groups, so no caller states them.
//
//     Bodies that share only an Atomic or a barrier are in no group.  They give each
//     other no data, and each L3 group that they run on adds its cache and its
//     bandwidth to the memory.  A body that makes its end inside of its call is in
//     no group either, because its type does not show the end.
//
//     Two channels of one call site have one type.  Their bodies are then one group,
//     which can be larger than necessary.

#include <foundation/Closure.h>
#include <foundation/core/Array.h>
#include <foundation/core/Id.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <utility>

namespace fixy::thread {

struct TalkGroupTag final {};

// A group of bodies that talk to each other: the position of its first body in the
// call.  A body that talks to no other one is a group of its own.
using TalkGroup = ::foundation::core::Id<TalkGroupTag, std::uint32_t>;

namespace detail {

// Adds each channel that the type names: the channel of an end, or the channels of
// the type arguments of a wrapper.  Complexity: linear in the members of the type
// and of each type argument that it reaches.
consteval void add_channels_of_type_(::foundation::reflect::TypeNodeList& channels, std::meta::info type) {
    std::meta::info const bare = ::foundation::reflect::bare_type(type);
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) return;
    std::meta::info const named = ::foundation::reflect::member_named(bare, "channel_type");
    if (named != std::meta::info{} && std::meta::is_type(named)) {
        channels.push_back(::foundation::reflect::TypeNode{std::meta::dealias(named), true});
        return;
    }
    for (::foundation::reflect::TypeNode const& argument :
         ::foundation::reflect::argument_components_of(::foundation::reflect::TypeNode{bare, true})) {
        add_channels_of_type_(channels, argument.type);
    }
}

// Adds each channel of which the body owns an end.
consteval void add_channels_of_body_(::foundation::reflect::TypeNodeList& channels, std::meta::info body) {
    for (::foundation::closure::CaptureFact const& capture : ::foundation::closure::closure_facts(body)) {
        if (capture.kind == ::foundation::closure::CaptureKind::OwnValue)
            add_channels_of_type_(channels, capture.target);
    }
}

// True when the two bodies own an end of one channel type.
[[nodiscard]] consteval bool do_bodies_talk_(std::meta::info left, std::meta::info right) {
    ::foundation::reflect::TypeNodeList left_channels;
    ::foundation::reflect::TypeNodeList right_channels;
    add_channels_of_body_(left_channels, left);
    add_channels_of_body_(right_channels, right);
    for (::foundation::reflect::TypeNode const& mine : left_channels) {
        for (::foundation::reflect::TypeNode const& other : right_channels) {
            if (mine.type == other.type) return true;
        }
    }
    return false;
}

// The group of each body.  Two groups with bodies that talk become the group with
// the smaller position.  Complexity: the square of the count of the bodies, times
// the reads of two bodies and one walk of the groups.
template <typename... Bodies, std::size_t... Is>
[[nodiscard]] consteval ::foundation::core::FixedArray<TalkGroup, sizeof...(Bodies)>
join_talking_bodies_(std::index_sequence<Is...> /*order*/) {
    constexpr std::size_t count = sizeof...(Bodies);
    std::meta::info const bodies[count]{^^Bodies...};
    std::uint32_t groups[count]{};
    for (std::uint32_t body = 0; body < count; ++body) {
        groups[body] = body;
    }
    for (std::uint32_t left = 0; left < count; ++left) {
        for (std::uint32_t right = left + 1; right < count; ++right) {
            if (groups[left] == groups[right] || !do_bodies_talk_(bodies[left], bodies[right])) continue;
            std::uint32_t const kept = groups[left] < groups[right] ? groups[left] : groups[right];
            std::uint32_t const joined = groups[left] < groups[right] ? groups[right] : groups[left];
            for (std::uint32_t& group : groups) {
                if (group == joined) group = kept;
            }
        }
    }
    return ::foundation::core::FixedArray<TalkGroup, count>{TalkGroup{groups[Is]}...};
}

template <typename... Bodies>
[[nodiscard]] consteval bool does_any_body_talk_() {
    std::uint32_t position = 0;
    for (TalkGroup const group : join_talking_bodies_<Bodies...>(std::index_sequence_for<Bodies...>{})) {
        if (group.raw() != position) return true;
        ++position;
    }
    return false;
}

}  // namespace detail

// The group of each body of one call, in the order of the bodies.
template <typename... Bodies>
inline constexpr ::foundation::core::FixedArray<TalkGroup, sizeof...(Bodies)> talk_groups_v =
    detail::join_talking_bodies_<Bodies...>(std::index_sequence_for<Bodies...>{});

// True when two bodies of one call talk to each other.
template <typename... Bodies>
inline constexpr bool any_body_talks_v = detail::does_any_body_talk_<Bodies...>();

}  // namespace fixy::thread
