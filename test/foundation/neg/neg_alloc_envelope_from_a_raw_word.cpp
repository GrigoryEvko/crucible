// An open slot and a spare list name an envelope by a link, and only the
// claim of the envelope table makes the Built of an envelope.  A Built from a
// raw word would name an envelope that the table never built, so the view of
// the table would give a Ref into bytes with no envelope.  It does not
// compile.

#include <foundation/alloc/Envelope.h>

#include <cstdint>

int main() {
    ::foundation::alloc::EnvelopeBuilt const forged{std::uint32_t{3}};
    return static_cast<int>(forged.index().raw());
}
