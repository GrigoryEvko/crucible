#pragma once

// The memory regions a production node should keep resident. A
// component names its own backing memory when it is constructed and
// withdraws it when it is destroyed, through the free functions below,
// so no component needs to know anything else about this layer.  A
// component gives its memory as a page range, and storage_of of
// fixy/os/Pages.h gives that range for an object or a run of elements.  A
// page range holds no borrow (the page range of fixy/os/Pages.h), so a
// region and a copy of a region hold none either.
//
// The registry decides nothing. It records regions, and applying a
// policy is what locks, advises or faults them in, if the policy says so.
//
// Table
//   The registry holds a table of kHotRegionCapacity slots of a page range
//   (PageRangeSlot of fixy/os/Pages.h), each on a cache line of its own.  A
//   registration fills the first free slot, and gives the key of the slot:
//   its index and the live generation of the fill.  The owner keeps the key
//   and withdraws the region by it in O(1).  An owner whose layout has no
//   room for a key withdraws by its range, with a walk of the slots
//   (unregister_region_at).  The end of a region starts the
//   next generation of its slot, so the key of a withdrawn region matches no
//   slot, and its withdrawal changes nothing.  Two registrations of one
//   range fill two slots, and each withdrawal drops only its own.  A full
//   table refuses a registration with RegionRefusal::registry_full and
//   counts the refusal.  The owner then goes on with no region, so no policy
//   locks or faults in its memory.
//
// No lock
//   A registration and a withdrawal write only their own slot, with one
//   compare-and-swap each, and a walk of the regions only loads.  So no
//   registration, withdrawal or walk waits for another one, and a walk gives
//   each region with the length of its own registration.  A walk holds no
//   slot while its body runs, so a body can issue system calls, and it can
//   register and withdraw regions.
//
// Registration belongs to construction and teardown rather than to a hot
// path, and it is safe from any thread.

#include <fixy/Core.h>
#include <fixy/os/Pages.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Generation.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible::warden {

// The huge page size on both supported architectures. From Linux 5.8
// the huge-page advice call demands this alignment, where an earlier
// kernel rounded to it without saying so.
inline constexpr size_t kHugePageBytes = 2 * 1024 * 1024;

// The count n rounded up to whole huge pages, or no value when the rounded
// count does not fit in size_t.
[[nodiscard]] constexpr ::fixy::Option<size_t> round_up_huge(size_t n) noexcept {
    return ::fixy::align_up(n, kHugePageBytes);
}

// The shape of the memory of a region over its life.  A stable region is a
// large mapping that rarely changes shape, and a policy can give it huge
// pages.  A resized region is a buffer that is resized often, where a
// collapse into huge pages would stall the resize.
enum class RegionShape : std::uint8_t {
    resized,
    stable,
};

// pad holds the seven bytes after the shape, so a region has no padding
// byte.  With -ftrivial-auto-var-init=zero GCC writes zero to each padding
// hole of each copy of a region, one store for each hole.
// test/test_warden_policy.cpp makes sure that the region has no padding byte.
struct HotRegion {
    // The pages of the region: the memory of the component that registered
    // it, until the component withdraws the region.
    ::fixy::pages::PageRange range{};
    RegionShape shape = RegionShape::resized;
    ::fixy::FixedArray<std::uint8_t, 7> pad{};
};

// The refusal of a registration.
enum class RegionRefusal : std::uint8_t {
    // The range holds no byte, so the registry records nothing.
    empty_range,
    // Each slot of the table holds a region.
    registry_full,
};

// The count of the slots of the table: the regions that the registry holds at
// one time.  The owner approved 4096 as the value of the configuration.
inline constexpr size_t kHotRegionCapacity = 4096;

class HotRegionRegistry;

// The key of one registration: the index of its slot and the live generation
// of its fill (table).  Only a registration gives a key.  A key copies, and
// the withdrawal of a copy of a withdrawn key changes nothing.
class HotRegionKey final {
public:
    [[nodiscard]] ::fixy::Index<kHotRegionCapacity> slot() const noexcept { return slot_; }

private:
    friend class HotRegionRegistry;

    HotRegionKey(::fixy::Index<kHotRegionCapacity> slot,
                 ::foundation::core::LiveGeneration<std::uint32_t> generation) noexcept
        : slot_{slot}, generation_{generation} {}

