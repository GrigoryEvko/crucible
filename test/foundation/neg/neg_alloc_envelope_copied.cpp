// An envelope is in one inbox or one outbox at a time, through its link.  A
// copy would put a second envelope with the same words in flight, and the
// owner would give each block back two times.  So an envelope does not copy.

#include <foundation/alloc/Envelope.h>

int main() {
    ::foundation::alloc::Envelope const envelope{};
    ::foundation::alloc::Envelope const copy = envelope;
    return copy.key.is_none() ? 0 : 1;
}
