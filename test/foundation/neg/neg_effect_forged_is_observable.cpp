// is_observable says which atoms a ghost elision must keep.  It is a function
// at namespace scope that is not a template.  This file tries to make each
// atom not observable: it writes an explicit specialization of is_observable.
// A function that is not a template has no specialization, so the language
// refuses it.  So no unit hides an observable atom from the collision rules.

#include <foundation/effects/Effect.h>

template <>
consteval bool foundation::effects::is_observable(foundation::effects::Effect) noexcept {
    return false;
}

int main() { return 0; }
