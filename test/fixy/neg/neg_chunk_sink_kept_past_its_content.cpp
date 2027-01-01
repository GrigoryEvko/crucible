// Negative-compile test.  This file must fail to compile.
//
// The body of a content captures by reference a slot for a Ref to a sink, which the caller can read later.
// After the body the reader has the last chunk, so a later put would write items that the reader reads (no
// chunk in the hand of a caller of fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: no matching call of write_content, because the body is no ContentBody.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {
struct SinkBrand final {};
}  // namespace

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    using Ctx = ::fixy::BgLoadCtx;
    Ctx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(cc::mint_chunk_loop<Shape>(
        cc::HostFacts{}, [&ctx]<class Loop>(Loop& /*loop*/, auto writer, auto reader) noexcept {
            using Sink = cc::ContentSink<Loop, cc::DefaultSpin, Ctx>;
            ::fixy::Option<::fixy::Ref<Sink, SinkBrand>> kept{};
            static_cast<void>(writer.write_content(
                ctx, [&kept](auto& sink) noexcept { static_cast<void>(kept.is_none() && sink.put(1)); }));
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    return 0;
}
