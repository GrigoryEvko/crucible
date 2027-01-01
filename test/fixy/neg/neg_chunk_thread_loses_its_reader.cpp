// Negative-compile test.  This file must fail to compile.
//
// The thread of the reader reads one chunk and returns with no close.  The writer would wait for a chunk
// that comes back as soon as each one is under way, and it would wait for ever (the end of a side of
// fixy/concurrent/ChunkLoop.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason names the proof.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::ChunksOf<int, cc::ChunkBytes{128}, cc::MostChunks{4}>;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    static_cast<void>(
        cc::mint_chunk_loop<Shape>(cc::HostFacts{}, [&ctx](auto& /*loop*/, auto writer, auto reader) noexcept {
            static_cast<void>(std::move(writer).close(ctx));
            ::fixy::FixedList<decltype(reader), 1> readers{};
            static_cast<void>(readers.append(std::move(reader)).expect("the list has room for one reader"));
            static_cast<void>(::fixy::thread::run_beside_rights(
                ctx, ::fixy::thread::ThreadOptions{}, std::move(readers),
                [](::fixy::thread::BesideIndex, auto own, auto const& own_ctx) noexcept {
                    static_cast<void>(own.try_read(own_ctx, [](::fixy::View<int const> /*items*/) noexcept {}));
                },
                []() noexcept {}));
        }));
    return 0;
}
