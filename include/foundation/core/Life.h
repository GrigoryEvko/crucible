#pragma once

// The order of the lives, and the row of lives.
//
//   Life<L>                   a brand that names the span from one start to one end
//   Outlives<Long, Short>     true when Long is open during the whole of Short
//   Lives<Each...>            a row of lives: what holds a row is valid while each
//                             life of the row is open
//   join_lives_t<A, B>        the row of what depends on A and on B
//
// Life
//     These brands are lives: the life of a call, the brand of static storage, which
//     is the life of the process, and a class with a mark that derives from life of
//     foundation/Brand.h, such as a tag of an arena and the brand of an epoch.  The
//     bare scope brand of a door that names no body is the life of its call too, and
//     no type shows what encloses it.  A brand that tells no span is no life:
//     DefaultBrand, the fresh brand of an object, and a brand that names a call only
//     in an argument, such as ScopedObjectBrand and BrandedElement.
//
//     A mark tells that a brand is a life, and never how long that life is.  So no
//     class states that it lives as long as the process, or that its brand names one
//     run.  The process is one class, a call is known by its form, and the tag of an
//     arena stays a tag with each other mark beside it.
//
// Place of a life in the order
//     Each life shows the lives that enclose it in its own definition, and two rules
//     read them (enclosing_row_v):
//       - A call encloses each life whose type arguments name it, such as a call
//         whose body holds a loan of the other call.  No value that names a call
//         leaves the door of that call (the check file of foundation/core/Frame.h
//         lists the places).  So the outer call is open when the inner life starts,
//         and it stays open until the inner life ends.
//       - A named tag encloses each life that states it as outlived_by (statement).
//     Two arenas can have one tag, so a name of a tag proves nothing about the arena
//     of a loan, and the first rule reads calls alone.  For the same reason a tag does
//     not enclose its epochs (EpochOf<Tag>).  The arena of an epoch lends no object
//     with the brand Tag, so a loan with that brand is of a different arena, which can
//     end first.
//
// Order
//     Outlives is true for the life of the process, for a life that encloses the other
//     one, and for one life whose brand names one run: a call, an epoch or the
//     process.  A named tag can name many arenas at one time, so it does not outlive
//     itself.  The order goes on through a call: a call in the middle is open, and so
//     is each call around it.  A call with a bare scope brand names no body, so it
//     shows no call around it, and the order ends there.  It does not go on through a
//     tag, because no arena of that tag must be alive.  With no proof the answer is
//     false, so a check that asks it refuses.  A class that is only declared is no
//     life, and a unit keeps that answer.  So a tag has its definition before its first
//     use.
//
// Statement
//     outlived_by<Other> on a tag is the one order that a person states: each arena
//     of Other outlives each arena of the tag.  Two statements in a chain prove
//     nothing about the two ends.  With no arena of the tag in the middle, both are
//     true, and the last arena can end before the first one.  So a tag states each tag
//     that a stated tag states, and the build stops at a tag that leaves one out
//     (check_statements_).  Two tags that state each other, and a tag that states
//     itself, stop the build too.  The check runs when a gate asks what encloses the
//     tag.  A statement about an epoch is no order.
//
// Row
//     A row outlives a row when each life of the first outlives some life of the
//     second: the second is open only while all of its lives are open, so one of
//     them is enough.  The empty row depends on nothing, so it is as long as the
//     process.  The join drops each life that outlives a different life of the row,
//     because the shorter one decides.  A brand that is no life stays in the row, and
//     the row then outlives nothing.  The lives of a join stand in the order of its
//     two parts, so two joins of the same parts can be two types.
//
// The class templates and the concepts are empty and run no code.

#include <foundation/Brand.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::core {

template <class... Each>
struct Lives final {};

