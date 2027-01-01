// Negative-compile test.  This file must fail to compile.
//
// The loop of a shape states no facts as a part that holds contents, so nobody could add up the memory
// of its chunks (foundation/alloc/PlaceFacts.h).  The mint of the scope asks for the facts.
//
// Expected diagnostic: the deleted mint_chunk_loop says that the channel states no bound.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <foundation/Brand.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using Base = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;

// A loop that hides the facts of the loop inside.
template <::foundation::brand::IsBrand Brand>
struct SilentLoop : Base::channel<Brand> {
    using Base::channel<Brand>::ChunkLoop;
    static void place_facts() = delete("this loop states nothing");
};
struct Silent final {
    [[maybe_unused]] static constexpr cc::ChunkBytes chunk_bytes = Base::chunk_bytes;
    [[maybe_unused]] static constexpr cc::MostChunks most_chunks = Base::most_chunks;
    template <::foundation::brand::IsBrand Brand>
    using channel = SilentLoop<Brand>;
};

constexpr auto kBody = [](auto& /*loop*/, auto writer, auto reader) noexcept {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(std::move(writer).close(ctx));
    static_cast<void>(std::move(reader).close(ctx));
};

}  // namespace

int main() {
    // The same body opens the loop that states its facts, so only the facts refuse the second call.
    static_cast<void>(cc::mint_chunk_loop<Base>(cc::HostFacts{}, kBody));
    static_cast<void>(cc::mint_chunk_loop<Silent>(cc::HostFacts{}, kBody));
    return 0;
}
