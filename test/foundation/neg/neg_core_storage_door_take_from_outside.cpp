// A call of the one class that reaches the raw doors.  Its members are private: a take
// asks for the token of a place, and a give takes the state of an owner.

#include <foundation/core/Storage.h>

int main() {
    void* const storage =
        ::foundation::core::detail::StorageDoor::take_by_call_(::foundation::alloc::Layout::of<long>());
    return storage == nullptr ? 1 : 0;
}
