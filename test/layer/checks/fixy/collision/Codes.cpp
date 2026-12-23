// The compile-time checks of fixy/collision/Codes.h.

#include <fixy/collision/Codes.h>

#include <foundation/core/Text.h>

namespace fixy {

namespace collision {

// ---------------------------------------------------------------------
// The corpus pins.
//
// Each compares two things that were written separately.  None computes
// one side from the other.

// Fifty-four codes of the specification, plus three that this file adds.
//
// The count is stated against the specification, an external list, so a
// code dropped from this list stops being reported as absent — the
// failure this list exists to prevent.
//
// B002 is one addition, and it is an addition rather than a rereading of
// a code of the specification.  Axis::Observability carries two
// theorems: B001's back-pressure trap, and the containment of the
// observability row in the effect row.  Reusing B001 for the second
// would discard a theorem that has its own remedy, and the codes are
// stable API precisely so that cannot happen quietly.
//
// R004 and W003 are two more.  R004 refuses a continuation that captures a
// live session handle in a frame that is not linear, and W003 refuses a
// hot binding that holds one and states no wait.  A001 and W004 hold a
// fine grade of the payload to the row.
static_assert(rule_corpus_size == 59,
              "fixy/collision/Codes.h: the rule corpus must account for the 54 codes of the specification, plus "
              "B002, R004, W003, A001 and W004, which this file adds.  A code dropped from this list stops being "
              "reported as absent.");

namespace detail {

// The message of a pin: the lead, then the codes that the pin found.
[[nodiscard]] consteval ::foundation::core::BuildMessage named_(::foundation::core::TextView lead,
                                                                ::foundation::reflect::ConstevalText const& codes) {
    ::foundation::reflect::ConstevalText message;
    ::foundation::core::append_text(message, lead);
    message.append(codes);
    return ::foundation::core::BuildMessage{::foundation::core::mint_static_text(message)};
}

[[nodiscard]] consteval ::foundation::core::BuildMessage named_(::foundation::core::TextView lead,
                                                                ::foundation::core::TextView code) {
    ::foundation::reflect::ConstevalText codes;
    ::foundation::core::append_text(codes, code);
    return named_(lead, codes);
}

}  // namespace detail

static_assert(detail::code_the_enum_disagrees_about_().size() == 0,
              detail::named_("fixy/collision/Codes.h: the rule corpus and the RuleCode enum disagree about rule ",
                             detail::code_the_enum_disagrees_about_()));

static_assert(detail::code_the_corpus_never_listed_().size() == 0,
              detail::named_("fixy/collision/Codes.h: this RuleCode enumerator is in no rule_corpus entry: ",
                             detail::code_the_corpus_never_listed_()));

static_assert(
    detail::absent_rows_not_listed_().is_empty(),
    detail::named_("fixy/collision/Codes.h: the corpus marks these rules Absent and absent_rule_codes does not name "
                   "them.  The Absent set only shrinks: a rule leaves it by being written or by a recorded reason, "
                   "and never joins it.  Write the rule, or keep the row it had: ",
                   detail::absent_rows_not_listed_()));

static_assert(
    detail::listed_codes_not_absent_().is_empty(),
    detail::named_("fixy/collision/Codes.h: absent_rule_codes names these codes and the corpus does not mark them "
                   "Absent.  A code whose row left the Absent set leaves this list in the same edit: ",
                   detail::listed_codes_not_absent_()));

static_assert(detail::absent_code_listed_twice_().size() == 0,
              detail::named_("fixy/collision/Codes.h: absent_rule_codes names this code twice: ",
                             detail::absent_code_listed_twice_()));

// pending_rules and the corpus are two hand-written lists of the same
// set.  Comparing them catches an edit to one and not the other.
static_assert(pending_rule_count == detail::corpus_count_(Disposition::Pending),
              "fixy/collision/Codes.h: pending_rules and the corpus disagree about how many rules are waiting on "
              "an atomless axis.");

// The rule table has one row for each enumerator of RuleCode, in the order
// of the enumerators.  The verdict of a binding holds one bit for each row,
// in a word of 64 bits.  The code of each row is the identifier of its
// enumerator, and its theorem starts with the code, so a refusal and the
// fixture that greps it name one rule.  The answer is the position of the
// first enumerator whose row disagrees, or the count of the enumerators
// when each row agrees.  So the one pin also holds rule_count to the count
// of the enumerators.  Complexity: the length of the codes.
namespace detail {

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"

[[nodiscard]] consteval std::size_t first_row_that_disagrees_with_its_code_() {
    std::size_t place = 0;
    template for (constexpr auto enumerator : std::define_static_array(std::meta::enumerators_of(^^RuleCode))) {
        constexpr RuleCode enumerated = std::meta::extract<RuleCode>(enumerator);
        const rule_row row = rule_row_of(enumerated, rule_premises{});
        bool agrees = std::to_underlying(enumerated) == place;
        std::size_t index = 0;
        for (const char letter : ::foundation::core::enum_name_text(enumerated)) {
            agrees = agrees && row.code[index] == letter && row.theorem[index] == letter;
            ++index;
        }
        agrees = agrees && row.code[index] == '\0';
        if (!agrees) return place;
        ++place;
    }
    return place;
}

#pragma GCC diagnostic pop

}  // namespace detail

static_assert(rule_count <= 64,
              "fixy/collision/Codes.h: the verdict of a binding holds one bit for each rule in a word of 64 bits.");
static_assert(detail::first_row_that_disagrees_with_its_code_() == rule_count,
              "fixy/collision/Codes.h: the row at this position of rule_row_of is out of the order of RuleCode, or "
              "its code or the start of its theorem is not the code, or rule_count is not the count of the "
              "enumerators of RuleCode.");

// Each Live entry of the corpus has a row in the table.  The pins above bind
// each Live code to an enumerator, and each enumerator has one row.
static_assert(detail::corpus_count_(Disposition::Live) == rule_count,
              "fixy/collision/Codes.h: the corpus records a different number of Live rules than the rule table "
              "has rows.");

// There is deliberately no pin on pending_axis_count here.  It would be
// derived from the array it counts, and the biconditional of
// every_pending_axis_is_still_empty() in fixy/Collision.h already
// fixes the SET by name against the atom catalog: an axis dropped from
// pending_axes while still atomless fails it, and an axis added while it
// has an atom fails it too.  The count could therefore never fail on its
// own, and a pin that cannot fail reads as a second check.

}  // namespace collision

}  // namespace fixy
