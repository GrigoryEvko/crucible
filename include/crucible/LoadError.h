#pragma once

// The reason that a loader gives when it refuses an image: deserialize_region
// and deserialize_branch of crucible/Serialize.h, and load_content_addressed
// and load_session_events of crucible/Cipher.h.  A report of a damaged cache
// names the reason, so a person can act on it.  Each value is a condition
// that a loader tests.
// load_error_text gives the text of a reason for report() of the Report
// family.

#include <fixy/Core.h>

#include <cstdint>

namespace crucible {

enum class LoadError : std::uint8_t {
    // The image ends before a field that the header or a count names.
    truncated,
    // The first four bytes are not the CDAG magic number.
    bad_magic,
    // The image has a format version that this build does not read.
    version_mismatch,
    // The header names a node kind that is not the kind of the loader.
    wrong_kind,
    // A count is above its ceiling: the ops, the slots, the inputs, the
    // outputs, the scalar arguments or the arms.
    count_above_limit,
    // A byte is outside the values of its field: a bool, an enumerator, a
    // pad byte, an op flag, a kernel id, a dimension or a time.
    field_out_of_range,
    // The memory plan names a pool size or a slot that the pool allocator cannot
    // serve, or a count of external slots that is not the count of its slots.
    plan_unservable,
    // An op names a slot past the slots of the memory plan.
    slot_out_of_range,
    // The ops do not fold to the content hash that the header names.
    content_hash_mismatch,
    // The schema of the first op is not the schema that the image names.
    first_schema_mismatch,
    // The arms of a branch are not in the order of their values.
    arms_unsorted,
    // The caller asked the Cipher for the none hash, which names no object.
    none_hash,
    // The file of the object does not open: it is missing, or the open fails
    // for another reason, such as a permission.
    file_open_failed,
    // The file of the object is empty or above its limit, or it gives fewer
    // bytes than its size.
    file_size,
    // The object of the hash holds a region with a different content hash.
    object_hash_mismatch,
    // The federation entry of a session-event batch does not decode.
    batch_entry_malformed,
    // The entry of a session-event batch names a content hash or a row hash
    // that is not the hash of its index line, or its payload does not hash
    // to that content hash.
    batch_hash_mismatch,
    // A session-event batch holds a count of events or a range of steps that
    // is not the count or the range of its index line.
    batch_count_mismatch,
    // An event of a session-event batch belongs to a different session, or its
    // steps are not consecutive.
    batch_steps_mismatch,
    // The region image does not end with the checksum of the bytes before
    // it: the checksum differs, or bytes come between the last field and the
    // checksum.
    checksum_mismatch,
    // A slot of the memory plan has an id that is not its position in the
    // slots.  The ops name a slot by its position, and the build of a region
    // gives each slot its position as its id.
    slot_out_of_place,
    // An op names a source of a tensor (StorageSource) that no build gives: an
    // output of a later op, an output that the op does not have or that comes
    // after the tensor, or an external storage that skips a number.
    source_out_of_order,
    // The host gives no storage for a size that an image or a file names, such
    // as the bytes of a file of the store.  The fallible doors of
    // foundation/alloc/Layout.h give the refusal, and the process goes on.
    storage_refused,
    // The payload of a session-event batch does not start with the magic word
    // and the format version that this build writes, such as a batch of an
    // earlier format that holds no image.
    batch_format_unread,
    // The images of a session-event batch do not fit its events: the header
    // counts other images or bytes, an event names an image out of order, or
    // an image runs past the bytes of the batch.
    batch_image_mismatch,
    // An image of a session-event batch does not hash to the digest that its
    // event records, so the image is not the value that the session sent or
    // received.
    batch_image_digest,
    // Two internal slots of the memory plan live at one op and share a byte, so
    // a replay would write one result over another one.
    slots_share_a_byte,
    // A slot of the memory plan dies before its birth or past the last op of the
    // region, or an op uses a slot outside the life of the slot.
    slot_life_out_of_range,
    // A session-event batch holds another event for a step that the load has from
    // another batch, so the store holds two histories of the same steps.
    batch_contradicts_log,
};

// The text of a reason, for a report to a person.  Each reason has its own
// text.  A value that names no reason ends the process.
[[nodiscard]] constexpr ::fixy::TextView load_error_text(LoadError reason) noexcept {
    switch (reason) {
        case LoadError::truncated:
            return ::fixy::TextView{"the image ends before a field that its header or a count names"};
        case LoadError::bad_magic:
            return ::fixy::TextView{"the first four bytes of the image are not the CDAG magic number"};
        case LoadError::version_mismatch:
            return ::fixy::TextView{"the image has a format version that this build does not read"};
        case LoadError::wrong_kind:
            return ::fixy::TextView{"the header names a node kind that is not the kind of the loader"};
        case LoadError::count_above_limit:
            return ::fixy::TextView{"a count of the image is above its ceiling"};
        case LoadError::field_out_of_range:
            return ::fixy::TextView{"a byte of the image is outside the values of its field"};
        case LoadError::plan_unservable:
            return ::fixy::TextView{
                "the memory plan names a pool or a slot that the pool allocator cannot serve, or a wrong count of "
                "external slots"};
        case LoadError::slot_out_of_range:
            return ::fixy::TextView{"an op names a slot past the slots of the memory plan"};
        case LoadError::content_hash_mismatch:
            return ::fixy::TextView{"the ops do not fold to the content hash that the header names"};
        case LoadError::first_schema_mismatch:
            return ::fixy::TextView{"the schema of the first op is not the schema that the image names"};
        case LoadError::arms_unsorted:
            return ::fixy::TextView{"the arms of the branch are not in the order of their values"};
        case LoadError::none_hash:
            return ::fixy::TextView{"the load asks for the none hash, which names no object"};
        case LoadError::file_open_failed:
            return ::fixy::TextView{"the file of the object does not open"};
        case LoadError::file_size:
            return ::fixy::TextView{"the file of the object is empty, above its limit, or shorter than its size"};
        case LoadError::object_hash_mismatch:
            return ::fixy::TextView{"the object of the hash holds a region with a different content hash"};
        case LoadError::batch_entry_malformed:
            return ::fixy::TextView{"the federation entry of the session-event batch does not decode"};
        case LoadError::batch_hash_mismatch:
            return ::fixy::TextView{"the session-event batch does not have the hashes that its index line names"};
        case LoadError::batch_count_mismatch:
            return ::fixy::TextView{"the session-event batch does not hold the events that its index line counts"};
        case LoadError::batch_steps_mismatch:
            return ::fixy::TextView{
                "an event of the session-event batch has another session, or the batch has a gap in its steps"};
        case LoadError::checksum_mismatch:
            return ::fixy::TextView{"the region image does not end with the checksum of the bytes before it"};
        case LoadError::slot_out_of_place:
            return ::fixy::TextView{"a slot of the memory plan has an id that is not its position in the slots"};
        case LoadError::source_out_of_order:
            return ::fixy::TextView{
                "an op names a source of a tensor that is no earlier output and no next external storage"};
        case LoadError::storage_refused:
            return ::fixy::TextView{"the host gives no storage for a size that the image or the file names"};
        case LoadError::batch_format_unread:
            return ::fixy::TextView{"the session-event batch has a format that this build does not read"};
        case LoadError::batch_image_mismatch:
            return ::fixy::TextView{"the images of the session-event batch do not fit the events that name them"};
        case LoadError::batch_image_digest:
            return ::fixy::TextView{
                "an image of the session-event batch does not hash to the digest that its event records"};
        case LoadError::slots_share_a_byte:
            return ::fixy::TextView{"two slots of the memory plan live at one op and share a byte"};
        case LoadError::slot_life_out_of_range:
            return ::fixy::TextView{"the life of a slot of the memory plan does not hold each op that uses the slot"};
        case LoadError::batch_contradicts_log:
            return ::fixy::TextView{
                "the session-event batch holds another event for a step that an earlier batch holds, "
                "so the store has two histories of the same steps"};
        default:
            ::fixy::unreachable();
    }
}

}  // namespace crucible
