#pragma once

// The walk of the classes of a scope against a roster of the borrows that they
// hold (test/test_product_borrow_roster.cpp).
//
// The walk reads each class and each union of the scope, of each namespace in it
// and of each class in it, a private nested class too, and it asks HoldsNoBorrow
// of foundation/core/Choice.h.  A class that holds a borrow needs a row that
// names it, the set of the forms of its borrows and a reason.  The walk fails
// closed: a class whose definition the unit cannot see needs a row of the form
// unreadable.  A row that names no such class is a fault too.  A class of the
// inline namespace of the SIMD level has the name with no such namespace, so a row
// holds in each configuration.
//
// The walk is apart from the product headers, so a fixture can plant a class with
// no row and compile only the walk.
//
// The forms of a row:
//   link_in_region     A link, a run or a parcel of one arena brand, whose
//                      target is in the same arena or in the owner that holds
//                      the link.
//   store_key          A handle of one slot of a store that owns the slot.
//   paired_dependent   The dependent of a Paired of foundation/core/Paired.h,
//                      whose borrows name the storage of the owner of the pair.
//   static_texts       A text, a view or an address that names static storage.
//   stage_handle       A handle across stages, threads or objects.  The reason
//                      names the owner of its target.
//   frame_value        A scope, a token, a cursor or a proxy that one door
//                      makes for one body or one call.
//   call_value         An argument or a result of one call that borrows a
//                      buffer of its caller.
//   through_rows       A borrow that the class holds only through product
//                      classes with rows of their own.
//   open               A borrow with no permitted form yet.  The reason names
//                      the work that closes it by a text of its subject.
//   unreadable         A class that the walk cannot read.  The reason states
//                      where its definition is.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/diag/RowMismatch.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>

// The text of the name of the inline namespace of the SIMD level.
#define CRUCIBLE_ROSTER_TEXT_OF_(word) #word
#define CRUCIBLE_ROSTER_TEXT_OF(word) CRUCIBLE_ROSTER_TEXT_OF_(word)

