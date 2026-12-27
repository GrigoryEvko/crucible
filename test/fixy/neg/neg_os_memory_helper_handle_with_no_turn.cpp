// Only the thread with the turn of the memory helper reads the handles of its
// threads.  Two joins of one thread are an error of the C library with no report,
// so a read with no proof of the turn does not compile.

#include <fixy/os/MemoryHelper.h>

int main() {
    ::fixy::pages::MemoryHelperThread const thread{};
    return thread.present().is_none() ? 0 : 1;
}
