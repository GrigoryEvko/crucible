// A holder of the base lends its object to ref_of_static with a key, and the key proves
// that the holder has static storage.  The class below is no holder of the base.  Its
// member would give the key on to an Immortal in its own frame, and the Ref would have
// the brand of static storage and dangle after the call.  ref_of_static reads the member
// only on a class of the base, so here it gives the Ref of the object itself, which does
// not convert.

#include <foundation/core/Immortal.h>
#include <foundation/core/Ref.h>

namespace fc = ::foundation::core;

namespace {

struct OwnHolder final {
    template <class Key>
    [[nodiscard]] fc::Ref<int, fc::StaticStorageBrand> lend_static(Key const& key) noexcept {
        fc::Immortal<int> local{};
        static_cast<void>(local.fill(7));
        return local.lend_static(key);
    }
};

constinit OwnHolder holder{};

}  // namespace

int main() {
    fc::Ref<int, fc::StaticStorageBrand> const number = fc::ref_of_static<^^holder>();
    return *number;
}
