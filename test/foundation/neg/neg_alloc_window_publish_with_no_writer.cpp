// A publisher of the window table takes the proof of the one writer of the
// table.  A plain reference to the table proves nothing about other
// writers, so a publish with no proof does not compile.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Window.h>

int main() {
    ::foundation::alloc::WindowTable table{};
    ::foundation::alloc::publish_host_window(::foundation::alloc::WindowRecord{}, table);
    return table.host().is_empty() ? 0 : 1;
}
