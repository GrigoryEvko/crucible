// Negative compile test.  This file must fail to compile.
//
// The owner of parked threads starts threads in its calls, so its mint takes only a context
// that owns Bg or Init, the authority to start threads.  The foreground context owns neither.
//
// Expected diagnostic: no candidate of mint_parked_threads, with a note on the gate of the
// context.

#include <fixy/os/ParkedThreads.h>
#include <foundation/effects/Ctx.h>

int main() {
    [[maybe_unused]] auto threads = ::fixy::thread::mint_parked_threads<2>(::foundation::effects::testing::foreground(),
                                                                           ::fixy::thread::ThreadOptions{});
    return 0;
}
