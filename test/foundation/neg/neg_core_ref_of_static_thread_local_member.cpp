// A unit gives the door of a Ref of static storage a static member that each thread has for
// itself.  The member ends with its thread, and its address is no constant, so the call does
// not compile.

#include <foundation/core/Ref.h>

struct Counter final {
    static inline thread_local int own = 1;
};

int main() { return *foundation::core::ref_of_static<Counter::own>(); }
