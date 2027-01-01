// Negative-compile test.  This file must fail to compile.
//
// The body of a read reads again.  The reader returns its chunk only after the body, so the inner read would
// take the same chunk, and the writer would get it back two times (the body of a read of
// fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: no matching call of try_read, because the body is no ChunkReadBody.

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
            static_cast<void>(reader.try_read(ctx, [&ctx, &reader](::fixy::View<int const> /*items*/) noexcept {
                static_cast<void>(reader.try_read(ctx, [](::fixy::View<int const> /*same*/) noexcept {}));
            }));
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
