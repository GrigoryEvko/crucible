// The handshake of a federation sends the org id of each peer, and the org
// id reads the stable_number of the class that names the organization.  A
// class with no number would have no id that survives a rename, so the org id
// stops the build and names the class and the family.

#include <fixy/Federation.h>

namespace neg_federation_org_without_number_types {
struct Unnumbered {};
}  // namespace neg_federation_org_without_number_types

[[maybe_unused]] inline constexpr fixy::federation::OrgId read_id =
    fixy::federation::federation_org_id<neg_federation_org_without_number_types::Unnumbered>;

int main() { return 0; }
