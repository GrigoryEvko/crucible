// Negative compile test.  This file must fail to compile.
//
// Pins IsCacheableFunction concept
// rejection on data-pointer NTTPs.  This is the SUBTLE silent-
// failure case: `auto FnPtr = &some_global` looks superficially
// like a pointer NTTP and would be accepted by a naive
// `auto FnPtr` parameter, producing a cache slot keyed off a
// data address that has no callable identity.
//
// The concept requires `is_function_v<remove_pointer_t<decltype(FnPtr)>>`
// — `int*` strips to `int`, which is NOT a function type.
//
// [GCC-WRAPPER-TEXT] — requires-clause constraint failure on
// IsCacheableFunction<&data_global>.

#include <crucible/cipher/ComputationCache.h>

// The fixture defines the body that the header only declares, so the
// insert gets a real body and fails on its function argument alone.
namespace crucible::cipher {
struct CompiledBody {};
}  // namespace crucible::cipher

inline int data_global = 42;  // Plain data, not a function.

// The body has static storage, as an insert asks.
inline crucible::cipher::CompiledBody body_global{};

int main() {
    // &data_global is `int*` — IsCacheableFunction must reject:
    // is_function_v<int> is false.
    crucible::cipher::insert_computation_cache<&data_global>(::fixy::ref_of_static<^^body_global>());
    return 0;
}
