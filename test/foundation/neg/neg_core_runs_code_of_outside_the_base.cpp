// A class outside the base states its template argument as the type of its
// code (runs_code_of of foundation/core/Owner.h), and its written move runs code
// of its own.  The walk of MoveRunsCode trusts the statement only on a class of
// the base, so it reads this class by its parts, and the written move is code.

#include <foundation/core/Owner.h>

template <class T>
struct StatesItsCode {
    using runs_code_of = T;
    int moves = 0;
    StatesItsCode() noexcept = default;
    StatesItsCode(StatesItsCode&& other) noexcept : moves{other.moves + 1} {}
};

static_assert(!::foundation::core::MoveRunsCode<StatesItsCode<int>>,
              "a statement outside the base makes a written move no code");

int main() { return 0; }
