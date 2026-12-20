// The lowering probe of the fused multiply-add of the base, of double and of
// float (foundation/core/Float.h).  The door computes with integers on a
// level with no FMA instruction, so no object of a level calls fma of libm
// (test/lowering/check_lowering.py).

#include <foundation/core/Float.h>

namespace lowering {

double fuse_doubles(double left, double right, double addend) noexcept;
float fuse_floats(float left, float right, float addend) noexcept;

}  // namespace lowering

double lowering::fuse_doubles(double left, double right, double addend) noexcept {
    return ::foundation::core::fp::fma(left, right, addend);
}

float lowering::fuse_floats(float left, float right, float addend) noexcept {
    return ::foundation::core::fp::fma(left, right, addend);
}
