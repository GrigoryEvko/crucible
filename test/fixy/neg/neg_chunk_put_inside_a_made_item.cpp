// Negative-compile test.  This file must fail to compile.
//
// The body that makes an item for put_each puts an item itself.  The inner put would write the cell that
// waits for the result of the body, and the content would lose one of the two (the body of put_each of
// fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: no matching call of put_each, because the body is no SinkMake.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& /*loop*/, auto writer, auto reader) noexcept {
            static_cast<void>(writer.write_content(ctx, [](auto& sink) noexcept {
                static_cast<void>(sink.put_each(2, [&sink](std::size_t /*position*/) noexcept {
                    static_cast<void>(sink.put(1));
                    return 2;
                }));
            }));
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