namespace detail {

using LifeList = ::foundation::reflect::ConstevalList<std::meta::info>;

// The refusals of a statement (statement).  Only the check of such a tag instantiates
// one, and the error names the tags.  Each condition depends on Tag and is false for
// each class.
template <class Tag, class Stated, class Missing>
consteval bool refuse_missing_statement_() {
    static_assert(sizeof(Tag) == 0,
                  "outlived_by: this tag of an arena states a tag that states a third one, and it does not state the "
                  "third one itself.  The two statements prove no order of the first and the third arena, because no "
                  "arena of the tag in the middle must be alive.  When the owner of the arenas keeps that order, "
                  "state outlived_by of the third tag on the first one too (foundation/core/Life.h)");
    return true;
}

template <class Tag, class Stated>
consteval bool refuse_statement_cycle_() {
    static_assert(sizeof(Tag) == 0,
                  "outlived_by: these two tags of arenas state each other, or a tag states itself, so each arena "
                  "would outlive the other one.  One of the statements is wrong (foundation/core/Life.h)");
    return true;
}

template <class Tag, class Stated, class Missing>
inline constexpr bool refuses_missing_statement_v = refuse_missing_statement_<Tag, Stated, Missing>();

template <class Tag, class Stated>
inline constexpr bool refuses_statement_cycle_v = refuse_statement_cycle_<Tag, Stated>();

// True for a class with a mark of the family life.
template <class Brand>
inline constexpr bool is_marked_life_v =
    ::foundation::reflect::carries_annotation_from(^^Brand, ^^::foundation::brand::life);

// True for a life (life).
[[nodiscard]] consteval bool is_life_(std::meta::info type) {
    if (!std::meta::is_class_type(type)) return false;
    if (is_process_brand_(type) || is_call_brand_(type)) return true;
    if (!std::meta::is_complete_type(type)) return false;
    std::meta::info const arguments[] = {type};
    return std::meta::extract<bool>(std::meta::substitute(^^is_marked_life_v, arguments));
}

// True for a life other than the process whose brand names one run: a call or an epoch.
// A tag of an arena names many, also when it carries the mark of an epoch.
[[nodiscard]] consteval bool names_one_run_(std::meta::info life) {
    return !is_arena_tag_(life) && (is_call_brand_(life) || is_epoch_brand_(life));
}

consteval void push_once_(LifeList& list, std::meta::info life) {
    if (!list.contains(life)) list.push(life);
}

// The lives that the life states as outlived_by.  Only a named tag counts: an epoch
// ends before its arena, so a statement of it is no order.
[[nodiscard]] consteval LifeList read_stated_lives_(std::meta::info life) {
    LifeList stated;
    for (std::meta::info const annotation : ::foundation::reflect::read_annotations(life)) {
        std::meta::info const statement = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(annotation)));
        if (!std::meta::has_template_arguments(statement)) continue;
        if (std::meta::template_of(statement) != ^^::foundation::brand::outlived_by) continue;
        std::meta::info const other = std::meta::dealias(::foundation::reflect::template_argument_at(statement, 0));
        if (is_arena_tag_(other)) push_once_(stated, other);
    }
    return stated;
}

// Stops the build when the statements of the tag hold a cycle, or when they leave out a
// tag that a stated tag states (statement).  The error names the tags.  A tag that is
// left out then goes into the list, so no gate gives a second error for it.
// Complexity: the square of the count of the statements.
consteval void check_statements_(std::meta::info tag, LifeList& stated) {
    for (std::size_t index = 0; index < stated.size(); ++index) {
        std::meta::info const middle = stated[index];
        LifeList const onward = read_stated_lives_(middle);
        if (middle == tag || onward.contains(tag)) {
            std::meta::info const arguments[] = {tag, middle};
            static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^refuses_statement_cycle_v, arguments)));
            return;
        }
        for (std::meta::info const last : onward) {
            if (stated.contains(last)) continue;
            std::meta::info const arguments[] = {tag, middle, last};
            static_cast<void>(
                std::meta::extract<bool>(std::meta::substitute(^^refuses_missing_statement_v, arguments)));
            stated.push(last);
        }
    }
}

// The walk "which calls does the type name".  It puts the brand of each call that it
// meets into the list, and it goes on to the end, so it gives no hit.  It asks for
// lives, and HoldsScopeBrand of foundation/core/ScopeMint.h asks for a value, so the
// two questions are two types on one step (list_cores_ of that header).  The walk ends
// at the life of a call: the calls that this life names enclose it, and its own row
// holds them.
struct NamesCalls {
    LifeList& calls;

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = scope_brand_core_(node.type);
        if (!is_class_or_union_(type)) return false;
        if (is_call_brand_(type)) {
            push_once_(calls, type);
        } else {
            list_cores_(walk, type, node.region);
        }
        return false;
    }
};

// Puts the calls into the list that a type argument of a life names, such as the
// body of a call.
consteval void list_named_calls_(LifeList& enclosing, std::meta::info argument) {
    WalkNode const root{::foundation::reflect::bare_type(argument), std::meta::info{}, WalkRegion::first, false};
    static_cast<void>(::foundation::core::detail::run_walk_from_(NamesCalls{enclosing}, root));
}

// The row of the lives that enclose a life directly (the place of a life in the
// order).  After the check, the statements of a tag name each tag that a chain reaches,
// so the check of each stated tag finds each cycle.
template <class Enclosed>
[[nodiscard]] consteval std::meta::info read_enclosing_row_() {
    LifeList enclosing = read_stated_lives_(^^Enclosed);
    check_statements_(^^Enclosed, enclosing);
    for (std::meta::info const stated : enclosing) {
        LifeList onward = read_stated_lives_(stated);
        check_statements_(stated, onward);
    }
    if (std::meta::has_template_arguments(^^Enclosed)) {
        // The first argument of the life of a call names that call itself.
        bool is_own_name = ::foundation::reflect::is_call_life(^^Enclosed);
        for (std::meta::info const argument : ::foundation::reflect::read_template_arguments(^^Enclosed)) {
            if (std::meta::is_type(argument) && !is_own_name) list_named_calls_(enclosing, argument);
            is_own_name = false;
        }
    }
    return std::meta::substitute(^^Lives, enclosing);
}

