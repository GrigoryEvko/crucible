// Negative-compile test.  This file must fail to compile.
//
// A start of a chunk takes the linear claim of the chunk, which only the
// claim index of the source gives.  A start by a raw index would build the
// record of a chunk that another thread claimed and started, so it does not
// compile.
//
// Expected diagnostic: no conversion from a ChunkIndex to a ClaimedChunk.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Ref.h>
#include <foundation/os/PageSource.h>

#include <cstddef>

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

int main() {
    alloc::WindowDiagnostic diagnostic{};
    alloc::ChunkSource source{
        alloc::reserve_window(os::ReserveCap{std::size_t{1} << 30}, core::to(diagnostic)).expect("a window of 1 GiB")};
    alloc::OwnedChunk const started = source.start_chunk(alloc::ChunkIndex{0}, alloc::owner_entry_of(alloc::HeapId{1}));
    return started.chunk() == alloc::ChunkIndex{0} ? 1 : 0;
}
