// A call of the one class that reaches the raw doors.  Its members are private: a take
// asks for the token of a place, and a give takes the state of an owner.

#include <foundation/core/Storage.h>

int main() {
    using Door = ::foundation::core::detail::StorageDoor;
    return Door::take_by_call_(::foundation::alloc::Layout::of<long>()) == nullptr ? 1 : 0;
}
