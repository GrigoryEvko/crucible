// A class outside the base states its template argument as the type of its
// code (runs_code_of of foundation/core/Owner.h), and its written assignment
// runs code of its own.  The walk of AssignRunsCode trusts the statement only on
// a class of the base, so it reads this class by its parts, and the written
// assignment is code.

#include <foundation/core/Owner.h>

template <class T>
struct StatesItsCode {
    using runs_code_of = T;
    int assignments = 0;
    StatesItsCode() noexcept = default;
    StatesItsCode(StatesItsCode&&) noexcept = default;
    StatesItsCode& operator=(StatesItsCode&& other) noexcept {
        assignments = other.assignments + 1;
        return *this;
    }
};

static_assert(!::foundation::core::AssignRunsCode<StatesItsCode<int>>,
              "a statement outside the base makes a written assignment no code");

int main() { return 0; }
