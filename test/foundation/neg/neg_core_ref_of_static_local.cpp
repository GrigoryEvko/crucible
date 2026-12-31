// A unit gives the door of the objects of the process a local object.  The Ref would
// carry the brand of static storage and dangle at the end of the function.  The door
// reads from the reflection that the object belongs to a function, so the call does not
// compile.

#include <foundation/core/Ref.h>

int main() {
    int local = 1;
    static_cast<void>(local);
    return *foundation::core::ref_of_static<^^local>();
}
