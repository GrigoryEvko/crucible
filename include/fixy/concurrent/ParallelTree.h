#pragma once

// The parallel forms of the tree reduce and the scans of foundation/core.
// Each one gives the bits of the form of one thread, for each count of
// shards, each count of threads and each schedule.
//
//   sum_by_tree_in_parallel<Coupling, Shards>(ctx, elements, partials)
//   sum_by_tree_in_parallel<Coupling, Shards>(ctx, alloc, elements)
//   reduce_by_tree_in_parallel<Coupling, Shards>(ctx, elements, partials, combine)
//   reduce_by_tree_in_parallel<Coupling, Shards>(ctx, alloc, elements, combine)
//   scan_sums_in_parallel<Coupling, Shards>(ctx, kind, input, out, carries)
//   scan_sums_in_parallel<Coupling, Shards>(ctx, alloc, kind, input, out)
//   sum_segments_by_tree_in_parallel<Coupling, Shards>(ctx, input, offsets, sums)
//
// A form with a region takes its slots from the caller, for a caller that
// keeps one region for many calls.  A form with the allocation capability
// takes its slots from a HeapArray of its own, so the allocation shows at
// the call.
//
// Errors
//   Each form gives the error of its serial form of foundation/core for the
//   same inputs, before a shard starts and with no write.  A scan gives the
//   ScanError of the serial scan: LengthMismatch for two counts that differ,
//   and PartialOverlap for an input that shares some elements with the output
//   and is not its run.  Offsets that fail check_segment_offsets give its
//   SegmentError.  A form with a region gives the region back with the error.
//
// Split
//   The run divides into grains of parallel_tree_grain elements, and the
//   last grain holds the rest.  The caller gives a region of one slot for
//   each grain (count_parallel_tree_partials).  mint_parallel_for of
//   fixy/concurrent/Spawn.h cuts the region into Shards shards in proportion
//   to the count of the slots, and each shard computes the grains of its
//   slots.  A grain is a node of the tree (the order of
//   foundation/core/Reduce.h), so the cut of the shards and the thread of
//   each shard change no operand.  The calling thread then combines the
//   slots by the tree of the same rule, and the result has the bits of
//   sum_by_tree or reduce_by_tree of the run.
//
//   The coupling and the count of shards pass to mint_parallel_for.
//   Independent shards run on the threads that the parallelism rule gives
//   for the size of the run.  WaitOnEachOther gives each shard its own
//   thread, and a test uses it to run a stated count of threads.
//
// Writes of a scan
//   A scan takes three phases: the tree sum of each grain into its slot, the
//   exclusive scan of the slots on the calling thread, which makes each slot
//   the carry of its grain (the grains of foundation/core/Scan.h), and the
//   scan of each grain with its carry.  In the third phase each shard writes
//   the outputs of its grains.  Before the third phase, split_at of
//   foundation/core/Region.h divides the ViewMut out at the cut of the shards
//   of mint_parallel_for, so each shard writes through the ViewMut of its own
//   grains, and each output has one writer by its type.  A shard takes its
//   part by the index of its place, and the place gives the first slot of
//   the shard by the cut of the split.
//
// Inputs of the shards
//   The shards write the slots of a region, or the sums of segments, while
//   each shard reads the elements of the run.  Each form gives the runs that
//   its shards read to mint_parallel_for in reads() (design note 6 of
//   fixy/concurrent/Spawn.h).  So a run that shares a byte with the slots or
//   with the sums ends the process before a shard starts:
//     sum_by_tree and reduce_by_tree  the elements against the partials
//     scan_sums                       the input against the carries
//     sum_segments_by_tree            the elements and the offsets against
//                                     the sums
//   Each of these routes needs a deliberate cut: a region of slots or of
//   carries over the run of the input, sums cut from the run of the elements,
//   or offsets over the bytes of the sums through a window of another element
//   type.  No careless call makes such a cut, so the compare of reads() ends
//   the process for them, and the form gives no error value.
//   The carries of the third phase of a scan are the region of the call,
//   whose tag is not the tag of the region of the parts, so they take no
//   compare.  The combine of reduce_by_tree is a capture of the body of the
//   shards, so it holds no borrow of a plain object (rule 9 of
//   foundation/Closure.h): a combine that reads a table reads Atomic cells, or
//   it owns the table.
//
// Input of a scan
//   The third phase writes the outputs through the parts, and no compare of
//   Spawn.h sees them, so the form makes the test of the input and the output
//   itself.  An input that shares elements with the output at a shift lets a
//   shard read an element that another shard writes, such as in[16383] of
//   shard 0 and out[16384] of shard 1 over one run.  The input of a scan is a
//   View, or a ViewMut through a const reference.  A ViewMut of a brand other
//   than the brand of the output names the run of another frame (the alias
//   proof of foundation/core/Frame.h), so its type proves that the runs do
//   not overlap, and the form makes no test.  A View has no brand and proves
//   nothing.  So for a View the form asks the test of two runs of one count
//   of foundation/core/Reduce.h (is_partial_overlap_) one time, on the calling
//   thread, before a shard starts.  The input can be the run of the output, because each shard then
//   reads only the elements that it writes, and each other share gives
//   PartialOverlap, as the serial scan gives.  The segmented sum reads the
//   elements of each segment of its shard, which can lie in the sums of
//   another shard, so it permits no share.
//
// Scratch
//   A form with a region gives the region back, and the values of its slots
//   after the call have no meaning.  A region of a different count of slots
//   ends the process.  The sums of segments wrap the run of the ViewMut of the
//   sums in a region of their own, one slot for each segment, and need no
//   scratch.  Only a form with the allocation capability allocates.  A shard
//   of a region gives the ViewMut that the runner of mint_parallel_for lends it
//   to the public grain door of Reduce.h or Scan.h, or to sum_segments_by_tree.
//   The place of the shard gives the position of its first slot in the region.
//
// Target
//   The sum forms call the SIMD kernels of foundation/core, so they are in
//   the inline namespace CRUCIBLE_SIMD_TARGET (the target namespace of
//   foundation/Platform.h).  The reduce forms with the combine of a caller
//   read no target, and they stay outside it.

