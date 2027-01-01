// Negative-compile test.  This file must fail to compile.
//
// The body of the mint asks its loop for the ends one more time.  Two readers would each return one chunk,
// so the writer would fill a chunk that the other reader still reads.  Only the scope of the mint has the
// key of that door, so each end opens one time (the ends of fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: the constructor of the key of the scope is private.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& loop, auto writer, auto reader) noexcept {
            [[maybe_unused]] auto again = loop.rights_of_each_slot({});
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