    ::fixy::Index<kHotRegionCapacity> slot_;
    ::foundation::core::LiveGeneration<std::uint32_t> generation_;
};

class HotRegionRegistry {
public:
    static constexpr size_t capacity = kHotRegionCapacity;

    // One registry for the process.  The two vessel libraries both reach it.
    // The constructor is private, so no other object of the class exists.
    CRUCIBLE_PROCESS_WIDE static HotRegionRegistry instance;

    // Records the region in the first free slot from the slot of the calling
    // thread on (foundation/ThreadSlot.h), and gives its key.  So threads that
    // register at the same time fill slots of their own, and read no line that
    // another one writes.  The scan goes on from the first slot of the table
    // past its end.  An empty range gives RegionRefusal::empty_range.  A full
    // table gives RegionRefusal::registry_full, and the count of the refusals
    // grows by one.  A registration and a withdrawal are the work of a
    // constructor and of a destructor, so no caller inlines them.  Complexity:
    // one load for each slot before the first free one, O(capacity) at most.
    CRUCIBLE_NOINLINE ::fixy::Result<HotRegionKey, RegionRefusal> register_region(::fixy::pages::PageRange range,
                                                                                  RegionShape shape) noexcept {
        if (range.size() == 0) return ::fixy::err(RegionRefusal::empty_range);
        std::size_t const start = ::foundation::current_thread_slot().raw();
        for (std::size_t step = 0; step < capacity; ++step) {
            ::fixy::Index<capacity> const index = ::fixy::Index<capacity>::check((start + step) % capacity)
                                                      .expect("a remainder of the capacity is below the capacity");
            for (::foundation::core::LiveGeneration<std::uint32_t> const generation :
                 slots_.at(index).cell.try_fill(range, shape)) {
                static_cast<void>(bound_.fetch_max_acq_rel(index.raw() + 1));
                return HotRegionKey{index, generation};
            }
        }
        static_cast<void>(refused_.fetch_add_acq_rel(1));
        return ::fixy::err(RegionRefusal::registry_full);
    }

    // Withdraws the region of the key.  The key of a withdrawn region
    // changes nothing, because nothing orders the destruction of a component
    // against a policy being undone.  Complexity: O(1).
    CRUCIBLE_NOINLINE void unregister_region(HotRegionKey key) noexcept {
        static_cast<void>(slots_.at(key.slot_).cell.try_empty(key.generation_));
    }

    // Withdraws the first region of the table with the first byte and the
    // length of range.  It serves an owner whose layout has no room for a
    // key, such as the pool of a CrucibleContext, whose columns share a cache
    // line with the region of the context.  A range that the table does not
    // hold changes nothing.  Complexity: one read of a slot for each slot below
    // the highest slot that a registration filled.
    CRUCIBLE_NOINLINE void unregister_region_at(::fixy::pages::PageRange range) noexcept {
        if (range.size() == 0) return;
        std::size_t const bound = bound_.load_acquire();
        for (::fixy::Index<capacity> const index : ::fixy::IndexRange<capacity>{}) {
            if (index.raw() >= bound) return;
            if (slots_.at(index).cell.try_empty_range(range)) return;
        }
    }

    // Calls body with a copy of each region that the table holds at the read
    // of its slot.  A region registered during the walk is picked up the next
    // time a policy is applied.  Complexity: one read of a slot for each slot
    // below the highest slot that a registration filled.
    template <class Body>
    void for_each_region(Body&& body) const noexcept {
        std::size_t const bound = bound_.load_acquire();
        for (::fixy::Index<capacity> const index : ::fixy::IndexRange<capacity>{}) {
            if (index.raw() >= bound) return;
            for (::fixy::pages::PageRangeReading<RegionShape> const& reading : slots_.at(index).cell.read()) {
                body(HotRegion{.range = reading.range, .shape = reading.label});
            }
        }
    }

    // The count of the regions that the table holds at the walk.
    [[nodiscard]] size_t size() const noexcept {
        size_t count = 0;
        for_each_region([&count](HotRegion const&) noexcept { ++count; });
        return count;
    }

    // The count of the registrations that a full table refused.
    [[nodiscard]] std::uint64_t refused_registrations() const noexcept { return refused_.load_acquire(); }

