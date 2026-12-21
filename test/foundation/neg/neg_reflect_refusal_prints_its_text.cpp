// Negative-compile test. This file must fail to compile.
//
// refuse_at_compile_time of foundation/reflect/Refusal.h ends a constant
// evaluation, and the compiler prints its text as an error and the name of the
// culprit as a note.  A check that refuses a class in place of a namespace
// stops the build, and the two lines name the text and the class.

#include <foundation/reflect/Refusal.h>

#include <meta>

struct NotANamespace {};

consteval bool takes_a_namespace(std::meta::info entity) {
    if (!std::meta::is_namespace(entity))
        ::foundation::reflect::refuse_at_compile_time(u8"the fixture takes a namespace", entity);
    return true;
}

static_assert(takes_a_namespace(^^NotANamespace));

int main() { return 0; }
