// A limit names a resource from the catalog.  The count of the catalog is
// one past its last kind, so a kind cast from the count names no
// resource, and the clause of the mint refuses it.

#include <crucible/cntp/Backpressure.h>

int main() {
    namespace cntp = crucible::cntp;
    namespace effects = ::foundation::effects;
    constexpr auto past_catalog = static_cast<effects::ResourceKind>(effects::resource_kind_count);
    auto limit = cntp::mint_resource_limit<past_catalog>(950000u);
    return limit.is_ok() ? 0 : 1;
}
