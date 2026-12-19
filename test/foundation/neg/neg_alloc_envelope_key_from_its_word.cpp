// The word of a key can set the kind bit and the unused bits, which no host
// post sets.  So the constructor from the word is private to envelope_key_of,
// and a key from a word of the caller does not compile.

#include <foundation/alloc/Envelope.h>

int main() {
    ::foundation::alloc::EnvelopeKey const key{::foundation::alloc::EnvelopeKeyWord{}};
    return key.is_none() ? 0 : 1;
}
