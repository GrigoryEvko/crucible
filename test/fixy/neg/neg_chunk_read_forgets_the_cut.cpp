// Negative-compile test.  This file must fail to compile.
//
// The match of a read has no arm for a content that its writer left in the middle.  The reader would take the
// parts of such a content for a whole one (the end of a content of fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: no matching call of match, because the arms do not take each answer.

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
            static_cast<void>(std::move(writer).close(ctx));
            reader.read_content(ctx, [](::fixy::View<int const> /*items*/) noexcept {})
                .match([](cc::ContentWhole) noexcept {}, [](cc::StreamEnded) noexcept {});
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