namespace borrow_roster {

enum class BorrowForm : std::uint8_t {
    link_in_region,
    store_key,
    paired_dependent,
    static_texts,
    stage_handle,
    frame_value,
    call_value,
    through_rows,
    open,
    unreadable,
};

inline constexpr std::size_t kFormCount = 10;

// The set has 64 positions, so its word is a word of 64 bits, and a row of the
// roster holds no padding byte between its forms and its reason.  So a long
// roster passes PaddedListFits of foundation/core/Scalar.h.
using FormSet = ::fixy::BitSet<64, BorrowForm>;

inline constexpr ::fixy::FixedArray<BorrowForm, kFormCount> kForms{
    BorrowForm::link_in_region, BorrowForm::store_key,   BorrowForm::paired_dependent, BorrowForm::static_texts,
    BorrowForm::stage_handle,   BorrowForm::frame_value, BorrowForm::call_value,       BorrowForm::through_rows,
    BorrowForm::open,           BorrowForm::unreadable,
};

// The set of the forms of one row.  The order of the forms has no meaning, so
// two calls with the same forms in two orders give one set.
template <std::same_as<BorrowForm>... Forms>
[[nodiscard]] consteval FormSet forms_of(Forms... each) {
    FormSet set{};
    (set.set(each), ...);
    return set;
}

struct RosterRow {
    ::fixy::TextView name{};
    FormSet forms{};
    ::fixy::TextView reason{};
};

// The capacity of a qualified name of a class, and of the text of the faults.
inline constexpr std::size_t kNameCapacity = 256;
inline constexpr std::size_t kFaultCapacity = 4096;

// The most faults that the text of the faults spells.  The text counts the
// faults past it.
inline constexpr std::size_t kFaultsSpelled = 4;

using ClassName = ::fixy::FixedText<kNameCapacity>;
using FaultText = ::foundation::diag::row_mismatch_text<kFaultCapacity>;

// The verdict of the walk: the text of the faults, empty when the roster and
// the walk agree, and the counts of the walk.
struct RosterVerdict {
    FaultText faults{};
    std::size_t classes = 0;
    std::size_t holding = 0;
    std::size_t unreadable = 0;
};

[[nodiscard]] consteval std::meta::access_context everywhere() { return std::meta::access_context::unchecked(); }

// The characters of a text that a query of reflection gives, in static
// storage.
template <class Text>
[[nodiscard]] consteval ::fixy::TextView static_text_of(Text const& text) {
    return ::fixy::mint_static_text(std::define_static_string(text));
}

// True for the inline namespace of the SIMD level, whose name differs from one
// configuration to the next.
[[nodiscard]] consteval bool is_level_namespace(std::meta::info scope) {
    return std::meta::is_namespace(scope) && std::meta::has_identifier(scope)
        && static_text_of(std::meta::identifier_of(scope))
               == ::fixy::TextView{CRUCIBLE_ROSTER_TEXT_OF(CRUCIBLE_SIMD_TARGET)};
}

// True when a value of the type holds a borrow: HoldsNoBorrow is false.
[[nodiscard]] consteval bool holds_borrow(std::meta::info type) {
    return !std::meta::extract<bool>(std::meta::substitute(^^::foundation::core::HoldsNoBorrow, {type}));
}

consteval void append_text(ClassName& name, ::fixy::TextView text) {
    name.append(text).expect("the qualified name of a product class fits in kNameCapacity characters");
}

// Puts the name of the scope and of each scope around it, with no inline
// namespace of the SIMD level.  Complexity: linear in the depth of the scope.
consteval void append_scope(ClassName& name, std::meta::info scope) {
    if (scope == ^^::) return;
    append_scope(name, std::meta::parent_of(scope));
    if (is_level_namespace(scope)) return;
    if (name.size() != 0) append_text(name, "::");
    if (std::meta::has_identifier(scope)) {
        append_text(name, static_text_of(std::meta::identifier_of(scope)));
    } else {
        append_text(name, "(anonymous)");
    }
}

[[nodiscard]] consteval ClassName name_of(std::meta::info type) {
    ClassName name{};
    append_scope(name, type);
    return name;
}

// The text of the first base or member of the class that holds a borrow, for
// the fault of a class with no row.  A reference member is a borrow.  A class
// with no such part states a borrow mark of its own.  The read of the parts is
// the one read of foundation/reflect/TypeComponents.h: each base, and then
// each data member in its order.
[[nodiscard]] consteval ::fixy::TextView first_part_with_borrow(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (!part.was_reference && !holds_borrow(part.type)) continue;
        if (part.member == std::meta::info{}) return static_text_of(std::meta::display_string_of(part.type));
        return static_text_of(std::meta::display_string_of(part.member));
    }
    return "the class itself, which states a borrow mark";
}

// What the walk finds for one row.
enum class RowState : std::uint8_t {
    not_found,
    found,
};

// Whether this unit shows the definition of a class.
enum class ClassReach : std::uint8_t {
    complete,
    incomplete,
};

// The judge of one walk against the roster Roster: it reads each class one time,
// and it keeps the state of each row and the faults.  The faults call the roster
// kBorrowRoster, the name that each unit gives it.
template <auto const& Roster>
class RosterJudge {
    static constexpr std::size_t kRosterRows = Roster.size();

public:
    // Reads each class of the scope, and of each namespace and class in it.
    // The visitor gives false for each member, so find_member of
    // foundation/reflect/Members.h visits each member.  Complexity: linear in
    // the members of the scope, and one walk of the predicate for each
    // complete class.
    consteval void judge_scope(std::meta::info scope) {
        static_cast<void>(
            ::foundation::reflect::find_member(scope, everywhere(), [this](std::meta::info member) consteval {
                judge_member(member);
                return false;
            }));
    }

