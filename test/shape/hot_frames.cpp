// The probes of the frames of the hot paths.
//
// check_frames.py compiles this unit with its own command of the compile
// database, and it reads the entry block of each probe.  A probe is one call
// of a hot path, so its frame is the frame of that path where a caller
// inlines it.

#include <crucible/Serialize.h>
#include <crucible/Vigil.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

// One dispatch of an op: the replay arm of Vigil::dispatch_op, and the calls of
// its other arms.
[[gnu::used, gnu::noinline]] static DispatchResult dispatch_frame_probe(Vigil& vigil, ValidatedOp const& op) {
    return vigil.dispatch_op(op);
}

// The build of the entry of an op with two records, as the kernel of an op gives
// it to the door of its source.
struct EntryBuildOfProbe final {
    SchemaHash schema_hash{};
    ShapeHash shape_hash{};

    void operator()(TraceRing::Entry& built, ::fixy::View<TensorMeta const>) const noexcept {
        built.schema_hash = schema_hash;
        built.shape_hash = shape_hash;
    }
};

// One dispatch of an op of a recording kernel, whose entry the dispatch builds in
// place: the replay arm of Vigil::dispatch_built_op, and the calls of its other
// arms.
[[gnu::used, gnu::noinline]] static DispatchResult
built_frame_probe(VigilOpNest const& nest, RecordedOpSource<2, EntryBuildOfProbe> const& source) {
    return Vigil::dispatch_built_op(nest, source);
}

// One read of a tensor descriptor from the image of a region.
[[gnu::used, gnu::noinline]] static TensorMeta meta_read_probe(detail_ser::Reader& reader) {
    return detail_ser::read_meta(reader);
}

// The control of a leaf.  The index comes from outside, so the copy of the array stands in
// the frame.
[[gnu::used, gnu::noinline]] static std::uint64_t array_frame_control(::fixy::FixedArray<std::uint64_t, 8> const& words,
                                                                      std::uint64_t place) noexcept {
    ::fixy::FixedArray<std::uint64_t, 8> kept = words;
    kept.set(::fixy::Index<8>::check(place % 8).expect("the remainder is less than 8"), place);
    std::uint64_t sum = 0;
    for (std::uint64_t const word : kept.view())
        sum = sum * 3 + word;
    return sum;
}

// A step that the optimizer cannot see into, for the controls below.
[[gnu::noipa]] static std::uint64_t opaque_step(std::uint64_t value) noexcept { return value + 1; }

// The control of the check.  Each argument stays live across a call, so the
// frame keeps the arguments in callee-saved registers and saves them.
[[gnu::used, gnu::noinline]] static std::uint64_t saved_frame_control(std::uint64_t first, std::uint64_t second,
                                                                      std::uint64_t third, std::uint64_t fourth,
                                                                      std::uint64_t fifth) noexcept {
    std::uint64_t const step = opaque_step(first);
    return step + first * second + third * fourth + fifth * (second + third);
}

// The control of a save by a mov.  Each arm keeps second live across a call, so
// the entry saves one register for it.  Only the second arm keeps more values,
// so GCC saves their registers in that arm, and it then writes each save of the
// function as a mov.
[[gnu::used, gnu::noinline]] static std::uint64_t two_arm_control(std::uint64_t first, std::uint64_t second,
                                                                  std::uint64_t third, std::uint64_t fourth) noexcept {
    if (first < second) return opaque_step(third) + second;
    std::uint64_t const next = opaque_step(first + second);
    return opaque_step(next + fourth) + third * fourth + second;
}

}  // namespace crucible::shape
