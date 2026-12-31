// A unit gives the door of the objects of the process a static member that each thread has
// for itself.  The member ends with its thread, and the door reads its storage duration, so
// the call does not compile.

#include <foundation/core/Ref.h>

struct Counter final {
    static inline thread_local int own = 1;
};

int main() { return *foundation::core::ref_of_static<^^Counter::own>(); }
