// A thread-local cell of a pointer to an object.  A cell lives until its
// thread ends, so no owner keeps the object of the pointer alive for that long.
// The handle refuses the value.

#include <foundation/ThreadLocalRef.h>

namespace thread_local_ref_pointer_fixture {
struct CellTag {};
}  // namespace thread_local_ref_pointer_fixture

int main() {
    using namespace thread_local_ref_pointer_fixture;
    [[maybe_unused]] const ::foundation::ThreadLocalRef<CellTag, int const*> cell{};
    return 0;
}
