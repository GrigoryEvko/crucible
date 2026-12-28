// A class of the base states names_data_bytes{} (the erased object of
// foundation/core/Frame.h), and a public member function of it gives the
// object behind its pointer back as a typed object.  The statement is false:
// the pointer names an object.  The walk of an erased object trusts the
// statement only on a class with no public member function that can give an
// object back.  So a keyed holder refuses the class as its element.

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <type_traits>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[restore](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace foundation::core::data_bytes_probe {
// The argument gives the type of the pointer, so Restores<void> holds a
// pointer to void.
template <class Target>
class[[= ::foundation::core::names_data_bytes{}]] Restores final {
public:
    template <class Object>
    [[nodiscard]] Object& restore() const noexcept {
        return *static_cast<std::add_pointer_t<Object>>(address_);
    }

private:
    std::add_pointer_t<Target> address_{};
};
}  // namespace foundation::core::data_bytes_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace core = ::foundation::core;

namespace {

struct CellsBrand final {};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    using Cell = core::data_bytes_probe::Restores<void>;
    core::Keyed<core::HeapArray<Cell>, CellsBrand> const cells{
        core::mint_heap_array(alloc, core::HeapCount<Cell>::constant<4>(), Cell{})};
    return static_cast<int>(cells.size());
}
