// The decay time of the purger of the host is a count of nanoseconds of its
// own type.  A raw integer names no unit, so a mint with one does not
// compile.

#include <fixy/Ctx.h>
#include <fixy/os/ChunkPurger.h>

#include <cstdint>

[[maybe_unused]] static void mint(::fixy::TestRunnerCtx const& ctx) {
    static_cast<void>(::fixy::pages::mint_host_chunk_purger(ctx, std::uint64_t{10000000000}));
}

int main() { return 0; }