// The kept row of one life, so a unit reads the bodies of a call one time.
template <class Enclosed>
inline constexpr std::meta::info enclosing_row_v = read_enclosing_row_<Enclosed>();

// Puts the lives of a row, or the one brand that is no row, into the list.
consteval void list_row_(LifeList& list, std::meta::info row) {
    std::meta::info const bare = std::meta::dealias(row);
    if (!std::meta::has_template_arguments(bare) || std::meta::template_of(bare) != ^^Lives) {
        push_once_(list, bare);
        return;
    }
    for (std::meta::info const life : ::foundation::reflect::read_template_arguments(bare)) {
        push_once_(list, std::meta::dealias(life));
    }
}

// True when the life outer encloses the life inner, directly or through calls (order).
// Complexity: the calls that enclose inner, times their count.
[[nodiscard]] consteval bool encloses_(std::meta::info outer, std::meta::info inner) {
    LifeList reached;
    reached.push(inner);
    for (std::size_t next = 0; next < reached.size(); ++next) {
        std::meta::info const arguments[] = {reached[next]};
        std::meta::info const row =
            std::meta::extract<std::meta::info>(std::meta::substitute(^^enclosing_row_v, arguments));
        for (std::meta::info const enclosing : ::foundation::reflect::read_template_arguments(row)) {
            std::meta::info const life = std::meta::dealias(enclosing);
            if (life == outer) return true;
            if (is_call_brand_(life)) push_once_(reached, life);
        }
    }
    return false;
}

// The order of two lives.  A brand that is no life outlives nothing, and only the
// life of the process outlives it.
[[nodiscard]] consteval bool read_order_(std::meta::info longer, std::meta::info shorter) {
    if (is_process_brand_(longer)) return true;
    if (longer == shorter) return names_one_run_(longer);
    return is_life_(longer) && is_life_(shorter) && encloses_(longer, shorter);
}

// The kept order of one pair, so a unit reads the enclosing lives of a pair one time.
template <class Longer, class Shorter>
inline constexpr bool life_outlives_v = read_order_(^^Longer, ^^Shorter);

[[nodiscard]] consteval bool life_outlives_(std::meta::info longer, std::meta::info shorter) {
    std::meta::info const arguments[] = {longer, shorter};
    return std::meta::extract<bool>(std::meta::substitute(^^life_outlives_v, arguments));
}

// The order of two rows (row).  A brand stands for the row that holds it alone.  Only
// the process outlives the empty row.
[[nodiscard]] consteval bool outlives_(std::meta::info longer, std::meta::info shorter) {
    LifeList longs;
    LifeList shorts;
    list_row_(longs, longer);
    list_row_(shorts, shorter);
    for (std::meta::info const life : longs) {
        bool is_proven = shorts.is_empty() && is_process_brand_(life);
        for (std::size_t index = 0; index < shorts.size() && !is_proven; ++index) {
            is_proven = life_outlives_(life, shorts[index]);
        }
        if (!is_proven) return false;
    }
    return true;
}

// The row of the lives of two rows, without the process and without each life that
// outlives a different one of them.  Of two different lives at most one outlives the
// other, so the row keeps one life of each chain.
[[nodiscard]] consteval std::meta::info join_lives_(std::meta::info left, std::meta::info right) {
    LifeList all;
    list_row_(all, left);
    list_row_(all, right);
    LifeList kept;
    for (std::meta::info const life : all) {
        bool is_shortest = !is_process_brand_(life);
        for (std::size_t index = 0; index < all.size() && is_shortest; ++index) {
            is_shortest = all[index] == life || !life_outlives_(life, all[index]);
        }
        if (is_shortest) kept.push(life);
    }
    return std::meta::substitute(^^Lives, kept);
}

// The concept reads this variable, so a refusal prints the two rows by name.
template <class Long, class Short>
inline constexpr bool outlives_v = outlives_(^^Long, ^^Short);

}  // namespace detail

// A brand that names the span from one start to one end (life).
template <class Brand>
concept Life = detail::is_life_(^^Brand);

// True when Long is open during the whole of Short (order, row).
template <class Long, class Short>
concept Outlives = detail::outlives_v<Long, Short>;

// The row of what depends on both rows (row).
template <class Left, class Right>
using join_lives_t = [:detail::join_lives_(^^Left, ^^Right):];

}  // namespace foundation::core
