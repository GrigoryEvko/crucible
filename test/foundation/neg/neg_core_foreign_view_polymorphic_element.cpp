// A polymorphic class holds a pointer to its virtual table that no member
// shows.  A foreign ABI can write each bit pattern, so a View of such a class
// over foreign bytes would forge the address of the code that a call runs.
// mint_foreign_view refuses a run of such a class.

#include <foundation/core/Region.h>

#include <cstdint>

struct Record {
    virtual ~Record() = default;
    std::uint64_t word = 0;
};

int main() {
    auto const records =
        ::foundation::core::mint_foreign_view(static_cast<Record const*>(nullptr), ::foundation::core::ElementCount{0});
    return static_cast<int>(records.size());
}
