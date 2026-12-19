// Only the owner of a window table makes the proof of its one writer.  Code
// outside the owner would make a second writer of the table, so the proof
// of another owner does not compile there.

#include <foundation/alloc/Window.h>

namespace {

class TableOwner final {};

}  // namespace

int main() {
    ::foundation::alloc::WindowTableWriter<TableOwner> const writer{};
    static_cast<void>(writer);
    return 0;
}