#include <fixy/OwnedRegion.h>
#include <fixy/Reductions.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// The grain of the parallel forms: 16384 elements, 64 KiB of floats.  A
// grain is a node of the tree, so the grain changes no bit, only the count of
// the slots and the work of each slot.
inline constexpr std::size_t parallel_tree_grain = std::size_t{1} << 14;

// The count of the slots of the region of a parallel form over count
// elements.
[[nodiscard]] constexpr std::size_t count_parallel_tree_partials(std::size_t count) noexcept {
    return ::foundation::core::count_tree_grains<parallel_tree_grain>(count);
}

// The result of a parallel tree sum: the sum, and the region of the slots.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeSumParts {
    T sum{};
    ::fixy::OwnedRegion<T, Whole, Brand> partials;
};

// The result of a parallel tree reduce: the tree of the run, or no value for
// an empty run, and the region of the slots.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeReduceParts {
    ::foundation::core::Option<T> value;
    ::fixy::OwnedRegion<T, Whole, Brand> partials;
};

// The result of a parallel sum scan: the result of the serial sum scan for
// the same input and output, and the region of the carries.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeScanParts {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError> result;
    ::fixy::OwnedRegion<T, Whole, Brand> carries;
};

namespace detail {

namespace eff = ::foundation::effects;

// A context of a parallel form: an execution context that owns Bg, which the
// threads of mint_parallel_for need.
template <typename Ctx>
concept CtxFitsParallelTree = eff::IsExecCtx<Ctx> && eff::CtxOwnsCapability<Ctx, eff::Effect::Bg>;

// An input of a scan or of a segmented sum (the input of a scan): a View, or a
// ViewMut through a const reference, of the elements T, with or without a
// const.
template <class In, class T>
concept TreeInput =
    ::foundation::core::KernelInput<In> && std::same_as<std::remove_const_t<typename In::element_type>, T>;

// The View of const elements of an input, which each shard copies and only
// reads.  A ViewMut of a fixed extent that gave its run up, which a hidden
// second name of it reaches, ends the process before a shard starts.
template <class T, class In>
[[nodiscard]] constexpr ::foundation::core::View<T const> input_view_(In const& input) noexcept {
    if constexpr (::foundation::reflect::IsInstanceOf<In, ^^::foundation::core::ViewMut>) {
        ::foundation::core::detail::require_run_(input);
        return ::foundation::core::View<T const>{input.view()};
    } else {
        return ::foundation::core::View<T const>{input};
    }
}

// The region of the slots holds one slot for each grain of the run.
inline void check_slots_(std::size_t slots, std::size_t count) noexcept {
    if (slots != count_parallel_tree_partials(count)) [[unlikely]] {
        ::foundation::core::fatal("a parallel tree form of {} elements needs {} slots, and got {}", count,
                                  count_parallel_tree_partials(count), slots);
    }
}

// The bytes that a form reads and writes, for the parallelism rule.
template <typename T>
[[nodiscard]] constexpr WorkBudget budget_of_(std::size_t read, std::size_t written) noexcept {
    return WorkBudget{.read_bytes = ::foundation::core::saturating_mul(read, sizeof(T)),
                      .write_bytes = ::foundation::core::saturating_mul(written, sizeof(T)),
                      .item_count = read};
}

// The tag of the region of the parts of the output of a scan, for the second
// pass of the scan.
struct ParallelScanParts {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The part of the outputs of one shard of a scan: the one writer of the
// outputs of the grains of the shard, or no part after the shard took it.
//
// The class states sendable{} (foundation/Transfer.h), so a region of parts
// enters mint_parallel_for with a compared input (design note 6 of
// fixy/concurrent/Spawn.h).  The proof is of the two makers of the parts and
// of their one reader:
//   - split_by_shards_ cuts the parts out of one ViewMut, so no two parts
//     share an output, and a shard writes only the part that it takes.
//   - The form tests the input against the whole output before the loop (the
//     input of a scan), so a shard reads no output that another shard writes.
//   - The carries are a region, which shares no element with a ViewMut.
template <class T, class Brand>
class[[= ::foundation::transfer::sendable{}]] ScanPart final {
    using Run = ::foundation::core::ViewMut<T, Brand>;

