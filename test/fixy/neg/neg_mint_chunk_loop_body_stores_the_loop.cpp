// Negative-compile test.  This file must fail to compile.
//
// The body of mint_chunk_loop captures an object of the caller that can keep a borrow.  The loop ends
// with the call, so a borrow that the body stores there would name a loop that no longer exists
// (the scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the stores of the body.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::FixedArray<int, 1> const items{1};
    ::fixy::View<int const> outside = items.view();
    cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx, &outside](auto& /*loop*/, auto writer, auto reader) noexcept {
        outside = ::fixy::View<int const>{};
        static_cast<void>(std::move(writer).close(ctx));
        static_cast<void>(std::move(reader).close(ctx));
    });
    return 0;
}
