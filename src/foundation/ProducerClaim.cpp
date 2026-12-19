// The doors of the record of a producer brand (the brand registry of
// foundation/effects/Ctx.h).  Each takes the key or the slot of a brand and
// no template, so each library holds one copy of them, and the one registry
// of the process is the inline variable of the header.  A record is written
// only through the element door of its FixedArray, so no door gives out the
// address of a record.

#include <foundation/effects/Ctx.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/ClaimRegistry.h>

#include <cstdint>

namespace foundation::effects::detail::producer_claim {

namespace {

// The slot of the brand of key in the claim registry, which the first claim
// of the brand claims and publishes.  A collision of two names, or more
// brands than brand_capacity, ends the process.  Complexity: linear in
// brand_capacity.
[[nodiscard]] BrandSlot slot_of_brand_key(::foundation::os::RegistryIds key) noexcept {
    return brand_registry.keys.index_of(key).match(
        [](BrandSlot slot) noexcept { return slot; },
        [key](::foundation::os::RegistryRefusal refusal) noexcept -> BrandSlot {
            if (refusal == ::foundation::os::RegistryRefusal::key_collision) {
                ::foundation::core::fatal("two producer brands have the stable type id {} and two names, so they "
                                          "cannot share a record of the registry of producer claims.  Rename one "
                                          "brand.",
                                          key.type_id);
            }
            ::foundation::core::fatal("the producer brand of the stable type id {} finds no free record: the process "
                                      "already has brand_capacity brands with a producer claim.  Raise brand_capacity "
                                      "of foundation/effects/Ctx.h.",
                                      key.type_id);
        });
}

}  // namespace

::foundation::core::Option<BrandSlot> enter_brand_record(::foundation::os::RegistryIds key,
                                                         ::foundation::core::ThreadIdentity thread_identity) noexcept {
    BrandSlot const slot = slot_of_brand_key(key);
    bool const is_holder = brand_registry.records.with_element(slot, [thread_identity](BrandRecord& record) noexcept {
        bool const is_entered =
            record.holder.load_acquire() == thread_identity
            || record.holder.cas_acq_rel(::foundation::core::ThreadIdentity::no_thread, thread_identity).is_ok();
        if (is_entered) static_cast<void>(record.claims.fetch_add_acq_rel(1));
        return is_entered;
    });
    if (!is_holder) return ::foundation::core::none;
    return ::foundation::core::Option<BrandSlot>::some(slot);
}

void leave_brand_record(BrandSlot slot) noexcept {
    brand_registry.records.with_element(slot, [](BrandRecord& record) noexcept {
        std::uint64_t const before = record.claims.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(before != 0);
        if (before == 1) record.holder.store_release(::foundation::core::ThreadIdentity::no_thread);
    });
}

::foundation::core::ThreadIdentity holder_of_brand(::foundation::os::RegistryIds key) noexcept {
    return brand_registry.keys.find(key).match(
        [](BrandSlot slot) noexcept { return brand_registry.records.at(slot).holder.load_acquire(); },
        []() noexcept { return ::foundation::core::ThreadIdentity::no_thread; });
}

}  // namespace foundation::effects::detail::producer_claim
