// The class of an organization declares a number in the block of the roster
// of the federation (fixy/FederatedNumbers.h), where a type of the base has
// its number.  The class could then take the id of that type, so the org id
// refuses the number.

#include <fixy/Federation.h>

namespace neg_federation_org_number_in_the_roster_block_types {
struct[[= ::foundation::reflect::stable_number{::foundation::reflect::roster_block_base + 1}]] InTheBlock {};
}  // namespace neg_federation_org_number_in_the_roster_block_types

[[maybe_unused]] inline constexpr fixy::federation::OrgId read_id =
    fixy::federation::federation_org_id<neg_federation_org_number_in_the_roster_block_types::InTheBlock>;

int main() { return 0; }