    HotRegionRegistry(const HotRegionRegistry&) = delete("singleton: use HotRegionRegistry::instance");
    HotRegionRegistry& operator=(const HotRegionRegistry&) = delete("singleton: use HotRegionRegistry::instance");
    HotRegionRegistry(HotRegionRegistry&&) = delete("singleton: use HotRegionRegistry::instance");
    HotRegionRegistry& operator=(HotRegionRegistry&&) = delete("singleton: use HotRegionRegistry::instance");

private:
    constexpr HotRegionRegistry() = default;

    // One slot of the table, on a cache line of its own, so two registrations
    // at the same time write two lines.  pad fills the rest of the line, so a
    // slot has no padding byte.
    struct alignas(64) RegionSlot {
        ::fixy::pages::PageRangeSlot<RegionShape> cell{};
        ::fixy::FixedArray<std::uint8_t, 64 - sizeof(::fixy::pages::PageRangeSlot<RegionShape>)> const pad{};
    };

    ::fixy::FixedArray<RegionSlot, capacity> slots_{};
    // One past the highest slot that a registration filled, so a walk reads
    // no slot that no registration reached.
    alignas(64)::fixy::Atomic<std::size_t> bound_{0};
    // The count of the registrations that a full table refused.
    alignas(64)::fixy::Atomic<std::uint64_t> refused_{0};
};

inline constinit HotRegionRegistry HotRegionRegistry::instance{};

// Records the region of an owner, and gives the key that withdraws it, or the
// refusal (HotRegionRegistry::register_region).
[[nodiscard]] inline ::fixy::Result<HotRegionKey, RegionRefusal>
register_hot_region(::fixy::pages::PageRange range, RegionShape shape = RegionShape::resized) noexcept {
    return HotRegionRegistry::instance.register_region(range, shape);
}

// Withdraws the region of the key (HotRegionRegistry::unregister_region).
inline void unregister_hot_region(HotRegionKey key) noexcept { HotRegionRegistry::instance.unregister_region(key); }

// Withdraws the first region with the start and the length of range, for an
// owner that keeps no key (HotRegionRegistry::unregister_region_at).
inline void unregister_hot_region_at(::fixy::pages::PageRange range) noexcept {
    HotRegionRegistry::instance.unregister_region_at(range);
}

// The registry is a pinned singleton, so nothing can hand out a fresh
// one. The handle below is the authorization instead: holding one is
// proof that a start-up context granted access, and reaching the
// singleton directly bypasses that proof.
//
// Registering and withdrawing a region both write a table the whole
// process shares, which is start-up work. The read-only members are
// routed through the handle as well, so that every path to the
// registry looks the same.

template <class Ctx>
concept CtxFitsHotRegionRegistryMint =
    ::foundation::effects::IsCtx<Ctx>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

class HotRegionRegistryHandle final : public ::foundation::Pinned<HotRegionRegistryHandle> {
    // The constructor is private, so the mint below is the only way to
    // hold a handle, and the handle proves what the mint checked.
    HotRegionRegistryHandle() noexcept = default;

    template <::foundation::effects::IsCtx FriendCtx>
        requires CtxFitsHotRegionRegistryMint<FriendCtx>
    friend constexpr HotRegionRegistryHandle mint_hot_region_registry_handle(FriendCtx const&) noexcept;

public:
    [[nodiscard]] ::fixy::Result<HotRegionKey, RegionRefusal>
    register_region(::fixy::pages::PageRange range, RegionShape shape = RegionShape::resized) const noexcept {
        return HotRegionRegistry::instance.register_region(range, shape);
    }

    void unregister_region(HotRegionKey key) const noexcept { HotRegionRegistry::instance.unregister_region(key); }

    template <class Body>
    void for_each_region(Body&& body) const noexcept {
        HotRegionRegistry::instance.for_each_region(static_cast<Body&&>(body));
    }

    [[nodiscard]] size_t size() const noexcept { return HotRegionRegistry::instance.size(); }
};

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsHotRegionRegistryMint<Ctx>
[[nodiscard]] constexpr HotRegionRegistryHandle mint_hot_region_registry_handle(Ctx const&) noexcept {
    return HotRegionRegistryHandle{};
}

}  // namespace crucible::warden
