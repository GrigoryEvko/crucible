// Negative-compile test. This file must fail to compile.
//
// The holder has the shape of a Vigil: a replay context that keeps a Ref of a table
// of leases, and the table.  The table stands after the context here, so it ends
// first, and the end of the context reads it.  The Vigil declares the table first.
//
// Expected diagnostic: the store keeps a borrow of a member that ends first.

#include <crucible/HeldRegions.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

namespace {

// The part of a context that names its table and reads it at its end.
struct TableReader final {
    TableReader() noexcept = default;
    TableReader(TableReader const&) = delete("one reader names one table");
    TableReader& operator=(TableReader const&) = delete("one reader names one table");
    ~TableReader() { static_cast<void>(table.is_some()); }

    ::fixy::Option<::fixy::Ref<crucible::HeldRegions>> table{};
};

class LateTable final {
public:
    explicit LateTable(::foundation::effects::Alloc allocation) noexcept : held_{allocation} {
        reader_.table = ::fixy::some(::fixy::erase_brand(::fixy::to(held_)));
    }
    LateTable(LateTable const&) = delete("the reader names the table of this object");
    LateTable& operator=(LateTable const&) = delete("the reader names the table of this object");
    [[nodiscard]] bool is_bound() const noexcept { return reader_.table.is_some(); }

private:
    TableReader reader_{};
    crucible::HeldRegions held_;
};

[[maybe_unused]] bool use_late_table(::foundation::effects::Alloc allocation) noexcept {
    LateTable const late{allocation};
    return late.is_bound();
}

}  // namespace

int main() { return 0; }
