// The fact of an oracle is a bool.  A count is not a fact: a test of zero
// hides which compare the author meant.

#include <foundation/core/Oracle.h>

#include <cstdint>

int main() {
    std::uint32_t const count{1};
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, count);
    return 0;
}
