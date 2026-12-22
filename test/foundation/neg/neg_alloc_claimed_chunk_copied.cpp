// Negative-compile test.  This file must fail to compile.
//
// A claim of a chunk is for one start.  A copy of the claim would start the
// chunk two times and build its record again over a live record, so it does
// not compile.
//
// Expected diagnostic: the deleted copy constructor of ClaimedChunk.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Ref.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <utility>

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

int main() {
    alloc::WindowDiagnostic diagnostic{};
    alloc::ChunkSource source{
        alloc::reserve_window(os::ReserveCap{std::size_t{1} << 30}, core::to(diagnostic)).expect("a window of 1 GiB")};
    alloc::ClaimedChunk claim = source.claim_chunk().expect("a new window holds a chunk");
    alloc::ClaimedChunk second{claim};
    alloc::ChunkOwner const owner = alloc::owner_entry_of(alloc::HeapId{1});
    alloc::OwnedChunk const started = source.start_chunk(std::move(claim), owner);
    return started.chunk() == source.start_chunk(std::move(second), owner).chunk() ? 1 : 0;
}
