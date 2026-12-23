// A grade whose low end is above its high end admits no count of uses.  A
// value with such a grade would owe two uses and permit one.  The constructor
// refuses the interval, so no constant expression holds such a grade.

#include <foundation/algebra/lattices/QttSemiring.h>

namespace fl = ::foundation::algebra::lattices;

static_assert(fl::QttSemiring::leq(fl::QttGrade{2, 1}, fl::QttGrade::Omega));

int main() { return 0; }
