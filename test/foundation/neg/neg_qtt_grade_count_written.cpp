// A write to a count of a grade.  The counts are public, because a grade is a
// template argument.  A write after the check of the constructor could put the
// low end above the high end, so the counts are const.

#include <foundation/algebra/lattices/QttSemiring.h>

namespace fl = ::foundation::algebra::lattices;

int main() {
    fl::QttGrade grade = fl::QttGrade::One;
    grade.high = 0;
    return 0;
}
