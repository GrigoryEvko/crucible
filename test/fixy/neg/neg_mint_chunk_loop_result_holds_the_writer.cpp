// Negative-compile test.  This file must fail to compile.
//
// The body of mint_chunk_loop gives its writer back.  The loop ends with the call, so the writer would
// pass its next chunk into a loop that no longer exists (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the result of the body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    [[maybe_unused]] auto kept =
        cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& /*loop*/, auto writer, auto reader) noexcept {
            static_cast<void>(std::move(reader).close(ctx));
            return writer;
        });
    return 0;
}
