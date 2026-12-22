// mint_thread_block refuses the context of a background thread, which does not
// own Test.  Nobody joins the thread of a block, so product code starts its
// threads through the thread door.

#include <fixy/Ctx.h>
#include <fixy/os/ThreadBlock.h>

namespace {

[[maybe_unused]] void attempt(fixy::BgLoadCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::thread::mint_thread_block(ctx);
}

}  // namespace

int main() { return 0; }
