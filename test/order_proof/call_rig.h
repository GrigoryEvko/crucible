#pragma once

// The buffers of the calls of the kernels under test.
//
// Each buffer has a fenced region of its own (foundation/os/GuardedRegion.h):
// a guard stands on each side of its usable bytes.  A buffer starts at the
// first usable byte or ends at the last one, so a read next to that end
// faults.  The inputs are read-only while a kernel runs, so a write into an
// input faults too.
//
// The rig keeps a copy of each value that it puts into a buffer.  A kernel
// cannot reach the copies, and the stated orders take their leaves from them.

#include "host_memory.h"
#include "kernel_call.h"
#include "order_cases.h"
#include "stated_order.h"

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/GuardedRegion.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test::order {

// The end of its region that a buffer touches.
enum class Placement : std::uint8_t {
    // The buffer starts at the first usable byte.
    AtStart = 0,
    // The buffer ends at the last usable byte.
    AtEnd = 1,
};

// The slots of the buffers of a call: the five kinds, and then the runs.
inline constexpr std::size_t kRunSlot = 5;
inline constexpr std::size_t kSlots = kRunSlot + kMaxRuns;

[[nodiscard]] constexpr std::size_t slot_of(BufferKind buffer, std::size_t run = 0) noexcept {
    return buffer == BufferKind::Run ? kRunSlot + run : static_cast<std::size_t>(buffer);
}

// The place of the first element of a slot.
[[nodiscard]] inline Place place_of_slot(std::size_t slot) noexcept {
    constexpr ::fixy::FixedArray<BufferKind, kRunSlot> kinds{BufferKind::First, BufferKind::Second, BufferKind::Third,
                                                             BufferKind::Scalar, BufferKind::Output};
    if (slot < kRunSlot) return Place{*kinds.get(slot).expect("each slot before the runs has a kind"), 0, 0};
    return Place{BufferKind::Run, ::fixy::narrow<std::uint32_t>(slot - kRunSlot).expect("a run fits 32 bits"), 0};
}

// The largest count of the elements of one buffer.
inline constexpr std::size_t kMaxElements = 2048;

template <class T>
class CallRig {
    struct RegionsBrand final {};
    using Regions = ::fixy::Keyed<::fixy::HeapArray<::foundation::os::FencedRegion>, RegionsBrand>;

    // The bytes of a buffer of a slot.
    struct Buffer {
        std::uint64_t address = 0;
        std::size_t count = 0;
    };

    [[nodiscard]] static ::foundation::effects::Alloc alloc() noexcept {
        return ::foundation::effects::testing::test().alloc;
    }
    [[nodiscard]] static ::foundation::os::FencedRegion map_slot(std::size_t) noexcept {
        return ::foundation::os::map_fenced_region(::fixy::ByteCount{kMaxElements * sizeof(T)})
            .expect("the kernel maps the pages of a buffer");
    }

    Regions regions_{::fixy::mint_heap_array_with<::foundation::os::FencedRegion>(
        alloc(), ::fixy::HeapCount<::foundation::os::FencedRegion>::template constant<kSlots>(), &map_slot)};
    ::fixy::HeapArray<T> copies_ =
        ::fixy::mint_heap_array(alloc(), ::fixy::HeapCount<T>::template constant<kSlots * kMaxElements>(), T{});
    ::fixy::FixedArray<Buffer, kSlots> buffers_{};
    ::fixy::FixedArray<::fixy::View<T const>, kMaxRuns> runs_{};
    // The record of the call, as a run of one element, which has an address.
    ::fixy::FixedArray<KernelCall<T>, 1> call_{};
    Case test_{};

    [[nodiscard]] Buffer buffer_of(std::size_t slot) const noexcept {
        return *buffers_.get(slot).expect("a call has no slot past its last run");
    }

    void set_access(std::size_t slot, ::foundation::os::RegionAccess access) noexcept {
        regions_.with_element(
            slot,
            [access](::foundation::os::FencedRegion& region) noexcept {
                region.set_access(access).expect("the kernel changes the access of a buffer");
            },
            [] noexcept { ::fixy::fatal("a call has no slot past its last run"); });
    }

    // The address of the first usable byte of the region of a slot.
    [[nodiscard]] std::uint64_t region_address(std::size_t slot) noexcept {
        std::uint64_t address = 0;
        regions_.with_element(
            slot,
            [&address](::foundation::os::FencedRegion& region) noexcept {
                address = static_cast<std::uint64_t>(region.address());
            },
            [] noexcept { ::fixy::fatal("a call has no slot past its last run"); });
        return address;
    }

    // Copies the values of a slot into its buffer.
    void write_buffer(std::size_t slot) noexcept {
        Buffer const buffer = buffer_of(slot);
        ::fixy::View<T const> const values =
            copies_.view().window(slot * kMaxElements, buffer.count).expect("the values of a slot are in the copies");
        write_at<T>(buffer.address, buffer.count, [values](auto run) noexcept {
            ::fixy::copy(std::move(run), values).expect("the buffer holds the count of its values");
        });
    }

    void place_buffer(std::size_t slot, std::size_t count, Placement placement) noexcept {
        if (count > kMaxElements) ::fixy::fatal("a buffer of {} elements is past the largest of the rig", count);
        std::size_t const room = ::foundation::os::kGuardBytes - count * sizeof(T);
        std::uint64_t const start = region_address(slot);
        buffers_.set(::fixy::Index<kSlots>::check(slot).expect("a call has no slot past its last run"),
                     Buffer{start + (placement == Placement::AtStart ? 0 : room), count});
    }

public:
    CallRig() noexcept = default;
    CallRig(CallRig const&) = delete("the rig owns the pages of its buffers");
    CallRig& operator=(CallRig const&) = delete("the rig owns the pages of its buffers");
    ~CallRig() = default;

    // The elements of the buffer of a slot, for a read.
    [[nodiscard]] ::fixy::View<T const> view_of(std::size_t slot) const noexcept {
        Buffer const buffer = buffer_of(slot);
        return view_at<T>(buffer.address, buffer.count);
    }

    // Places the buffers of a case and builds its call.  The buffers hold the
    // values of the last case until fill_case.
    void place_case(Case const& test, Placement placement) noexcept {
        test_ = test;
        KernelCall<T> call{};
        shape_call(test, call);
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            Place const first = place_of_slot(slot);
            bool const is_absent =
                first.buffer == BufferKind::Run && (first.run >= test.rows || first.run == output_run_of_case(test));
            std::size_t const count = is_absent ? 0 : count_buffer(test, call, first.buffer);
            place_buffer(slot, count, placement);
        }
        call.first = view_of(slot_of(BufferKind::First));
        call.second = view_of(slot_of(BufferKind::Second));
        call.third = view_of(slot_of(BufferKind::Third));
        call.scalar = view_of(slot_of(BufferKind::Scalar));
        Buffer const output = buffer_of(slot_of(BufferKind::Output));
        call.output_address = output.address;
        call.output_count = output.count;
        if (test.kernel == Kernel::SumRuns) {
            for (std::size_t run = 0; run < test.rows; ++run) {
                runs_.set(::fixy::Index<kMaxRuns>::check(run).expect("a case holds at most the runs of the rig"),
                          view_of(run == output_run_of_case(test) ? slot_of(BufferKind::Output)
                                                                  : slot_of(BufferKind::Run, run)));
            }
            call.runs = runs_.view().prefix_up_to(test.rows);
        }
        if (is_segment_kernel(test.kernel)) call.offsets = segment_offsets(test.rows);
        call_.set(::fixy::index<0>(), call);
    }

    // Writes each buffer of the placed case.  value_of(place) gives the value
    // of an element.  After the call, the inputs are read-only.
    template <class ValueOf>
    void fill_case(ValueOf const& value_of) noexcept {
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            std::size_t const count = buffer_of(slot).count;
            if (count == 0) continue;
            Place place = place_of_slot(slot);
            set_access(slot, ::foundation::os::RegionAccess::ReadWrite);
            for (std::size_t element = 0; element < count; ++element) {
                place.element = ::fixy::narrow<std::uint32_t>(element).expect("an element fits 32 bits");
                copies_.set(slot * kMaxElements + element, value_of(place));
            }
            write_buffer(slot);
            if (place.buffer != BufferKind::Output) set_access(slot, ::foundation::os::RegionAccess::ReadOnly);
        }
    }

    // Places a case and fills its buffers.
    template <class ValueOf>
    void build(Case const& test, Placement placement, ValueOf const& value_of) noexcept {
        place_case(test, placement);
        fill_case(value_of);
    }

    // Gives the memory that the call of the placed case names to
    // visit(begin, end, is_writable): each buffer, and then the record of the
    // call, the runs and the offsets.
    template <class Visit>
    void for_each_range(Visit const& visit) const noexcept {
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            Buffer const buffer = buffer_of(slot);
            if (buffer.count == 0) continue;
            bool const is_output = slot == slot_of(BufferKind::Output);
            visit(buffer.address, buffer.address + buffer.count * sizeof(T), is_output);
        }
        auto const visit_view = [&visit]<class Element>(::fixy::View<Element const> view) noexcept {
            if (view.size() == 0) return;
            std::uint64_t const begin = address_of_first(view);
            visit(begin, begin + view.size() * sizeof(Element), false);
        };
        visit_view(::fixy::View<KernelCall<T> const>{call_.view()});
        visit_view(call().runs);
        visit_view(call().offsets);
    }

    // The address of the record of the call.
    [[nodiscard]] std::uint64_t call_address() const noexcept { return address_of_first(call_.view()); }

    [[nodiscard]] KernelCall<T> const& call() const& noexcept { return call_.at(::fixy::index<0>()); }
    [[nodiscard]] Case const& test() const& noexcept { return test_; }
    void call() const&& = delete("the call ends with its temporary rig");
    void test() const&& = delete("the case ends with its temporary rig");

    // The value that build put at a place.
    [[nodiscard]] T leaf_value(Place const& place) const noexcept {
        return *copies_.get(slot_of(place.buffer, place.run) * kMaxElements + place.element)
                    .expect("the place is in the copies");
    }

    // The elements of the output after a run.
    [[nodiscard]] ::fixy::View<T const> output() const noexcept { return view_of(slot_of(BufferKind::Output)); }
};

}  // namespace crucible::test::order
