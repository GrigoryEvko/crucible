// A thread that reads the word of the watcher before it parks its heap can read
// that a thread watches, while that watcher reads the seat and finds a heap in
// use.  Both then sleep, and the memory of the heap stays.  So the read takes the
// proof of the park.

#include <foundation/alloc/HeapSeat.h>

void watch_first(::foundation::alloc::WatcherWord& word, ::foundation::alloc::HeapSeat& seat) noexcept;

void watch_first(::foundation::alloc::WatcherWord& word, ::foundation::alloc::HeapSeat& seat) noexcept {
    static_cast<void>(word.try_watch(seat).is_some());
}

int main() { return 0; }
