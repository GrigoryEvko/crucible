// A class of the base states a type that is not one of its template arguments
// as the type of its code (runs_code_of of foundation/core/Owner.h).  So the
// statement names no type that the class holds, and the walk of MoveRunsCode
// reads it as no statement: the class reads by its parts, and its written move
// is code.

#include <foundation/Quarantine.h>
#include <foundation/core/Owner.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[states-another-type](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::runs_code_probe {
template <class T>
struct StatesAnotherType {
    using runs_code_of = int;
    T held{};
    StatesAnotherType() noexcept = default;
    StatesAnotherType(StatesAnotherType&& other) noexcept : held{other.held} {}
};
}  // namespace foundation::core::runs_code_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

static_assert(!::foundation::core::MoveRunsCode<::foundation::core::runs_code_probe::StatesAnotherType<long>>,
              "a statement of a type that the class does not hold makes a written move no code");

int main() { return 0; }
