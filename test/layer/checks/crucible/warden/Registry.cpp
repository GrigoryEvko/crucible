// The compile-time checks of crucible/warden/Registry.h.

#include <crucible/warden/Registry.h>

#include <fixy/Ctx.h>

#include <type_traits>

namespace crucible::warden {

static_assert(sizeof(HotRegionRegistryHandle) == 1, "HotRegionRegistryHandle must be the 1-byte authorization token; "
                                                    "the underlying registry state lives in the Pinned singleton.");

static_assert(CtxFitsHotRegionRegistryMint<::fixy::ColdInitCtx>);
static_assert(!CtxFitsHotRegionRegistryMint<::fixy::BgDrainCtx>);
static_assert(!CtxFitsHotRegionRegistryMint<::fixy::HotFgCtx>);
static_assert(!std::is_default_constructible_v<HotRegionRegistryHandle>,
              "A handle built without the mint would carry an authorization nobody checked.");

// The registry is a static of the process with no end at exit.  A withdrawal
// from a destructor that runs after the end of main then finds a live table.
// ref_of_static refuses an object with an end, so its loan is the proof.
static_assert(std::is_same_v<decltype(::fixy::ref_of_static<^^HotRegionRegistry::instance>()),
                             ::fixy::Ref<HotRegionRegistry, ::fixy::StaticStorageBrand>>,
              "The table of the registry must end with no code, so the static of the registry has no end at exit.");
// The one constructor is private, so no code builds a second registry.
static_assert(!std::is_default_constructible_v<HotRegionRegistry> && !std::is_move_constructible_v<HotRegionRegistry>);
// The slot of the table is private, so a probe slot of the same shape stands
// in for it.
struct alignas(64) RegistryProbeSlot {
    ::fixy::pages::PageRangeSlot<RegionShape> cell{};
    ::fixy::FixedArray<std::uint8_t, 64 - sizeof(::fixy::pages::PageRangeSlot<RegionShape>)> const pad{};
};
static_assert(sizeof(RegistryProbeSlot) == 64, "each slot of the table sits on a cache line of its own");

// A registration starts its scan at the slot of its thread, so each thread
// slot names a slot of the table.
static_assert(::foundation::kMaxThreadSlots <= kHotRegionCapacity);

// A key is no proof of a registration that a caller can build: only the
// registry gives one.
static_assert(!std::is_default_constructible_v<HotRegionKey>);
static_assert(std::is_nothrow_copy_constructible_v<HotRegionKey>,
              "a key copies, and a copy of a withdrawn key changes nothing");

}  // namespace crucible::warden
