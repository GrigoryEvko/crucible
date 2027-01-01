// Negative-compile test.  This file must fail to compile.
//
// The body of the mint copies its writer.  Two writers would put two chunks into one cell, and the reader
// would lose one of them (the one writer of fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: the copy of the writer is deleted, with its reason.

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
        cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& /*loop*/, auto writer, auto reader) noexcept {
            auto second{writer};
            static_cast<void>(std::move(second).close(ctx));
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
