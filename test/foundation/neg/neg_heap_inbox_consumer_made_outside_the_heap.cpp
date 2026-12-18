// Only a HeapState holds the token of the consumer of its inbox, so a second
// consumer that builds a token of its own does not compile.

#include <foundation/alloc/HeapState.h>

int main() {
    ::foundation::alloc::HeapInboxConsumer const second{};
    static_cast<void>(second);
    return 0;
}
