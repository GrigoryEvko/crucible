#pragma once

// The roster of the stable numbers of the session registry: one number for
// each shape of each family of fixy/session, for each note, and for each
// class of the base that a protocol names by position or by value.  The
// numbered id of a persisted protocol (foundation/reflect/NumberedId.h) reads
// a shape through this roster, so a rename of a shape moves no stored hash.
//
// Each number is combinator_number_base plus a place, and a place is never
// given again.  The labels and the payloads of a persisted protocol declare
// numbers below the base, so the id of a protocol keeps a shape apart from a
// label or a payload.  test_session_combinator_numbers checks that each
// shape of the registry has a row, and that no two rows share a number.

#include <fixy/Tagged.h>
#include <fixy/session/Checkpoint.h>
#include <fixy/session/Classification.h>
#include <fixy/session/Classified.h>
#include <fixy/session/ContentAddressed.h>
#include <fixy/session/Crash.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Flow.h>
#include <fixy/session/Fold.h>
#include <fixy/session/LabelWord.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Protocol.h>
#include <foundation/reflect/NumberedId.h>
#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace fixy::session {

// The block of the numbers of the roster.
inline constexpr std::uint64_t combinator_number_base = std::uint64_t{1} << 62;

namespace detail::shape_numbers {

using entry = ::foundation::reflect::numbered_entry;
inline constexpr std::uint64_t base = combinator_number_base;

inline constexpr entry roster[] = {
    {.entity = ^^Send, .number = base + 1},
    {.entity = ^^Recv, .number = base + 2},
    {.entity = ^^Select, .number = base + 3},
    {.entity = ^^Sender, .number = base + 4},
    {.entity = ^^Offer, .number = base + 5},
    {.entity = ^^Loop, .number = base + 6},
    {.entity = ^^Continue, .number = base + 7},
    {.entity = ^^Rec, .number = base + 8},
    {.entity = ^^Var, .number = base + 9},
    {.entity = ^^End, .number = base + 10},
    {.entity = ^^VendorPinned, .number = base + 11},
    {.entity = ^^Retired, .number = base + 12},
    {.entity = ^^Versioned, .number = base + 13},
    {.entity = ^^UnknownWord, .number = base + 14},
    {.entity = ^^Named, .number = base + 15},
    {.entity = ^^AnonymousPeer, .number = base + 16},
    {.entity = ^^Versions, .number = base + 17},
    {.entity = ^^PeerMsg, .number = base + 18},
    {.entity = ^^Labelled, .number = base + 19},
    {.entity = ^^Crash, .number = base + 20},
    {.entity = ^^Stop, .number = base + 21},
    {.entity = ^^ContentAddressed, .number = base + 22},
    {.entity = ^^Delegate, .number = base + 23},
    {.entity = ^^Accept, .number = base + 24},
    {.entity = ^^DelegatedSession, .number = base + 25},
    {.entity = ^^Commit, .number = base + 26},
    {.entity = ^^Abort, .number = base + 27},
    {.entity = ^^Roll, .number = base + 28},
    {.entity = ^^CTPayload, .number = base + 29},
    {.entity = ^^DeclassifyOnSend, .number = base + 30},
    {.entity = ^^SharedReader, .number = base + 31},
    {.entity = ^^transition::binder_level, .number = base + 32},
    {.entity = ^^::foundation::brand::DefaultBrand, .number = base + 33},
    {.entity = ^^Transferable, .number = base + 34},
    {.entity = ^^Returned, .number = base + 35},
    {.entity = ^^Borrowed, .number = base + 36},
    {.entity = ^^Released, .number = base + 37},
    {.entity = ^^detach_reason::InfiniteLoopProtocol, .number = base + 38},
    {.entity = ^^detach_reason::TransportClosedOutOfBand, .number = base + 39},
    {.entity = ^^detach_reason::TestInstrumentation, .number = base + 40},
    {.entity = ^^detach_reason::AsyncCancellation, .number = base + 41},
    {.entity = ^^detach_reason::OwnerLifetimeBoundEarlyExit, .number = base + 42},
    {.entity = ^^transition::numbered_label, .number = base + 43},
    {.entity = ^^::fixy::Tagged, .number = base + 44},
};

}  // namespace detail::shape_numbers

// The family of the numbered id of a persisted protocol: the roster of the
// shapes, and the name that a refusal gives.
inline constexpr ::foundation::reflect::numbered_family persisted_protocol_family{
    .name = "a persisted session protocol",
    .roster = detail::shape_numbers::roster,
    .roster_size = sizeof(detail::shape_numbers::roster) / sizeof(detail::shape_numbers::roster[0])};

// The numbered id of a type of a persisted protocol: a payload, a protocol, a
// role or a permission set, with each brand erased (brand_erased of
// fixy/session/Classification.h).  Complexity: linear in the nodes of the
// tree of the type, at compile time.
[[nodiscard]] consteval std::uint64_t
persisted_type_id(std::meta::info type, ::foundation::reflect::numbered_family family = persisted_protocol_family) {
    return ::foundation::reflect::numbered_id(detail::brand_erased(type), family);
}

// The family of the hello digest of a versioned protocol: the roster of the
// shapes, and the name that a refusal gives.  Two builds of two versions
// compare the digest, so it reads numbers and no name.
inline constexpr ::foundation::reflect::numbered_family versioned_protocol_family{
    .name = "a versioned session protocol",
    .roster = detail::shape_numbers::roster,
    .roster_size = persisted_protocol_family.roster_size};

