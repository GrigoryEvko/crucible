// An arm of the rvalue match gives a reference of the type of a member of the
// payload.  The payload ends in the match, so a reference to its member would
// dangle.  The gate judges the object that a borrow names by its type, so it
// refuses each reference of the type of a part of the payload (BorrowsNoPart of
// foundation/core/Choice.h).  The rule view-escape refuses the return of a
// reference to the member itself in the arm, so the arms here give a reference
// to an inline variable, and the refusal is the refusal of the match alone.

#include <foundation/core/Choice.h>

#include <utility>

namespace into_payload {

struct Reading {
    int mark = 0;
    double length = 0.0;
};

inline double fallback_length = 0.0;

}  // namespace into_payload

int main() {
    ::foundation::core::Option<into_payload::Reading> held{::foundation::core::none};
    double const& kept = std::move(held).match(
        [](into_payload::Reading) noexcept -> double const& { return into_payload::fallback_length; },
        []() noexcept -> double const& { return into_payload::fallback_length; });
    return kept > 0.0 ? 1 : 0;
}