    ::foundation::core::Option<Run> run_{::foundation::core::none};

public:
    // Puts the run into a part that holds none.
    void hold(Run&& run) noexcept { run_ = ::foundation::core::Option<Run>::some(std::move(run)); }

    // Gives the run of the part, which holds none after the call.  A part with
    // no run ends the process.
    [[nodiscard]] Run take() noexcept { return run_.take().expect("each shard takes its part one time"); }
};

// Gives the elements of parts the parts of out at the cut of the shards of a
// region of grains slots, one shard for each element: part s holds the outputs
// of the grains of shard s, by the cut of mint_split
// (fixy::detail::shard_start).  Complexity: O(Shards).
template <typename T, typename Brand, typename PartsBrand, std::size_t Shards>
void split_by_shards_(::foundation::core::ViewMut<ScanPart<T, Brand>, PartsBrand, Shards> parts,
                      ::foundation::core::ViewMut<T, Brand> out, std::size_t grains) noexcept {
    std::size_t const count = out.size();
    std::size_t begin = 0;
    std::size_t shard = 0;
    for (ScanPart<T, Brand>& part : parts) {
        ++shard;
        std::size_t const limit = ::fixy::detail::shard_start(grains, Shards, shard) * parallel_tree_grain;
        std::size_t const end = limit < count ? limit : count;
        auto [own, next] = ::foundation::core::split_at(std::move(out), end - begin)
                               .expect("the cut of a shard lies inside the outputs that are left");
        part.hold(std::move(own));
        out = std::move(next);
        begin = end;
    }
}

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the elements, by the grains of the split, with the bits of
// foundation::core::sum_by_tree.  An empty run gives +0.  Elements that share
// a byte with the partials end the process before a shard starts (the inputs
// of the shards).  Complexity: O(n), in Shards shards, then O(slots) on the
// calling thread.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename T, typename Whole, typename Brand>
    requires(Shards > 0) && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeSumElement<T>
[[nodiscard]] TreeSumParts<T, Whole, Brand>
sum_by_tree_in_parallel(Ctx const& ctx, ::foundation::core::View<T const> elements,
                        ::fixy::OwnedRegion<T, Whole, Brand>&& partials) noexcept {
    detail::check_slots_(partials.size(), elements.size());
    auto whole = spawn::mint_parallel_for<Coupling, Shards>(
        ctx, detail::budget_of_<T>(elements.size(), partials.size()), std::move(partials), spawn::reads(elements),
        [](auto shard, auto place, auto run) noexcept {
            if (shard.size() == 0) return;
            ::foundation::core::sum_grains_by_tree(
                ::foundation::core::mint_grain_range<parallel_tree_grain>(
                    run, ::foundation::core::GrainId{place.first()}, std::move(shard))
                    .expect("the slots of a shard are grains of the run"));
        });
    T const sum = ::foundation::core::sum_by_tree(::fixy::mint_borrowed(whole));
    return TreeSumParts<T, Whole, Brand>{sum, std::move(whole)};
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of the elements with the combine of the caller, by the grains of
// Split, with the value of foundation::core::reduce_by_tree.  Each thread of
// the shards takes a copy of the combine.  Elements that share a byte with
// the partials end the process before a shard starts (the inputs of the
// shards).  Complexity: O(n) combines, in Shards shards, then O(slots) on the
// calling thread.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename T, typename Whole, typename Brand,
          typename Combine>
    requires(Shards > 0) && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeValue<T>
         && ::foundation::core::TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
         && std::is_nothrow_copy_constructible_v<Combine>
[[nodiscard]] TreeReduceParts<T, Whole, Brand>
reduce_by_tree_in_parallel(Ctx const& ctx, ::foundation::core::View<T const> elements,
                           ::fixy::OwnedRegion<T, Whole, Brand>&& partials, Combine combine) noexcept {
    detail::check_slots_(partials.size(), elements.size());
    auto whole = spawn::mint_parallel_for<Coupling, Shards>(
        ctx, detail::budget_of_<T>(elements.size(), partials.size()), std::move(partials), spawn::reads(elements),
        [combine](auto shard, auto place, auto run) noexcept {
            if (shard.size() == 0) return;
            ::foundation::core::reduce_grains_by_tree(
                ::foundation::core::mint_grain_range<parallel_tree_grain>(
                    run, ::foundation::core::GrainId{place.first()}, std::move(shard))
                    .expect("the slots of a shard are grains of the run"),
                combine);
        });
    auto value = ::foundation::core::reduce_by_tree(::fixy::mint_borrowed(whole), combine);
    return TreeReduceParts<T, Whole, Brand>{std::move(value), std::move(whole)};
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The sum scan of input into out, by the three phases of the writes of a
// scan, with the bits and the errors of scan_inclusive_sums or
// scan_exclusive_sums of foundation/core/Scan.h.  input and out hold one
// count, else the result is LengthMismatch.  input is the run of out, or it
// shares no element with out, else the result is PartialOverlap (the input
// of a scan).  Each error comes before a shard starts, with no write, and the
// region of the carries comes back in each case.  An input that shares a byte
// with the carries ends the process before a shard starts.  Complexity: O(n)
// in Shards shards, two times, and O(slots) on the calling thread.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename In, typename T, typename OutBrand,
          std::size_t OutExtent, typename Whole, typename Brand>
    requires(Shards > 0)
         && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] TreeScanParts<T, Whole, Brand>
scan_sums_in_parallel(Ctx const& ctx, ::foundation::core::ScanKind kind, In const& input,
                      ::foundation::core::ViewMut<T, OutBrand, OutExtent> out,
                      ::fixy::OwnedRegion<T, Whole, Brand>&& carries) noexcept {
    ::foundation::core::View<T const> const in = detail::input_view_<T>(input);
    if (in.size() != out.size()) [[unlikely]] {
        return TreeScanParts<T, Whole, Brand>{::foundation::core::err(::foundation::core::ScanError::LengthMismatch),
                                              std::move(carries)};
    }
    if constexpr (!::foundation::core::DisjointInput<In, OutBrand>) {
        using ::foundation::core::detail::BaseLayerRead;
        if (::foundation::core::detail::is_partial_overlap_(
                first_of_(BaseLayerRead{}, in), first_of_(BaseLayerRead{}, out.view()), in.size())) [[unlikely]] {
            return TreeScanParts<T, Whole, Brand>{
                ::foundation::core::err(::foundation::core::ScanError::PartialOverlap), std::move(carries)};
        }
    }
    detail::check_slots_(carries.size(), in.size());
    std::size_t const grains = carries.size();
    WorkBudget const budget = detail::budget_of_<T>(in.size(), in.size());
    auto summed = spawn::mint_parallel_for<Coupling, Shards>(
        ctx, budget, std::move(carries), spawn::reads(in), [](auto shard, auto place, auto run) noexcept {
            if (shard.size() == 0) return;
            ::foundation::core::sum_grains_by_tree(
                ::foundation::core::mint_grain_range<parallel_tree_grain>(
                    run, ::foundation::core::GrainId{place.first()}, std::move(shard))
                    .expect("the slots of a shard are grains of the run"));
        });
    // The exclusive scan of the slots in place: the input is the run of the
    // output, which each scan permits.
    auto scanned = ::fixy::with_mut(std::move(summed), [](auto slots) noexcept {
        ::foundation::core::View<T const> const sums{slots.view()};
        static_cast<void>(::foundation::core::scan_exclusive_sums(sums, std::move(slots))
                              .expect("the slots are the input of their own scan"));
    });
    // The parts of out are a region of Shards elements, so the split of the
    // door gives shard s the part s and no other.  The carries stay in the
    // region of the call, and each shard reads the carries of its grains.
    using Part = ::foundation::core::ViewMut<T, OutBrand>;
    // The maker is a value of this call, because its type names the brand of
    // out, and no object of static storage holds a value of a scope brand.
    auto parts =
        ::foundation::core::mint_keyed(::foundation::core::FixedArrayOwner<detail::ScanPart<T, OutBrand>, Shards>{});
    // The region of the parts lives in the frame of the parts: the frame door
    // of the parts lends their run, and the region scope door covers it.
    parts.with_mut([&ctx, budget, in, &carried = std::as_const(scanned), kind, grains,
                    rest = Part{std::move(out)}](auto run) mutable noexcept {
        run = ::foundation::core::reborrow(std::move(run), [&rest, grains](auto lent) noexcept {
            detail::split_by_shards_(std::move(lent), std::move(rest), grains);
        });
        static_cast<void>(::fixy::with_region<detail::ParallelScanParts>(
            std::move(run), [&ctx, budget, in, &carried, kind, grains](auto region) noexcept {
                return spawn::mint_parallel_for<Coupling, Shards>(
                    ctx, budget, std::move(region), spawn::reads(in, carried),
                    [kind, grains](auto shard, auto place, auto run_in, auto all_carries) noexcept {
                        std::size_t const index = place.index().raw();
                        CRUCIBLE_FATAL_INVARIANT(shard.size() == 1);
                        auto part = shard.get_mut(0).expect("the shard holds one part");
                        auto own = part->take();
                        std::size_t const first = ::fixy::detail::shard_start(grains, Shards, index);
                        std::size_t const count = ::fixy::detail::shard_start(grains, Shards, index + 1) - first;
                        if (count == 0) return;
                        ::foundation::core::View<T const> const shard_carries =
                            all_carries.window(first, count).expect("the grains of a shard lie inside the carries");
                        auto range = ::foundation::core::mint_scan_grain_range<parallel_tree_grain>(
                                         run_in, ::foundation::core::GrainId{first},
                                         ::foundation::core::side_as<::foundation::core::side::Carries>(shard_carries),
                                         std::move(own))
                                         .expect("the part of a shard holds the outputs of its grains");
                        if (kind == ::foundation::core::ScanKind::Inclusive) {
                            ::foundation::core::scan_inclusive_sum_grains(std::move(range));
                        } else {
                            ::foundation::core::scan_exclusive_sum_grains(std::move(range));
                        }
                    });
            }));
    });
    return TreeScanParts<T, Whole, Brand>{::foundation::core::Unit{}, std::move(scanned)};
}

}  // namespace CRUCIBLE_SIMD_TARGET

// ── The forms that allocate their slots ─────────────────────────────────

namespace detail {

// The tag of a region that a parallel form makes over storage of its own,
// for the length of one call.
struct ParallelTreeSlots {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the elements, with the slots in a HeapArray that the
// allocation capability of the caller gives.  The bits are the bits of
// foundation::core::sum_by_tree.  Complexity: as the form with a region, and one
// allocation of count_parallel_tree_partials(n) slots.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename T>
    requires(Shards > 0) && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeSumElement<T>
[[nodiscard]] T sum_by_tree_in_parallel(Ctx const& ctx, ::foundation::core::Alloc alloc,
                                        ::foundation::core::View<T const> elements) noexcept {
    // The slots live in the frame of a region scope door, which gives the
    // storage back after the sum.
    auto [sum, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(alloc, count_parallel_tree_partials(elements.size()), T{}),
        [&ctx, elements](auto slots) noexcept {
            auto parts = sum_by_tree_in_parallel<Coupling, Shards>(ctx, elements, std::move(slots));
            return ::foundation::core::Record{parts.sum, std::move(parts.partials)};
        });
    static_cast<void>(storage);
    return sum;
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of the elements with the combine of the caller, with the slots in
// a HeapArray that the allocation capability gives.  An empty run gives no
// value.  The slot type is T, so it needs a value to fill the slots: the
// first element of the run.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename T, typename Combine>
    requires(Shards > 0) && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeValue<T>
         && ::foundation::core::TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
         && std::is_nothrow_copy_constructible_v<Combine>
[[nodiscard]] ::foundation::core::Option<T> reduce_by_tree_in_parallel(Ctx const& ctx, ::foundation::core::Alloc alloc,
                                                                       ::foundation::core::View<T const> elements,
                                                                       Combine combine) noexcept {
    if (elements.size() == 0) return ::foundation::core::none;
    T const& fill = *elements.get(0).expect("the run has a first element");
    auto [value, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(alloc, count_parallel_tree_partials(elements.size()), fill),
        [&ctx, elements, combine](auto slots) noexcept {
            auto parts = reduce_by_tree_in_parallel<Coupling, Shards>(ctx, elements, std::move(slots), combine);
            return ::foundation::core::Record{std::move(parts.value), std::move(parts.partials)};
        });
    static_cast<void>(storage);
    return std::move(value);
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The sum scan of input into out, with the carries in a HeapArray that the
// allocation capability gives.  The bits and the result are the bits and the
// result of scan_inclusive_sums or scan_exclusive_sums.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename In, typename T, typename OutBrand,
          std::size_t OutExtent>
    requires(Shards > 0)
         && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError>
scan_sums_in_parallel(Ctx const& ctx, ::foundation::core::Alloc alloc, ::foundation::core::ScanKind kind,
                      In const& input, ::foundation::core::ViewMut<T, OutBrand, OutExtent> out) noexcept {
    auto [result, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(alloc, count_parallel_tree_partials(input.size()), T{}),
        [&ctx, kind, &input, &out](auto carries) noexcept {
            auto parts = scan_sums_in_parallel<Coupling, Shards>(ctx, kind, input, std::move(out), std::move(carries));
            return ::foundation::core::Record{std::move(parts.result), std::move(parts.carries)};
        });
    static_cast<void>(storage);
    return std::move(result);
}

// The tree sum of each segment, by shards of the segments: sums[s] is the
// tree sum of the elements [offsets[s], offsets[s + 1]), with the bits of
// sum_segments_by_tree.  A region scope door covers the run of the ViewMut of
// the sums, so the split of mint_parallel_for gives each shard its own sums.
// Offsets that fail check_segment_offsets for the count of the sums give its
// SegmentError, as the serial sum gives, with no write.  The elements and the
// offsets share no byte with the sums (the inputs of the shards), else the
// process ends before any write.  Complexity: O(n + S) in Shards shards.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename In, typename T, typename SumBrand,
          std::size_t SumExtent>
    requires(Shards > 0)
         && detail::CtxFitsParallelTree<Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::SegmentError>
sum_segments_by_tree_in_parallel(Ctx const& ctx, In const& input, ::foundation::core::View<std::size_t const> offsets,
                                 ::foundation::core::ViewMut<T, SumBrand, SumExtent> sums) noexcept {
    ::foundation::core::View<T const> const elements = detail::input_view_<T>(input);
    auto const checked = ::foundation::core::check_segment_offsets(elements.size(), offsets, sums.size());
    if (checked.is_err()) [[unlikely]]
        return checked;
    WorkBudget const budget = detail::budget_of_<T>(elements.size(), sums.size());
    static_cast<void>(::fixy::with_region<detail::ParallelTreeSlots>(
        std::move(sums), [&ctx, budget, elements, offsets](auto region) noexcept {
            return spawn::mint_parallel_for<Coupling, Shards>(
                ctx, budget, std::move(region), spawn::reads(elements, offsets),
                [](auto shard, auto place, auto run, auto all_offsets) noexcept {
                    if (shard.size() == 0) return;
                    ::foundation::core::View<std::size_t const> const own_offsets =
                        all_offsets.window(place.first(), shard.size() + 1)
                            .expect("the offsets of a shard fit the checked offsets");
                    static_cast<void>(::foundation::core::sum_segments_by_tree(run, own_offsets, std::move(shard))
                                          .expect("a window of checked offsets passes the check"));
                });
        }));
    return ::foundation::core::Unit{};
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::concurrent