    // Adds a fault for each row that the walk did not find, and gives the
    // verdict.
    [[nodiscard]] consteval RosterVerdict finish() {
        for (::fixy::Index<kRosterRows> const index : Roster.indices()) {
            RosterRow const& row = Roster.at(index);
            if (row_states_.at(index) == RowState::found) continue;
            add_fault("the row of ", row.name,
                      " in kBorrowRoster names no class of the namespace crucible that holds a borrow or that the "
                      "walk cannot read, or an earlier row names the same class.  Remove the row, or write the name "
                      "of the class again");
        }
        if (faults_past_spelled_ != 0) {
            verdict_.faults.append("And more faults past the faults above.");
        }
        return verdict_;
    }

private:
    // Judges one member of a scope: a namespace, a class, or a member that is
    // neither.
    consteval void judge_member(std::meta::info member) {
        if (std::meta::is_namespace(member)) {
            if (!std::meta::is_namespace_alias(member)) judge_scope(member);
        } else if (std::meta::is_type(member) && !std::meta::is_type_alias(member)
                   && (std::meta::is_class_type(member) || std::meta::is_union_type(member))) {
            judge_class(member);
            if (std::meta::is_complete_type(member)) judge_scope(member);
        }
    }

    // Judges one class.  A complete class with no borrow needs no row.
    consteval void judge_class(std::meta::info type) {
        ++verdict_.classes;
        ClassReach const reach = std::meta::is_complete_type(type) ? ClassReach::complete : ClassReach::incomplete;
        if (reach == ClassReach::complete && !holds_borrow(type)) return;
        if (reach == ClassReach::complete) {
            ++verdict_.holding;
        } else {
            ++verdict_.unreadable;
        }
        ClassName const name = name_of(type);
        for (::fixy::Index<kRosterRows> const index : Roster.indices()) {
            RosterRow const& row = Roster.at(index);
            if (row.name != name.view()) continue;
            row_states_.set(index, RowState::found);
            judge_row(row, reach);
            return;
        }
        if (reach == ClassReach::complete) {
            ::fixy::TextView const part = first_part_with_borrow(type);
            add_fault("the product class ", name.view(), " holds a borrow in its part ", part,
                      " and has no row in kBorrowRoster.  Give the class a row with the form of each part that "
                      "holds a borrow, or give the part a type that holds no borrow");
        } else {
            add_fault("the product class ", name.view(),
                      " is not complete in this unit, so the walk cannot read it.  Give it a row of the form "
                      "unreadable that states where its definition is, or include the header that defines it");
        }
    }

    // Judges the row of one class that the walk found.
    consteval void judge_row(RosterRow const& row, ClassReach reach) {
        bool const states_unreadable = row.forms.test(BorrowForm::unreadable);
        if (row.forms.is_empty() || row.reason.size() == 0) {
            add_fault("the row of ", row.name, " in kBorrowRoster states no form or no reason");
        } else if (states_unreadable && row.forms.size() != 1) {
            add_fault("the row of ", row.name, " in kBorrowRoster states the form unreadable beside another form");
        } else if (reach == ClassReach::complete && states_unreadable) {
            add_fault("the row of ", row.name,
                      " in kBorrowRoster states the form unreadable, but the class is complete in this unit.  Give "
                      "the row the form of each part that holds a borrow");
        } else if (reach == ClassReach::incomplete && !states_unreadable) {
            add_fault("the product class ", row.name,
                      " is not complete in this unit, so the walk cannot read it.  Give its row the form "
                      "unreadable and the cause");
        }
    }

    // Puts one fault into the text of the faults.  Each part is a TextView or a
    // string literal.  The text spells at most kFaultsSpelled faults.
    template <class... Parts>
    consteval void add_fault(Parts const&... parts) {
        if (faults_spelled_ == kFaultsSpelled) {
            ++faults_past_spelled_;
            return;
        }
        ++faults_spelled_;
        (verdict_.faults.append(parts), ...);
        verdict_.faults.append(".  ");
    }

    ::fixy::FixedArray<RowState, kRosterRows> row_states_{};
    RosterVerdict verdict_{};
    std::size_t faults_spelled_ = 0;
    std::size_t faults_past_spelled_ = 0;
};

// The verdict of the walk of a scope against a roster.
template <auto const& Roster>
[[nodiscard]] consteval RosterVerdict judge_roster(std::meta::info scope) {
    RosterJudge<Roster> judge{};
    judge.judge_scope(scope);
    return judge.finish();
}

}  // namespace borrow_roster
