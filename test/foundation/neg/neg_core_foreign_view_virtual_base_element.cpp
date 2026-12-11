// A class with a virtual base holds a pointer to a virtual table that no
// member shows, also when it declares no virtual function.  A foreign ABI can
// write each bit pattern, so a View of such a class over foreign bytes would
// forge the address that finds the base.  mint_foreign_view refuses a run of
// such a class.

#include <foundation/core/Region.h>

#include <cstdint>

struct Header {
    std::uint64_t tag = 0;
};

struct Record : virtual Header {
    std::uint64_t word = 0;
};

int main() {
    auto const records =
        ::foundation::core::mint_foreign_view(static_cast<Record const*>(nullptr), ::foundation::core::ElementCount{0});
    return static_cast<int>(records.size());
}
