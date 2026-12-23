#pragma once

// The checks that compare the parts of the collision rules with each
// other.
//
// fixy/Collision.h holds the rules and the joined atom roster, and
// fixy/collision/Codes.h holds the codes and the corpus.  Each check of
// this header compares two lists that a person writes separately.  A
// check gives the names of the offenders and not a bool, so its message
// can name the roster, the code or the member to correct.  The check
// files call these checks, and no other header includes this header.

#include <fixy/Atom.h>
#include <fixy/Axis.h>
#include <fixy/Collision.h>
#include <fixy/collision/Codes.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/BuildText.h>
#include <foundation/core/Text.h>
#include <foundation/reflect/Anchor.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/ConstevalText.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <meta>

namespace fixy {

namespace collision {

// ---------------------------------------------------------------------
// Every declared atom roster is joined into all_atom_roster.
//
// The join in fixy/Collision.h is a hand-written list, and the guard
// beside it only notices a missing family when the family's AXIS ends up
// with no atoms at all.  A roster whose axis is populated by some other family is
// invisible to it: the atoms exist, nothing reads them, and the guard
// whose name promises completeness reports clean.  That is how
// fixy/concurrent/Spawn.h's three atoms sat outside the population while the
// check said every axis was covered, and it is the same shape as an
// allowlist key naming a file that is gone — a guard that cannot fail
// the way its name implies.
//
// So the relation is stated over the DECLARATIONS rather than over the
// axes.  A `*_atom_roster` alias in fixy::atom::detail must have every
// one of its atoms reachable from all_atom_roster.  A roster composed of
// sub-rosters satisfies it through the parent, which is why the io, fs,
// mmap and leak sets pass without being named in the join.
//
// The walk sees what its translation unit has included, so the check
// file of this header covers the families that this header includes and
// no more.  The complete answer needs a vantage point after every header
// that can declare a roster: the walk units of
// test/layer/walks_across_headers.cpp compile the check file of this
// header after each such header (test/layer/walk-checks.txt).  The
// fixtures neg_atom_roster_declared_not_joined and
// neg_atom_roster_sample_set_joined show that each check fires.
// Both this file and the check that every atom has a consumer read this
// derivation rather than building a second set.
//
// The Site parameter is what makes that second vantage point possible.
// std::meta::members_of answers as of the point where the walk is
// INSTANTIATED, and a specialization is instantiated once: a later call
// to the same specialization returns the earlier point's answer.  A
// non-template walk is frozen at this header's own line and can never
// see a roster declared by a header included after it.  Each vantage
// point passes its own tag type instead, so its call is a fresh
// specialization that walks the namespace as its translation unit has it
// at that line.  Reusing another site's tag silently reuses that site's
// answer, which is the one way to get a wrong clean result here.

namespace detail {

// The members of a roster, each dealiased, so two spellings of one atom
// give one reflection.
template <class Roster>
[[nodiscard]] consteval ::foundation::reflect::ConstevalList<std::meta::info> dealiased_roster_members_() {
    ::foundation::reflect::ConstevalList<std::meta::info> types;
    for (std::meta::info const member : ::foundation::reflect::read_template_arguments(std::meta::dealias(^^Roster)))
        types.push(std::meta::dealias(member));
    return types;
}

template <class Roster>
inline constexpr auto dealiased_roster_members_v = std::define_static_array(dealiased_roster_members_<Roster>());

// True when each member of the roster is in the population, the joined
// population unless a caller names another.  The loops compare
// reflections, so the walk instantiates one function for each roster and
// none for each atom.  The population is a template parameter, so only a
// call reads its table.  Complexity: the roster size times the
// population, in plain compares of reflections.
template <class Roster, class Population = all_atom_roster>
[[nodiscard]] consteval bool every_atom_joined_() noexcept {
    for (const std::meta::info member : dealiased_roster_members_v<Roster>) {
        bool is_held = false;
        for (const std::meta::info joined : dealiased_roster_members_v<Population>) {
            if (joined == member) {
                is_held = true;
                break;
            }
        }
        if (!is_held) return false;
    }
    return true;
}

}  // namespace detail

// The offending rosters' names, comma-separated, or empty when every
// declared roster is joined.  Answering with the NAMES rather than a bool
// is what lets the diagnostic say which roster and leaves the reader one
// edit from the join site.
//
// Every offender, not the first.  Reporting only the first would make one
// known offender mask every other, which is how a second orphan would
// arrive unnoticed while the guard was already red for the first — and it
// would also make the guard's own self-test unable to tell its injected
// probe from the offender already there.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"

template <class Site>
[[nodiscard]] consteval ::foundation::core::TextView roster_declared_but_not_joined() {
    ::foundation::reflect::anchored_t<^^Site, ::foundation::reflect::ConstevalText> offenders;
    static constexpr ::foundation::reflect::ReflectionList members = ::foundation::reflect::reflection_list<^^Site>(
        std::meta::members_of(^^::fixy::atom::detail, std::meta::access_context::current()));
    template for (constexpr auto member : members) {
        if constexpr (std::meta::is_type_alias(member)) {
            if constexpr (::foundation::core::ends_with(::foundation::core::identifier_text(member), "_atom_roster")) {
                using Roster = [:std::meta::dealias(member):];
                if constexpr (!detail::every_atom_joined_<Roster>()) {
                    if (!offenders.is_empty()) offenders.append(", ");
                    offenders.append_identifier(member);
                }
            }
        }
    }
    if (offenders.is_empty()) return {};
    return ::foundation::core::mint_static_text(offenders);
}

// The other direction, and it is what keeps the first from being dodged
// by a rename.  A set named `*_atom_samples` is representative
// instantiations for a local self-test and is deliberately OUTSIDE the
// population; if one is joined, the two categories have blurred and the
// name no longer says which it is.
template <class Site>
[[nodiscard]] consteval ::foundation::core::TextView sample_set_wrongly_joined() {
    ::foundation::reflect::anchored_t<^^Site, ::foundation::reflect::ConstevalText> offenders;
    static constexpr ::foundation::reflect::ReflectionList members = ::foundation::reflect::reflection_list<^^Site>(
        std::meta::members_of(^^::fixy::atom::detail, std::meta::access_context::current()));
    template for (constexpr auto member : members) {
        if constexpr (std::meta::is_type_alias(member)) {
            if constexpr (::foundation::core::ends_with(::foundation::core::identifier_text(member), "_atom_samples")) {
                using Samples = [:std::meta::dealias(member):];
                if constexpr (detail::every_atom_joined_<Samples>()) {
                    if (!offenders.is_empty()) offenders.append(", ");
                    offenders.append_identifier(member);
                }
            }
        }
    }
    if (offenders.is_empty()) return {};
    return ::foundation::core::mint_static_text(offenders);
}

#pragma GCC diagnostic pop

// The two diagnostics.
//
// P2741R3 lets a static_assert message be computed, and that is the only
// reason this relation can NAME the offending roster instead of saying
// that one of them is wrong.  A reader gets the roster and the single
// line to edit, which is the difference between a guard that reports a
// fault and a guard that reports a fault somebody can fix.
template <class Site>
[[nodiscard]] consteval ::foundation::core::BuildMessage roster_join_diagnostic() {
    ::foundation::core::TextView const offenders = roster_declared_but_not_joined<Site>();
    if (offenders.size() == 0) return {};
    ::foundation::reflect::anchored_t<^^Site, ::foundation::reflect::ConstevalText> message{
        "fixy/collision/Report.h: the atom-population relation: declared in fixy::atom::detail and NOT joined into "
        "fixy::collision::all_atom_roster, so their atoms sit outside the population that every axis-coverage "
        "and collision-rule check reads: "};
    ::foundation::core::append_text(message, offenders);
    message.append(".  Join each at the all_atom_roster alias in include/fixy/Collision.h.  If one is representative "
                   "instantiations for a local self-test rather than a family population, rename it to end in "
                   "_atom_samples instead — that spelling says so, and sample_set_wrongly_joined() holds it to it.");
    return ::foundation::core::BuildMessage{::foundation::core::mint_static_text(message)};
}

template <class Site>
[[nodiscard]] consteval ::foundation::core::BuildMessage sample_set_diagnostic() {
    ::foundation::core::TextView const offenders = sample_set_wrongly_joined<Site>();
    if (offenders.size() == 0) return {};
    ::foundation::reflect::anchored_t<^^Site, ::foundation::reflect::ConstevalText> message{
        "fixy/collision/Report.h: the atom-population relation: these sample sets ARE joined into "
        "fixy::collision::all_atom_roster: "};
    ::foundation::core::append_text(message, offenders);
    message.append(".  A sample set is a set of INSTANTIATIONS of a parametric family, kept outside the population "
                   "because the family has no finite membership and no list can enumerate it; the instantiations are "
                   "placeholders chosen to instantiate a local self-test, not grades anybody writes.  A family whose "
                   "members are distinct grades is finite and belongs in the joined population instead, under a name "
                   "ending in _atom_roster.  Joining a sample set blurs the two categories, and a blurred boundary is "
                   "what would let a real family be renamed out of roster_declared_but_not_joined() rather than "
                   "joined into the population.  So: drop each from the all_atom_roster alias in "
                   "include/fixy/Collision.h, or, if its members really are distinct grades, rename it to end in "
                   "_atom_roster and leave it joined.");
    return ::foundation::core::BuildMessage{::foundation::core::mint_static_text(message)};
}

// ---------------------------------------------------------------------
// The rules that run are the rows of the rule table of
// fixy/collision/Codes.h.  The table names one row for each enumerator of
// RuleCode, and the check file of that header binds the corpus to the
// enumerators and the rows.  So no member walk here compares a third list.

}  // namespace collision

}  // namespace fixy
