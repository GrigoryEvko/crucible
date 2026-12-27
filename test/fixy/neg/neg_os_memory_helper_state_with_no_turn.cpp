// Only the thread with the turn of the memory helper changes the state of its
// thread.  Two threads that change it at one time could start two helpers, so a
// change with no proof of the turn does not compile.

#include <fixy/os/MemoryHelper.h>

int main() {
    ::fixy::pages::MemoryHelperThread thread{};
    thread.set_run(::fixy::pages::MemoryHelperRun::none);
    return 0;
}
