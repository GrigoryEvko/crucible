// Negative-compile test. This file must fail to compile.
//
// HS14 fixture 2 of 2 for foundation::permissions::mint_permission_after_loan.
//
// A loan of one tag says nothing about a region of another tag, so it
// cannot end the loan of that region.  The tags of the parked token and
// of the loan fail to unify.
//
// A different class from neg_loan_end_with_the_loan_of_another_region.cpp
// (fixture 1): there the tag is the same and the brands differ.
//
// Expected diagnostic: no matching function for
// mint_permission_after_loan, with two tags deduced for one parameter.

#include <foundation/permissions/Permission.h>
#include <foundation/permissions/ReadView.h>

#include <utility>

namespace neg_loan_end_with_the_loan_of_another_tag_types {

struct Region;
struct Other;

struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Region, Other>;
};

struct Region {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

struct Other {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

}  // namespace neg_loan_end_with_the_loan_of_another_tag_types

using namespace neg_loan_end_with_the_loan_of_another_tag_types;

int main() {
    namespace fp = ::foundation::permissions;
    // The two children of one split carry the brand of their parent, so only
    // the tags differ.  The end of the loan of one child with the loan of the
    // other child is the one error.
    auto [region, other] = fp::mint_permission_split<Region, Other>(fp::mint_permission_root<Whole>());
    auto [region_loan, region_lent] = fp::mint_read_loan(std::move(region));
    auto [other_loan, other_lent] = fp::mint_read_loan(std::move(other));
    auto token = fp::mint_permission_after_loan(std::move(region_lent), std::move(other_loan));
    (void)token;
    (void)region_loan;
    (void)other_lent;
    return 0;
}
