// A thread-local cell of a type with no default constructor.  A cell of a
// thread starts as zero bytes, which must be the value T{} of its type, and this
// type has no such value, so the handle refuses it.

#include <foundation/ThreadLocalRef.h>

namespace thread_local_ref_default_fixture {
struct NeedsSeed {
    int value;
    constexpr explicit NeedsSeed(int seed) noexcept : value{seed} {}
};
struct CounterTag {};
}  // namespace thread_local_ref_default_fixture

int main() {
    using namespace thread_local_ref_default_fixture;
    [[maybe_unused]] const ::foundation::ThreadLocalRef<CounterTag, NeedsSeed> cell{};
    return 0;
}
