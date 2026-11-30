// Negative-compile test.  This file must fail to compile.
//
// Class templates whose parameters name a type that the unit does not
// declare, as a parameter alone, as the first parameter before a value
// parameter, and as a parameter of a template template parameter.  GCC keeps
// an erroneous parameter in the parameter list of the template, with
// error_mark_node as its default argument, so each parameter after it has a
// default argument here.  The quarantine plugin reads that list at the end of
// each class (the proof routes, has_value_parameter of
// utils/tools/quarantine/expression.cpp).  The compile stops on the error of
// the compiler.  An internal compiler error of the plugin fails the fixture.

template <UndeclaredKind Value>
struct BrokenAlone {};

template <UndeclaredKind Value, int Count = 0, class Tail = int>
struct BrokenFirst {};

template <template <UndeclaredKind> class Inner>
struct BrokenInner {};

int main() { return 0; }
