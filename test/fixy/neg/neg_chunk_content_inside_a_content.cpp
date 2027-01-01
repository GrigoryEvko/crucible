// Negative-compile test.  This file must fail to compile.
//
// The body of a content writes a second content.  The two would fill chunks of one order, so the reader
// would get the parts of the second one between those of the first one, with a wrong end (the end of a
// content of fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: no matching call of write_content, because the body is no ContentBody.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& /*loop*/, auto writer,
                                                                         auto reader) noexcept {
        static_cast<void>(writer.write_content(ctx, [&ctx, &writer](auto& sink) noexcept {
            static_cast<void>(sink.put(1));
            static_cast<void>(writer.write_content(ctx, [](auto& inner) noexcept { static_cast<void>(inner.put(2)); }));
        }));
        static_cast<void>(std::move(writer).close(ctx));
        static_cast<void>(std::move(reader).close(ctx));
    }));
    return 0;
}
