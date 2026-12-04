// A limit names a resource from the catalog.  A byte that no decode
// checked, such as the unset marker 0xff, names no resource, and the
// clause of the mint refuses it.

#include <crucible/cntp/Backpressure.h>

int main() {
    namespace cntp = crucible::cntp;
    constexpr auto unset = static_cast<::foundation::effects::ResourceKind>(static_cast<unsigned char>(0xff));
    auto limit = cntp::mint_resource_limit<unset>(950000u);
    return limit.is_ok() ? 0 : 1;
}