namespace detail::shape_numbers {

[[nodiscard]] consteval bool is_shape(std::meta::info entity) {
    for (const entry& row : roster) {
        if (row.entity == entity) return true;
    }
    return false;
}

// The classes of the tree of a type that are no shape: each with its entity
// and its declared number.
consteval void collect_numbered(std::meta::info type, transition::stack<entry>& found) {
    type = std::meta::dealias(type);
    while (std::meta::is_reference_type(type) || std::meta::is_pointer_type(type) || std::meta::is_array_type(type)
           || std::meta::is_const_type(type) || std::meta::is_volatile_type(type)) {
        if (std::meta::is_reference_type(type))
            type = std::meta::remove_reference(type);
        else if (std::meta::is_pointer_type(type))
            type = std::meta::remove_pointer(type);
        else if (std::meta::is_array_type(type))
            type = std::meta::remove_extent(type);
        else
            type = std::meta::remove_cv(type);
        type = std::meta::dealias(type);
    }
    if (!std::meta::is_class_type(type) && !std::meta::is_enum_type(type)) return;
    const bool is_specialization = std::meta::has_template_arguments(type);
    const std::meta::info entity = is_specialization ? std::meta::template_of(type) : type;
    if (!is_shape(entity)) {
        transition::push(
            found, entry{.entity = entity, .number = ::foundation::reflect::declared_stable_number_of(type).value});
    }
    if (!is_specialization) return;
    for (const std::meta::info argument :
         ::foundation::reflect::reflection_list(std::meta::template_arguments_of(type))) {
        if (std::meta::is_type(argument)) collect_numbered(argument, found);
    }
}

}  // namespace detail::shape_numbers

// True when each type of the protocol reduces to numbers: each shape has a
// row of the roster, and each label, payload and role declares a
// stable_number below combinator_number_base, distinct from the number of
// each other such type of the protocol.  A type with no number stops the
// evaluation with a refusal that names the type and the family; a number in
// the block of the shapes and two types of one number stop it too.
// Complexity: quadratic in the classes of the protocol, at compile time.
[[nodiscard]] consteval bool is_numbered_protocol(std::meta::info protocol) {
    static_cast<void>(persisted_type_id(protocol));
    transition::stack<detail::shape_numbers::entry> found{};
    detail::shape_numbers::collect_numbered(detail::brand_erased(protocol), found);
    for (std::size_t place = 0; place < found.top; ++place) {
        const auto& one = found.items[place];
        if (one.number >= combinator_number_base) {
            ::foundation::reflect::refuse_at_compile_time(
                u8"fixy::session::diagnostic [Persisted_Number_In_The_Shape_Block]: a label, a payload or a role of a "
                u8"persisted session protocol declares a stable_number of 2^62 or more, the block of the shapes of "
                u8"fixy/session/ShapeNumbers.h.  Give it a number below 2^62.",
                one.entity);
        }
        for (std::size_t other = place + 1; other < found.top; ++other) {
            if (found.items[other].entity != one.entity && found.items[other].number == one.number) {
                ::foundation::reflect::refuse_at_compile_time(
                    u8"fixy::session::diagnostic [Persisted_Number_Repeated]: two types of a persisted session "
                    u8"protocol declare one stable_number, so their stored hashes would agree.  Give each its own "
                    u8"number.",
                    found.items[other].entity);
            }
        }
    }
    return true;
}

// A protocol whose recorder can write a persisted log.
template <typename P>
concept NumberedProtocol = is_numbered_protocol(^^P);

// True when each shape and each note of the session registry that the unit
// sees has a row of the roster.  A shape with no row stops the evaluation,
// and the refusal names it.  Unit is a type of the unit that asks, so the
// walk runs only in that unit and reads the registry that it sees.
// Complexity: the registrations times the rows.
template <typename Unit>
[[nodiscard]] consteval bool has_a_row_for_each_shape() {
    namespace tr = ::fixy::session::transition;
    const auto ask = [](std::meta::info shape) consteval {
        if (!detail::shape_numbers::is_shape(shape)) {
            ::foundation::reflect::refuse_at_compile_time(
                u8"fixy::session::diagnostic [Shape_Has_No_Number]: a shape of the session registry has no row of "
                u8"the roster of fixy/session/ShapeNumbers.h.  Give it the next number of the block.",
                shape);
        }
    };
    for (const std::meta::info member : tr::registrations_of(detail::protocol_registry, ^^tr::combinator)) {
        const auto entry = std::meta::extract<tr::combinator>(member);
        ask(entry.shape);
        if (entry.annotation != std::meta::info{}) ask(entry.annotation);
    }
    for (const std::meta::info member : tr::registrations_of(detail::protocol_registry, ^^tr::payload_rule)) {
        ask(std::meta::extract<tr::payload_rule>(member).shape);
    }
    return true;
}

// True when each number of the roster is in the block of the shapes, and no
// two rows share a number or an entity.  Complexity: quadratic in the rows.
[[nodiscard]] consteval bool is_shape_roster_distinct() {
    const auto& rows = detail::shape_numbers::roster;
    const std::size_t count = persisted_protocol_family.roster_size;
    for (std::size_t place = 0; place < count; ++place) {
        if (rows[place].number < combinator_number_base) return false;
        for (std::size_t other = place + 1; other < count; ++other) {
            if (rows[other].number == rows[place].number || rows[other].entity == rows[place].entity) return false;
        }
    }
    return true;
}

}  // namespace fixy::session
