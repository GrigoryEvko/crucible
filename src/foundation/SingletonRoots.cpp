// The slot of a singleton root in the registry of the singleton roots
// (foundation/permissions/Permission.h).  It takes the key of a tag and no
// template, so each library holds one copy of it, and the one registry of
// the process is the inline variable of the header.

#include <foundation/permissions/Permission.h>

#include <foundation/core/Fatal.h>
#include <foundation/os/ClaimRegistry.h>

namespace foundation::permissions::detail {

SingletonRootSlot singleton_slot_of_(::foundation::os::RegistryIds key) noexcept {
    return singleton_root_registry_.keys.index_of(key).match(
        [](SingletonRootSlot slot) noexcept { return slot; },
        [key](::foundation::os::RegistryRefusal refusal) noexcept -> SingletonRootSlot {
            if (refusal == ::foundation::os::RegistryRefusal::key_collision) {
                ::foundation::core::fatal("two permission tags have the stable type id {} and two names, so they "
                                          "cannot share a singleton root slot.  Rename one tag.",
                                          key.type_id);
            }
            ::foundation::core::fatal(
                "the singleton root of the permission tag of the stable type id {} finds no free slot: the process "
                "already has singleton_root_slot_count tags with a singleton root.  Raise singleton_root_slot_count "
                "of foundation/permissions/Permission.h.",
                key.type_id);
        });
}

}  // namespace foundation::permissions::detail
