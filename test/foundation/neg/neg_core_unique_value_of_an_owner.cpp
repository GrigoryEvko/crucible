// A UniqueValue holds a value whose copy and end are those of its bytes.  A Box
// owns its object, so it has no copy, and its end frees the object.  A
// UniqueValue of a Box is refused.

#include <foundation/core/Ref.h>
#include <foundation/core/UniqueValue.h>

int main() {
    ::foundation::core::UniqueValue<::foundation::core::Box<int>> const held{};
    static_cast<void>(held);
    return 0;
}
