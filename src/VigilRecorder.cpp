// The cold bodies of crucible/VigilRecorder.h: the opaque op of a nest, and the read of
// the id of the recording thread.
//
// This unit holds no other body.  The dispatch library of the vessel needs the
// opaque op, and it takes each member of the archive that holds a symbol it
// needs.  The bodies of src/Vigil.cpp start the background pipeline, so a body
// beside them would bring a second copy of the pipeline into that library.

#include <crucible/VigilRecorder.h>

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/os/Process.h>

#include <utility>

namespace crucible {

void VigilRecorder::give_opaque_op(OpDepth depth) noexcept {
    // An iteration that the recording leaves out holds no op, so it needs no opaque one.
    CRUCIBLE_LET_ELSE(marks, vigil_->take_entry_marks(mint_producer_context()));
    const uint64_t place = (uint64_t{::fixy::bit_cast<uint8_t>(marks)} << 16) | uint64_t{depth.raw()};
    const ShapeHash shape_hash{::foundation::reflect::combine_ids(kOpaqueOpSchema.raw(), place)};
    const TraceRing::SealedEntry entry{::fixy::build_sealed, [shape_hash]() noexcept {
                                           TraceRing::Entry built{};
                                           built.schema_hash = kOpaqueOpSchema;
                                           built.shape_hash = shape_hash;
                                           return built;
                                       }};
    // This code builds each field of the entry, and the trust ladder
    // admits it: a schema hash other than zero, and no tensor or scalar.
    const ValidatedOp op =
        mint_validated_op(validate_entry(mint_ffi_entry(entry)).expect("the trust ladder admits the opaque op"))
            .expect("an entry with no tensor takes no record");
    (void)vigil_->dispatch_op(op, ScopeHash{}, CallsiteHash{}, depth);
}

warden::RecordingThread read_recording_thread(RecordingThreadKey key) noexcept {
    return key.match(
        [](::fixy::process::ThreadIdKey held) noexcept {
            return warden::RecordingThread{std::to_underlying(::fixy::process::current_thread(held))};
        },
        []() noexcept { return warden::kNoRecordingThread; });
}

}  // namespace crucible
