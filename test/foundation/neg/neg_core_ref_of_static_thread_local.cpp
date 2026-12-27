// A unit gives the door of a Ref of static storage an object of one thread.  The object
// ends with its thread, and a slot of another thread can keep the Ref.  The address of the
// object is no constant, so the call does not compile.

#include <foundation/core/Ref.h>

namespace {
thread_local int each_thread = 1;
}  // namespace

int main() { return *foundation::core::ref_of_static<each_thread>(); }
