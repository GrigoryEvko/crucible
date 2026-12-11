// The labels of the versioned protocol declare their numbers, and its
// payload declares none.  The hello digest of a version reads the number of
// each payload and no name (fixy/session/VersionedSession.h), so the digest
// of the protocol stops the build, and the refusal names the payload and the
// family.

#include <fixy/session/VersionedSession.h>
#include <foundation/reflect/StableNumber.h>

namespace s = fixy::session;

namespace neg_sess_versioned_digest_of_an_unnumbered_payload_types {
struct[[= ::foundation::reflect::stable_number{1}]] Tick {};
struct Reading {
    int value = 0;
};
}  // namespace neg_sess_versioned_digest_of_an_unnumbered_payload_types

using namespace neg_sess_versioned_digest_of_an_unnumbered_payload_types;

using Proto = s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Send<s::Labelled<Tick, Reading>, s::End>>;

int main() {
    constexpr std::uint64_t digest = s::version_digest_v<Proto, 1>;
    return static_cast<int>(digest & 1U);
}
