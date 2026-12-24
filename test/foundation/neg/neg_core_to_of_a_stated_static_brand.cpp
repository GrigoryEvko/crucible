// A class states the brand of static storage as its brand_type, and code builds a
// local object of it.  A Ref of that brand would tell that the object lives for the
// whole process, and the Ref would dangle after the call.  to() gives the object a
// fresh brand, and only ref_of_static gives the brand of static storage
// (carrier_brand_t of foundation/core/Ref.h).

#include <foundation/core/Ref.h>

namespace {
struct Table {
    using brand_type = ::foundation::core::StaticStorageBrand;
    int value = 0;
};
using StaticTable = ::foundation::core::Ref<Table const, ::foundation::core::StaticStorageBrand>;

[[nodiscard]] int read_table(StaticTable table) noexcept { return table->value; }
}  // namespace

int main() {
    Table const table{7};
    return read_table(::foundation::core::to(table));
}
