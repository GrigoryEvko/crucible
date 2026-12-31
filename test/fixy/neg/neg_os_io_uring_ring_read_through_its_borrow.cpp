// The borrow of a ring of io_uring holds the right ring_enter alone.  A read
// of the descriptor of a ring takes no entry of its queues and gives no
// bytes of a file, so the full read takes no borrow of a ring.  The fixture
// only compiles, so the function that gives the ring has no body.

#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace eff = foundation::effects;

namespace {
// Admits IO and Block: the row of each call of the file surface.
using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using Ring = fixy::io::IoUringRing<fixy::io::RingShape{.sq_entries = 8, .cq_entries = 16}>;
}  // namespace

Ring const& held_ring() noexcept;

int main() {
    IoBlockCtx ctx{eff::testing::test()};
    Ring const& ring = held_ring();
    auto bytes = foundation::core::mint_keyed(foundation::core::fixed_array_owner<std::byte, 4>);
    bytes.with_mut([&ctx, &ring](auto run) noexcept {
        [[maybe_unused]] auto read = fixy::fs::read_full(ctx, ring.ref(), std::move(run));
    });
    return 0;
}
