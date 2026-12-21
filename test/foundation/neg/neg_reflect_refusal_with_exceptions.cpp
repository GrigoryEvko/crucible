// Negative-compile test. This file must fail to compile.
//
// A vessel unit compiles the headers of the base with exceptions and RTTI,
// because PyTorch raises through its API.  The test compiles this file with
// -fexceptions -frtti, as a vessel unit is compiled.  refuse_at_compile_time
// of foundation/reflect/Refusal.h gives the same message there as in a unit
// with no exceptions, so each header of the base has one form on both sides.
// The first assertion holds only with exceptions on.  If it fails, the file
// fails at a second line, and the test is red.

#include <foundation/reflect/Refusal.h>

#include <meta>

static_assert(__cpp_exceptions != 0 && __cpp_rtti != 0, "the test compiles this file with exceptions and RTTI");

struct NotANamespace {};

consteval bool takes_a_namespace(std::meta::info entity) {
    if (!std::meta::is_namespace(entity))
        ::foundation::reflect::refuse_at_compile_time(u8"the fixture takes a namespace", entity);
    return true;
}

static_assert(takes_a_namespace(^^NotANamespace));

int main() { return 0; }
