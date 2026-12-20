// The lowering probe of the float doors of the base, of double and of float
// (foundation/core/Float.h): the fused multiply-add and the square root.  The
// fused multiply-add computes with integers on a level with no FMA
// instruction, so no object of a level calls fma of libm.  The square root
// gives the canonical NaN for a value below zero before the builtin, so GCC
// drops the error path of errno, and no object calls sqrt of libm
// (test/lowering/check_lowering.py).

#include <foundation/core/Float.h>

namespace lowering {

double fuse_doubles(double left, double right, double addend) noexcept;
float fuse_floats(float left, float right, float addend) noexcept;
double root_of_double(double value) noexcept;
float root_of_float(float value) noexcept;

}  // namespace lowering

double lowering::fuse_doubles(double left, double right, double addend) noexcept {
    return ::foundation::core::fp::fma(left, right, addend);
}

float lowering::fuse_floats(float left, float right, float addend) noexcept {
    return ::foundation::core::fp::fma(left, right, addend);
}

double lowering::root_of_double(double value) noexcept { return ::foundation::core::fp::sqrt(value); }

float lowering::root_of_float(float value) noexcept { return ::foundation::core::fp::sqrt(value); }
