#pragma once

// The on-disk trace format, little-endian throughout.  The loader reads each
// field from its bytes, at its offset in its record.
//
//   Header, 16 bytes:
//     char[4]  magic, "CRTR"
//     uint32   version
//     uint32   op count
//     uint32   metadata-record count
//
//   Op records, 88 bytes each, at the offsets of TraceOpRecord:
//     uint64 schema hash, uint64 shape hash,
//     uint64 scope hash, uint64 callsite hash,
//     int64  scalar values, five of them,
//     uint16 input count, uint16 output count, uint16 scalar count,
//     uint8  gradient flag, uint8 packed operation flags,
//     uint16 nesting depth (OpDepth),
//     uint16 tags of the scalar values (ScalarType2), two bits for each,
//     four zero bytes
//
//   Metadata records, 176 bytes each, at the offsets of the tensor metadata
//   struct.  Each record goes through decode_tensor_meta, the checked door of
//   that struct.
//
//   The tails of the ops (crucible/ScalarTail.h), after the metadata records:
//     uint32   tail count, at most the op count
//     Then, per tail, 176 bytes, the bytes of a ScalarTail:
//       int64    the value of each scalar of the tail, 16 lanes
//       uint8    the position of each, 16 lanes
//       uint8    the kind byte of each: the tag (ScalarType2) and the role
//                (TailRole), 16 lanes
//       uint8    the count of the scalars, 1 to 16
//       7 zero bytes
//       uint64   the index of the op of the tail in the op records
//     The ops of the tails come in increasing order, and each lane past the
//     count holds zero.  Each tail goes through ScalarTail::is_well_formed.
//
//   A schema-name table follows the tails and ends the file:
//     uint32   name count
//     Then, per name:
//       uint64   schema hash
//       uint16   name length, terminator excluded
//       char     the name itself, not terminated in the file
//
// Load door.  The loader reads the whole file into one buffer, and the
// check of CheckedTraceImage reads that image once: the header, each count
// against the length of the image, and the name table to its end.  A file that
// ends before a record or a name of its counts, a name length outside its
// range, a name that sanitize_schema_name refuses, two names of one hash, and
// a byte after the last name are each refused with a TraceLoadError.
// So each cut of a file that the writer wrote is refused, and the load gives a
// whole trace or no trace.  The decode then reads only the checked image, and
// a refused file registers no name.
//
// First format.  The loader reads the version 1 too, the format of the
// traces that the vessel recorded first.  Its op records have 80 bytes: the
// first 80 bytes of an op record of today, with no depth, no tags and no data
// slots.  Each op then has the depth 0, the tag INT on each scalar slot, and
// no data slot.  Its metadata records have 168 bytes: the bytes of today up to
// the version, then the storage size in 32 bits at byte 156, and the hash of
// the gradient function at byte 160.  The shape hash of a version 1 op is not
// the guard word of today, so it compares with no live op.  A trace of the
// version 1 serves an offline pass, such as the phases of bench_phases.

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include <crucible/MerkleDag.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/Refined.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

namespace crucible {

// Every count in the header arrives as raw bytes, so any value at all is
// reachable on a corrupt or version-skewed file. These ceilings sit far above
// what a real trace reaches and far below the value that would have the loader
// allocate gigabytes before discovering the file is truncated. Both are file
// scope so the runtime check and the typed gate read the same constant.
inline constexpr uint32_t MAX_OPS = 1u << 22;
inline constexpr uint32_t MAX_METAS = 1u << 24;

// The most names of a name table.  The writer writes the union of the global
// schema table, of SCHEMA_TABLE_CAP names, and the late schema table, of
// LATE_SCHEMA_TABLE_CAP names (crucible/SchemaTable.h).  So each file that
// the writer writes loads.  A load that registers the names registers each
// name of the trace or none, so the global table refuses a trace of more new
// names than it has places for.
inline constexpr uint32_t TRACE_NAMES_MAX = SCHEMA_TABLE_CAP + LATE_SCHEMA_TABLE_CAP;

// The typed gates of the three counts of a file.  The loader takes each count
// from its field only through the mint of its gate.  Zero is admitted: an
// empty trace is well-formed.
inline constexpr auto kTraceNumOpsBound = ::fixy::bounded_above<MAX_OPS>;
inline constexpr auto kTraceNumMetasBound = ::fixy::bounded_above<MAX_METAS>;
inline constexpr auto kTraceNumNamesBound = ::fixy::bounded_above<TRACE_NAMES_MAX>;

// A name length is stored on disk as a 16-bit value, so any of them can
// arrive.  The lower bound is one, because a zero-length name names nothing.
// The upper bound is SCHEMA_NAME_MAX, the limit of sanitize_schema_name and
// the longest name that the schema table holds, so each name that the writer
// writes fits it.  The braces refuse a SCHEMA_NAME_MAX that 16 bits do not
// hold.
inline constexpr uint16_t SCHEMA_NAME_LEN_MIN = 1;
inline constexpr uint16_t SCHEMA_NAME_LEN_MAX{SCHEMA_NAME_MAX};
inline constexpr auto kSchemaNameLenRange = ::fixy::in_range<SCHEMA_NAME_LEN_MIN, SCHEMA_NAME_LEN_MAX>;

struct TraceOpRecord {
    SchemaHash schema_hash;
    ShapeHash shape_hash;
    ScopeHash scope_hash;
    CallsiteHash callsite_hash;
    ::fixy::FixedArray<int64_t, 5> scalar_values{};
    uint16_t num_inputs = 0;
    uint16_t num_outputs = 0;
    uint16_t num_scalars = 0;
    uint8_t grad_enabled = 0;
    // The name is a misnomer this byte is stuck with: it carries the whole
    // packed set of operation flags, not one of them.
    uint8_t inference_mode = 0;
    OpDepth depth{};
    // The tag of each scalar value, two bits for each, slot 0 in the low bits.
    uint16_t scalar_types = 0;
    // The data slots (DataSlots of crucible/Types.h): bit i is set when slot i
    // holds a data scalar.  Only the bits of the slots below the count can be
    // set.
    uint8_t data_slots = 0;
    // The writer writes zero here, and the loader reads nothing.
    ::fixy::FixedArray<uint8_t, 3> pad{};
};

struct LoadedTrace {
    // One row for each op, in the order of the ops: the ring entry, the
    // metadata start, the scope hash, the callsite hash, the depth and the
    // tail.  The columns have one count, the count of the ops.
    ::fixy::HeapColumns<TraceRing::Entry, MetaIndex, ScopeHash, CallsiteHash, OpDepth, OpTail> ops;

    // The metadata of each op, one run after the other.  The metadata start
    // of an op is the offset of its run in this array.
    ::fixy::HeapArray<TensorMeta> metas;

    // The tails of the ops, in the order of the ops.  The column of the tails
    // names each.
    ::fixy::HeapArray<ScalarTail> tails;

    uint32_t num_metas = 0;
};

// The reason that the loader refuses a trace file.
enum class TraceLoadError : uint8_t {
    // The file does not open.
    OpenFailed,
    // The size of the file does not read.
    SizeUnknown,
    // The file is shorter than its header.
    HeaderTruncated,
    // The file does not start with the magic CRTR.
    WrongMagic,
    // The version is not TRACE_FORMAT_VERSION and not TRACE_FORMAT_FIRST_VERSION.
    WrongVersion,
    // A count of the header is past its limit.
    CountPastLimit,
    // The records of the header counts do not fit in the file.
    CountPastFile,
    // A read ends before the bytes that the size of the file gives.
    ReadTruncated,
    // A read of the file gives an error of the kernel.
    ReadFailed,
    // A metadata record breaks a claim of its type.
    MetaCorrupt,
    // An op record breaks a claim of an entry (entry_is_well_formed of
    // crucible/ValidatedOp.h): a schema hash of zero, more inputs than
    // kMaxOpInputs or more outputs than kMaxOpOutputs, more scalars than the
    // inline slots, or a data slot past its count of scalars.
    OpCorrupt,
    // The metadata of an op runs past the metadata count.
    MetaRunPastCount,
    // A tail record breaks a claim of a tail (ScalarTail::is_well_formed),
    // names an op past the op count or out of order, or holds a value scalar of
    // an op whose entry holds no overflow digest.
    TailCorrupt,
    // The file ends inside the name table: before its count, or before a name
    // of its count.
    NameTableTruncated,
    // A name of the table has a length outside kSchemaNameLenRange.
    NameLengthPastLimit,
    // A byte follows the last name of the table.
    TrailingBytes,
    // A name of the table breaks a claim of sanitize_schema_name: its
    // schema hash is zero, or it holds a zero byte.
    NameCorrupt,
    // Two names of the table have one schema hash.  The writer writes each
    // hash one time.
    NameRepeated,
    // The schema table holds a different name of a hash of the trace.  The
    // load registers no name of the trace.
    NameCollision,
    // The schema table has no place for each new name of the trace.  The
    // load registers no name of the trace.
    NameTableFull,
    // The schema table is sealed, and the trace has names to register.
    NameTableSealed,
    // A name of the trace has a hash that the program reserves for a
    // different name (SchemaNameReserve).  The load registers no name of the
    // trace.
    NameReserved,
};

// The loader reads each field from the bytes of the file with no byte swap.
// The little-endian rule of the platform floor in foundation/Platform.h makes
// that read correct.

inline constexpr uint64_t TRACE_HEADER_BYTES = 16;

// The version of the format.  Version 2 has metadata records of 176 bytes,
// with a storage size of 64 bits.  Version 3 has op records of 88 bytes, with
// the nesting depth of each op.  Version 4 has the tag of each scalar value.
// Version 5 has the guard word of each op in the field of the shape hash: the
// depth, the counts, the tags, the strides, the element types and the scalars
// fold into it (compute_shape_hash of vessel/torch/entry_slots.h).  Version 6
// has a guard word that folds the rank, the layout, the negative and conjugate
// bits and the storage offset of each input (pack_tensor_word).  Version 7 has
// the data slots of each op, and a guard word that reads the tag of a data
// slot but not its value.  Version 8 has a guard word whose word of an input
// takes the element type as one byte (pack_tensor_word), so an input of the
// element type Undefined keeps its device, rank, layout and two bits.  A word
// of an earlier version compares with no live op.  Version 9 has the tails of
// the ops after the metadata records, and the digest slot of an op with a
// tail folds no value of the scalars of the tail.  Version 10 has a guard
// word that folds the length of each list argument of an op (ListShape of
// vessel/torch/entry_slots.h).  The kind byte of each scalar of a tail holds
// the role of the scalar, and the tail of an op with two or more lists holds
// their lengths.  Version 11 has a guard word whose word of an input takes an
// independent constant for each lane (crucible/DimHash.h), so two shapes with
// equal products have two words.  The writer writes this version.  The loader
// reads it and the first version (the first format), and it refuses each
// other version.
inline constexpr uint32_t TRACE_FORMAT_VERSION = 11;

// The bytes of one tail record, and of the count of the tails.
inline constexpr uint64_t TRACE_TAIL_BYTES = sizeof(ScalarTail);
inline constexpr uint64_t TRACE_TAIL_COUNT_BYTES = sizeof(uint32_t);

// The length of each metadata record.  A count whose records would not fit
// in the bytes that remain is refused before any array is sized from it.
inline constexpr uint64_t TRACE_META_BYTES = sizeof(TensorMeta);

// The first version of the format, and the lengths of its op records and its
// metadata records (the first format).
inline constexpr uint32_t TRACE_FORMAT_FIRST_VERSION = 1;
inline constexpr std::size_t TRACE_FIRST_OP_BYTES = 80;
inline constexpr std::size_t TRACE_FIRST_META_BYTES = 168;

// The magic at the start of each trace file.
inline constexpr ::fixy::FixedArray<std::byte, 4> TRACE_MAGIC{std::byte{'C'}, std::byte{'R'}, std::byte{'T'},
                                                              std::byte{'R'}};

// The gate of a load.  The load opens a file and reads it, and each of the
// two can wait on the file system, so the context owns IO and Block.  The
// load puts the arrays of the trace on the heap, so the context owns Alloc.
// A name registration spins in the write section of the table, so it owns Div.
template <class Ctx>
concept CtxFitsTraceLoad = ::foundation::effects::IsCtx<Ctx> && ::fixy::fs::CtxFitsFileMint<Ctx, ::fixy::fs::read_only>
                        && ::fixy::fs::CtxAdmitsFs<Ctx>
                        && ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::Alloc,
                                                               ::foundation::effects::Effect::Div>;

namespace detail {

// The bytes of the inline scalar values of an op record.
inline constexpr std::size_t kTraceScalarBlockBytes = sizeof(int64_t) * decltype(TraceOpRecord::scalar_values)::size();

// The Bytes bytes at the offset Offset of a record.  The bound of the
// template proves that they lie inside the record.
template <std::size_t Offset, std::size_t Bytes, std::size_t RecordBytes>
    requires(Bytes > 0 && Offset <= RecordBytes && Bytes <= RecordBytes - Offset)
[[nodiscard]] inline ::fixy::View<std::byte const, Bytes>
record_block_(::fixy::View<std::byte const, RecordBytes> record) noexcept {
    return record.template window_at<Offset, Bytes>();
}

// The field of the type Field at the offset Offset of a record: an integer, or
// the lanes of a list of them.  The bytes of the record and the platform are
// little-endian, so the bits of the lanes are the value.
template <class Field, std::size_t Offset, std::size_t RecordBytes>
    requires(Offset <= RecordBytes && sizeof(Field) <= RecordBytes - Offset)
[[nodiscard]] inline Field read_record_field_(::fixy::View<std::byte const, RecordBytes> record) noexcept {
    ::fixy::View<std::byte const, sizeof(Field)> const bytes = record_block_<Offset, sizeof(Field)>(record);
    if constexpr (std::is_integral_v<Field>) {
        return ::fixy::bit_cast<Field>(::fixy::read_word<::fixy::ByteOrder::little>(bytes));
    } else {
        ::fixy::FixedArray<std::byte, sizeof(Field)> image{};
        image.copy_from(bytes);
        return ::fixy::bit_cast<Field>(image);
    }
}

// The trace file, open for reading only, and its borrow.
using TraceFile = ::fixy::fs::FileOf<::fixy::fs::read_only>;
using TraceFileRef = ::fixy::fs::FileRef<TraceFile::rights>;

// Reads the bytes of buffer from the file.  A read that ends early gives
// ReadTruncated, and an error of the kernel gives ReadFailed.
template <CtxFitsTraceLoad Ctx, class Brand, std::size_t Extent>
[[nodiscard]] inline ::fixy::Result<::fixy::Unit, TraceLoadError>
read_exact_(Ctx const& io, TraceFileRef file, ::fixy::ViewMut<std::byte, Brand, Extent> buffer) noexcept {
    using Read = ::fixy::Result<::fixy::Unit, TraceLoadError>;
    const std::size_t wanted = buffer.size();
    return ::fixy::fs::read_full(io, file, std::move(buffer))
        .match(
            [wanted](std::size_t count) noexcept -> Read {
                if (count != wanted) return ::fixy::err(TraceLoadError::ReadTruncated);
                return ::fixy::Unit{};
            },
            [](::foundation::os::Errno error) noexcept -> Read {
                ::fixy::report(::fixy::Sink::Err, "load_trace: a read of the trace file failed (error {})\n",
                               ::foundation::os::error_number(error));
                return ::fixy::err(TraceLoadError::ReadFailed);
            });
}

// The row of one op of a loaded trace, in the order of the columns of
// LoadedTrace::ops.
using LoadedOpRow = ::fixy::Record<TraceRing::Entry, MetaIndex, ScopeHash, CallsiteHash, OpDepth>;

// The row of op i from its record: the ring entry, the metadata start, the
// scope hash, the callsite hash and the depth.  The decode moves meta_cursor
// past the tensors of the op.  An op that breaks a claim of an entry gives
// OpCorrupt, and an op whose metadata runs past num_metas gives
// MetaRunPastCount.  A record of the first version is the first
// TRACE_FIRST_OP_BYTES bytes of a record of today, so the op takes the depth
// 0, the tag 0 on each scalar slot and no data slot (the first format).
template <std::size_t RecordBytes>
    requires(RecordBytes == sizeof(TraceOpRecord) || RecordBytes == TRACE_FIRST_OP_BYTES)
[[nodiscard]] inline ::fixy::Result<LoadedOpRow, TraceLoadError>
decode_trace_op_(::fixy::View<std::byte const, RecordBytes> op_record, std::size_t i, uint32_t num_metas,
                 uint32_t& meta_cursor) noexcept {
    constexpr bool is_first_format = RecordBytes == TRACE_FIRST_OP_BYTES;
    TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{read_record_field_<uint64_t, offsetof(TraceOpRecord, schema_hash)>(op_record)};
    entry.shape_hash = ShapeHash{read_record_field_<uint64_t, offsetof(TraceOpRecord, shape_hash)>(op_record)};
    const auto num_inputs = read_record_field_<uint16_t, offsetof(TraceOpRecord, num_inputs)>(op_record);
    const auto num_outputs = read_record_field_<uint16_t, offsetof(TraceOpRecord, num_outputs)>(op_record);
    const auto num_scalars = read_record_field_<uint16_t, offsetof(TraceOpRecord, num_scalars)>(op_record);
    const auto grad_enabled = read_record_field_<uint8_t, offsetof(TraceOpRecord, grad_enabled)>(op_record);
    uint8_t data_bits = 0;
    uint16_t scalar_types = 0;
    OpDepth depth{};
    if constexpr (!is_first_format) {
        data_bits = read_record_field_<uint8_t, offsetof(TraceOpRecord, data_slots)>(op_record);
        scalar_types = read_record_field_<uint16_t, offsetof(TraceOpRecord, scalar_types)>(op_record);
        depth = OpDepth{read_record_field_<uint16_t, offsetof(TraceOpRecord, depth)>(op_record)};
    }
    // The word of the data slots and the count of the scalars must fit the
    // fields of an entry: no bit past the inline slots, and at most
    // kScalarSlots scalars.  So a count of 261 does not narrow to 5.  The
    // validator of an entry checks the other claims below.
    const bool fits_entry = num_scalars <= kScalarSlots
                         && DataSlots::from_bits(data_bits).match(
                             [&entry](DataSlots data) noexcept {
                                 entry.set_data_slots(data);
                                 return true;
                             },
                             [] noexcept { return false; });
    if (!fits_entry) [[unlikely]]
        return ::fixy::err(TraceLoadError::OpCorrupt);
    entry.num_inputs = num_inputs;
    entry.num_outputs = num_outputs;
    // The check above keeps the count at most kScalarSlots.
    entry.num_scalar_args = static_cast<uint8_t>(num_scalars);
    // The whole packed set of flags, despite the name of the field.  The
    // writers set only the four fields of the context there, and the byte of
    // the gradient mode holds 0 or 1 (OpFlags::from_record).  The tags hold
    // only the bits of the five slots.  A record of another pattern is not a
    // record that a writer produced.
    const auto stored_flags = read_record_field_<uint8_t, offsetof(TraceOpRecord, inference_mode)>(op_record);
    const bool has_flags = OpFlags::from_record(stored_flags, grad_enabled)
                               .match(
                                   [&entry](OpFlags flags) noexcept {
                                       entry.op_flags = flags;
                                       return true;
                                   },
                                   [](OpFlagsRefusal) noexcept { return false; });
    if (!has_flags) [[unlikely]]
        return ::fixy::err(TraceLoadError::OpCorrupt);
    // After the flags, because the tag of slot 4 is in op_flags.
    const bool has_tags = SlotTags::from_bits(scalar_types)
                              .match(
                                  [&entry](SlotTags tags) noexcept {
                                      entry.set_slot_tags(tags);
                                      return true;
                                  },
                                  [] noexcept { return false; });
    if (!has_tags) [[unlikely]]
        return ::fixy::err(TraceLoadError::OpCorrupt);
    uint16_t lane = 0;
    const auto scalar_block = record_block_<offsetof(TraceOpRecord, scalar_values), kTraceScalarBlockBytes>(op_record);
    using ScalarLane = ::fixy::Index<decltype(entry.scalar_values)::size()>;
    for (::fixy::View<std::byte const, sizeof(int64_t)> scalar : scalar_block.template chunks<sizeof(int64_t)>()) {
        if (lane == num_scalars) break;
        const int64_t value = read_record_field_<int64_t, 0>(scalar);
        entry.scalar_values.set(ScalarLane::check(lane).expect("the scalar block holds one chunk for each lane"),
                                value);
        ++lane;
    }
    // The entry passes the one validator of an entry from outside, as an
    // entry of the C entries does.  So the load admits no entry that the
    // trust ladder of the vessel refuses.
    if (!entry_is_well_formed(entry)) [[unlikely]]
        return ::fixy::err(TraceLoadError::OpCorrupt);

    // Widened before adding: two 16-bit counts sum past what 16 bits hold,
    // and the wrap would turn an operation claiming tens of thousands of
    // tensors into one claiming none.
    const uint32_t total_tensors = uint32_t{num_inputs} + uint32_t{num_outputs};
    MetaIndex meta_start = MetaIndex::none();
    if (total_tensors > 0) {
        // Every consumer reads this operation's metadata as a run starting
        // at the cursor, so a cursor that runs past the end of the array
        // is an out-of-bounds read driven by the file. Rejecting it here
        // means a loaded trace is always self-consistent.
        //
        // Written as a subtraction on the right rather than an addition on
        // the left so the sum cannot overflow. The subtraction cannot
        // underflow either, because the cursor never passes the count, and
        // it is this very check that keeps that true.
        if (total_tensors > num_metas - meta_cursor) [[unlikely]] {
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the metadata of op {} ({} tensors at the cursor {}) "
                           "runs past num_metas={}\n",
                           i, total_tensors, meta_cursor, num_metas);
            return ::fixy::err(TraceLoadError::MetaRunPastCount);
        }
        meta_start = MetaIndex{meta_cursor};
        meta_cursor += total_tensors;
    }

    return LoadedOpRow{
        entry, meta_start, ScopeHash{read_record_field_<uint64_t, offsetof(TraceOpRecord, scope_hash)>(op_record)},
        CallsiteHash{read_record_field_<uint64_t, offsetof(TraceOpRecord, callsite_hash)>(op_record)}, depth};
}

// The error of a load for a refusal of the schema table: a different name of
// a held hash, a table with no room for each new name, or a sealed table.
[[nodiscard]] inline TraceLoadError trace_refusal_error_(SchemaRegistration const& registration) noexcept {
    if (is_collision(registration)) return TraceLoadError::NameCollision;
    if (is_full(registration)) return TraceLoadError::NameTableFull;
    return TraceLoadError::NameTableSealed;
}

}  // namespace detail

// Builds one metadata record from its bytes through decode_tensor_meta, the
// checked door of TensorMeta.  A record whose bytes break a claim of its type
// is refused.  Each field is read as the integer of its width, so the bool
// is read as a byte.  The stored address is not read: it has no meaning in
// this process, so the data pointer keeps its null value and a later use of
// it fails loudly.
[[nodiscard]] inline ::fixy::Option<TensorMeta>
decode_trace_meta(::fixy::View<std::byte const, sizeof(TensorMeta)> raw) noexcept {
    using detail::read_record_field_;
    using Lanes = ::fixy::FixedArray<int64_t, kMaxTensorNDim>;
    UncheckedTensorMeta fields{};
    fields.sizes = read_record_field_<Lanes, offsetof(TensorMeta, sizes)>(raw);
    fields.strides = read_record_field_<Lanes, offsetof(TensorMeta, strides)>(raw);
    fields.ndim = read_record_field_<uint8_t, offsetof(TensorMeta, ndim)>(raw);
    fields.dtype = read_record_field_<int8_t, offsetof(TensorMeta, dtype)>(raw);
    fields.device_type = read_record_field_<int8_t, offsetof(TensorMeta, device_type)>(raw);
    fields.device_idx = read_record_field_<int8_t, offsetof(TensorMeta, device_idx)>(raw);
    fields.layout = read_record_field_<int8_t, offsetof(TensorMeta, layout)>(raw);
    fields.requires_grad = read_record_field_<uint8_t, offsetof(TensorMeta, requires_grad)>(raw);
    fields.flags = read_record_field_<uint8_t, offsetof(TensorMeta, flags)>(raw);
    fields.output_nr = read_record_field_<uint8_t, offsetof(TensorMeta, output_nr)>(raw);
    fields.storage_offset = read_record_field_<int64_t, offsetof(TensorMeta, storage_offset)>(raw);
    fields.version = read_record_field_<uint32_t, offsetof(TensorMeta, version)>(raw);
    fields.storage_nbytes = read_record_field_<uint64_t, offsetof(TensorMeta, storage_nbytes)>(raw);
    fields.grad_fn_hash = read_record_field_<uint64_t, offsetof(TensorMeta, grad_fn_hash)>(raw);
    return decode_tensor_meta(fields, ::fixy::Option<TensorDataKey>{::fixy::none});
}

namespace detail {

// The offsets of the fields of a metadata record of the first version (the
// first format).  They are fixed numbers, so a change of the layout of
// TensorMeta does not move them.
inline constexpr std::size_t kFirstMetaSizesAt = 0;
inline constexpr std::size_t kFirstMetaStridesAt = 64;
inline constexpr std::size_t kFirstMetaNdimAt = 136;
inline constexpr std::size_t kFirstMetaDtypeAt = 137;
inline constexpr std::size_t kFirstMetaDeviceTypeAt = 138;
inline constexpr std::size_t kFirstMetaDeviceIdxAt = 139;
inline constexpr std::size_t kFirstMetaLayoutAt = 140;
inline constexpr std::size_t kFirstMetaRequiresGradAt = 141;
inline constexpr std::size_t kFirstMetaFlagsAt = 142;
inline constexpr std::size_t kFirstMetaOutputNrAt = 143;
inline constexpr std::size_t kFirstMetaStorageOffsetAt = 144;
inline constexpr std::size_t kFirstMetaVersionAt = 152;
inline constexpr std::size_t kFirstMetaStorageBytesAt = 156;
inline constexpr std::size_t kFirstMetaGradFnHashAt = 160;

// Builds one metadata record of the first version through decode_tensor_meta,
// as decode_trace_meta builds a record of today.  The storage size has 32
// bits there.
[[nodiscard]] inline ::fixy::Option<TensorMeta>
decode_first_trace_meta_(::fixy::View<std::byte const, TRACE_FIRST_META_BYTES> raw) noexcept {
    using Lanes = ::fixy::FixedArray<int64_t, kMaxTensorNDim>;
    UncheckedTensorMeta fields{};
    fields.sizes = read_record_field_<Lanes, kFirstMetaSizesAt>(raw);
    fields.strides = read_record_field_<Lanes, kFirstMetaStridesAt>(raw);
    fields.ndim = read_record_field_<uint8_t, kFirstMetaNdimAt>(raw);
    fields.dtype = read_record_field_<int8_t, kFirstMetaDtypeAt>(raw);
    fields.device_type = read_record_field_<int8_t, kFirstMetaDeviceTypeAt>(raw);
    fields.device_idx = read_record_field_<int8_t, kFirstMetaDeviceIdxAt>(raw);
    fields.layout = read_record_field_<int8_t, kFirstMetaLayoutAt>(raw);
    fields.requires_grad = read_record_field_<uint8_t, kFirstMetaRequiresGradAt>(raw);
    fields.flags = read_record_field_<uint8_t, kFirstMetaFlagsAt>(raw);
    fields.output_nr = read_record_field_<uint8_t, kFirstMetaOutputNrAt>(raw);
    fields.storage_offset = read_record_field_<int64_t, kFirstMetaStorageOffsetAt>(raw);
    fields.version = read_record_field_<uint32_t, kFirstMetaVersionAt>(raw);
    fields.storage_nbytes = read_record_field_<uint32_t, kFirstMetaStorageBytesAt>(raw);
    fields.grad_fn_hash = read_record_field_<uint64_t, kFirstMetaGradFnHashAt>(raw);
    return decode_tensor_meta(fields, ::fixy::Option<TensorDataKey>{::fixy::none});
}

// One metadata record of the format of MetaBytes: of today, or of the first
// version.
template <std::size_t MetaBytes>
    requires(MetaBytes == TRACE_META_BYTES || MetaBytes == TRACE_FIRST_META_BYTES)
[[nodiscard]] inline ::fixy::Option<TensorMeta>
decode_meta_record_(::fixy::View<std::byte const, MetaBytes> raw) noexcept {
    if constexpr (MetaBytes == TRACE_META_BYTES) {
        return decode_trace_meta(raw);
    } else {
        return decode_first_trace_meta_(raw);
    }
}

// The bytes of the count of a name table, and of the hash and the length that
// start each name.
inline constexpr std::size_t kTraceNameCountBytes = sizeof(uint32_t);
inline constexpr std::size_t kTraceNameHeadBytes = sizeof(uint64_t) + sizeof(uint16_t);

// The most bytes of a name table: the count, the hash and the length of
// TRACE_NAMES_MAX names, and the characters of the names of the two schema
// tables.  Each table holds at most the bytes of its pool, each name with a
// zero that the file does not hold.  So each table that the writer writes
// fits, and the load sizes no buffer for a longer file.
inline constexpr uint64_t kTraceNameTableMaxBytes =
    kTraceNameCountBytes + uint64_t{TRACE_NAMES_MAX} * kTraceNameHeadBytes + uint64_t{SCHEMA_TABLE_POOL_BYTES.raw()}
    + uint64_t{LATE_SCHEMA_TABLE_POOL_BYTES.raw()};

// One name of a name table: its schema hash and its characters.
struct TraceName {
    SchemaHash hash{};
    ::fixy::View<std::byte const> characters{};
};

// The first name of rest, and rest moves past it.  A rest that ends before
// the head or the characters of the name gives NameTableTruncated, and a
// length outside kSchemaNameLenRange gives NameLengthPastLimit.  Complexity:
// constant.
[[nodiscard]] inline ::fixy::Result<TraceName, TraceLoadError>
take_trace_name_(::fixy::View<std::byte const>& rest) noexcept {
    CRUCIBLE_LET_ELSE(head, rest.template window<kTraceNameHeadBytes>(0),
                      ::fixy::err(TraceLoadError::NameTableTruncated));
    const auto raw_length = read_record_field_<uint16_t, sizeof(uint64_t)>(head);
    if (!kSchemaNameLenRange(raw_length)) return ::fixy::err(TraceLoadError::NameLengthPastLimit);
    const std::size_t length = ::fixy::mint_refined<kSchemaNameLenRange>(raw_length).value();
    const std::size_t after = kTraceNameHeadBytes + length;
    CRUCIBLE_LET_ELSE(characters, rest.window(kTraceNameHeadBytes, length),
                      ::fixy::err(TraceLoadError::NameTableTruncated));
    CRUCIBLE_LET_ELSE(after_name, rest.window(after, rest.size() - after),
                      ::fixy::err(TraceLoadError::NameTableTruncated));
    rest = after_name;
    return TraceName{.hash = SchemaHash{read_record_field_<uint64_t, 0>(head)}, .characters = characters};
}

// The characters of a name of the table as a text from outside the program,
// in place in the image of the file: the text borrows the image, and no
// buffer holds a copy.  take_trace_name_ keeps the length at most
// SCHEMA_NAME_MAX.  Complexity: constant.
[[nodiscard]] inline ::fixy::Tagged<::fixy::TextView, ::fixy::tags::source::External>
trace_name_text_(TraceName const& name) noexcept {
    return ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::mint_text_of_bytes(name.characters));
}

// The error of a load for a refusal of sanitize_schema_name.  take_trace_name_
// refuses an empty name and a long name first, with NameLengthPastLimit.
[[nodiscard]] constexpr TraceLoadError trace_name_error_(SchemaNameError error) noexcept {
    switch (error) {
        case SchemaNameError::empty:
        case SchemaNameError::too_long:
            return TraceLoadError::NameLengthPastLimit;
        case SchemaNameError::zero_hash:
        case SchemaNameError::holds_zero:
            return TraceLoadError::NameCorrupt;
        default:
            ::fixy::unreachable();
    }
}

// The refusal of one name of the table, or no value.  The name passes
// sanitize_schema_name, the one validator of a schema name from outside.  The
// test of a repeated hash reads the whole table (has_repeated_hash_).
// Complexity: the length of the name.
[[nodiscard]] inline ::fixy::Option<TraceLoadError> check_trace_name_(TraceName const& name) noexcept {
    return sanitize_schema_name(name.hash, trace_name_text_(name))
        .match([](SanitizedSchemaName) noexcept { return ::fixy::Option<TraceLoadError>{}; },
               [](SchemaNameError error) noexcept { return ::fixy::some(trace_name_error_(error)); });
}

// The hashes of the names of a table, as the keys of the radix sort of the
// base.  A table holds up to TRACE_NAMES_MAX names, more hashes than a frame
// of the stack holds, so the hashes live on the heap.
using TraceNameHashes = ::fixy::HeapArray<uint64_t>;

// The hashes of the first count names of names, which the check of the image
// read before.  Complexity: O(count).
[[nodiscard]] inline TraceNameHashes trace_name_hashes_(::foundation::effects::Alloc allocation,
                                                        ::fixy::View<std::byte const> names,
                                                        ::fixy::HeapCount<uint64_t> count) noexcept {
    return ::fixy::mint_heap_array_written<uint64_t>(
        allocation, count, [names, count](::fixy::WriteLease<uint64_t>& lease) noexcept {
            ::fixy::View<std::byte const> rest = names;
            for (std::size_t index = 0; index < count.raw(); ++index) {
                lease.put(take_trace_name_(rest).expect("the check read each name of the count").hash.raw());
            }
        });
}

// True when two of the hashes are equal.  The stable sort of the base orders
// the hashes by the radix sort of their eight bytes, and a scan compares each
// hash with the next one.  The room of the sort comes from the allocation
// capability, as the hashes do.  The order of the result of the sort is a
// function of the hashes alone, so the answer has no freedom.  Complexity:
// O(n) for n hashes, with at most eight passes of the sort, where the old
// test of each name against each name before it made n * (n - 1) / 2
// compares.
[[nodiscard]] inline bool has_repeated_hash_(::foundation::effects::Alloc allocation, TraceNameHashes hashes) noexcept {
    TraceNameHashes scratch = ::fixy::mint_heap_array(allocation, ::fixy::HeapCount<uint64_t>::of(hashes), uint64_t{0});
    hashes = ::fixy::with_mut(std::move(hashes), [&scratch](auto run) noexcept {
        scratch = ::fixy::with_mut(std::move(scratch), [&run](auto room) noexcept {
            const bool is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(room)).is_ok();
            CRUCIBLE_FATAL_INVARIANT(is_sorted);
        });
    });
    uint64_t previous = 0;
    bool is_first = true;
    for (const uint64_t hash : hashes) {
        if (!is_first && hash == previous) return true;
        previous = hash;
        is_first = false;
    }
    return false;
}

// The report of a refusal of the name table, with the offset in the image of
// the start of the table.
[[gnu::cold, gnu::noinline]] inline void report_name_table_(TraceLoadError error, uint64_t table_at) noexcept {
    switch (error) {
        case TraceLoadError::NameTableTruncated:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the file ends inside the name table at the offset {}, so the file is cut\n",
                           table_at);
            return;
        case TraceLoadError::NameLengthPastLimit:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: a name of the table at the offset {} has a length outside [{}, {}]\n", table_at,
                           SCHEMA_NAME_LEN_MIN, SCHEMA_NAME_LEN_MAX);
            return;
        case TraceLoadError::TrailingBytes:
            ::fixy::report(::fixy::Sink::Err, "load_trace: bytes follow the last name of the table at the offset {}\n",
                           table_at);
            return;
        case TraceLoadError::CountPastLimit:
            ::fixy::report(::fixy::Sink::Err, "load_trace: the name table at the offset {} counts more than {} names\n",
                           table_at, TRACE_NAMES_MAX);
            return;
        case TraceLoadError::NameCorrupt:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: a name of the table at the offset {} has the schema hash zero or holds a zero "
                           "byte\n",
                           table_at);
            return;
        case TraceLoadError::NameRepeated:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: two names of the table at the offset {} have one schema hash\n", table_at);
            return;
        // An error of another step is no fault of the name table, and the
        // report of that step names it.
        case TraceLoadError::OpenFailed:
        case TraceLoadError::SizeUnknown:
        case TraceLoadError::HeaderTruncated:
        case TraceLoadError::WrongMagic:
        case TraceLoadError::WrongVersion:
        case TraceLoadError::CountPastFile:
        case TraceLoadError::ReadTruncated:
        case TraceLoadError::ReadFailed:
        case TraceLoadError::MetaCorrupt:
        case TraceLoadError::OpCorrupt:
        case TraceLoadError::MetaRunPastCount:
        case TraceLoadError::TailCorrupt:
        case TraceLoadError::NameCollision:
        case TraceLoadError::NameTableFull:
        case TraceLoadError::NameTableSealed:
        case TraceLoadError::NameReserved:
        default:
            return;
    }
}

// The refusal of the name table: the report of error with the offset of the
// table, and error for the Result of the check.
[[nodiscard]] inline TraceLoadError refuse_name_table_(TraceLoadError error, uint64_t table_at) noexcept {
    report_name_table_(error, table_at);
    return error;
}

// The refusal of an image that ends inside its header: the report, and the
// error for the Result of the check.
[[gnu::cold, gnu::noinline]] [[nodiscard]] inline TraceLoadError refuse_truncated_header_() noexcept {
    ::fixy::report(::fixy::Sink::Err, "load_trace: the header of the trace file is truncated\n");
    return TraceLoadError::HeaderTruncated;
}

}  // namespace detail

// The format of a trace file: the format of today, or the first format (the
// first format).
enum class TraceFormat : uint8_t {
    current,
    first,
};

// A header that check() accepted (the load door): the magic CRTR, a version
// that the loader reads, and counts inside their gates.  Only check() makes
// one.
class CheckedTraceHeader {
public:
    // Checks the bytes of a header: the magic, the version, and each count
    // against its gate.  It gives a Result of a CheckedTraceHeader or of the
    // TraceLoadError.  The return type is deduced, because a Result of the
    // class needs the complete class.  Complexity: constant.
    [[nodiscard]] static auto check(::fixy::View<std::byte const, TRACE_HEADER_BYTES> header) noexcept;

    [[nodiscard]] TraceFormat format() const noexcept { return format_; }
    [[nodiscard]] uint32_t num_ops() const noexcept { return num_ops_; }
    [[nodiscard]] uint32_t num_metas() const noexcept { return num_metas_; }

    // The bytes of one op record and of one metadata record of the format.
    [[nodiscard]] uint64_t op_record_bytes() const noexcept {
        return format_ == TraceFormat::first ? TRACE_FIRST_OP_BYTES : sizeof(TraceOpRecord);
    }
    [[nodiscard]] uint64_t meta_record_bytes() const noexcept {
        return format_ == TraceFormat::first ? TRACE_FIRST_META_BYTES : TRACE_META_BYTES;
    }

    // The offset past the records of the counts: the header, then the op
    // records and the metadata records.  The tails start there in the format
    // of today, and the name table starts there in the first format.  The
    // gates of the counts keep the sum below 2^33, so it does not wrap.
    [[nodiscard]] uint64_t records_end() const noexcept {
        return TRACE_HEADER_BYTES + uint64_t{num_ops_} * op_record_bytes() + uint64_t{num_metas_} * meta_record_bytes();
    }

    // The most bytes of the tails: the count, and one tail for each op.  The
    // first format has no tails.
    [[nodiscard]] uint64_t tail_bytes_max() const noexcept {
        return format_ == TraceFormat::first ? 0 : TRACE_TAIL_COUNT_BYTES + uint64_t{num_ops_} * TRACE_TAIL_BYTES;
    }

private:
    // The image holds a copy of its checked header.
    friend class CheckedTraceImage;

    CheckedTraceHeader() noexcept = default;

    TraceFormat format_ = TraceFormat::current;
    uint32_t num_ops_ = 0;
    uint32_t num_metas_ = 0;
};

inline auto CheckedTraceHeader::check(::fixy::View<std::byte const, TRACE_HEADER_BYTES> header) noexcept {
    using detail::read_record_field_;
    using Checked = ::fixy::Result<CheckedTraceHeader, TraceLoadError>;
    if (!::fixy::equal(detail::record_block_<0, TRACE_MAGIC.size()>(header), TRACE_MAGIC.view())) {
        ::fixy::report(::fixy::Sink::Err, "load_trace: the trace file does not start with the magic CRTR\n");
        return Checked{::fixy::err(TraceLoadError::WrongMagic)};
    }
    const auto version = read_record_field_<uint32_t, 4>(header);
    if (version != TRACE_FORMAT_VERSION && version != TRACE_FORMAT_FIRST_VERSION) {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: the trace file has the version {}, and the loader reads {} and {}\n", version,
                       TRACE_FORMAT_VERSION, TRACE_FORMAT_FIRST_VERSION);
        return Checked{::fixy::err(TraceLoadError::WrongVersion)};
    }
    const auto raw_num_ops = read_record_field_<uint32_t, 8>(header);
    const auto raw_num_metas = read_record_field_<uint32_t, 12>(header);
    if (!kTraceNumOpsBound(raw_num_ops) || !kTraceNumMetasBound(raw_num_metas)) {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: the header counts are past their limits (num_ops={} num_metas={})\n", raw_num_ops,
                       raw_num_metas);
        return Checked{::fixy::err(TraceLoadError::CountPastLimit)};
    }
    // The test above refuses an out-of-range count with a message.  The header
    // then takes each count only through the mint of its gate.
    CheckedTraceHeader checked{};
    checked.format_ = version == TRACE_FORMAT_FIRST_VERSION ? TraceFormat::first : TraceFormat::current;
    checked.num_ops_ = ::fixy::mint_refined<kTraceNumOpsBound>(raw_num_ops).value();
    checked.num_metas_ = ::fixy::mint_refined<kTraceNumMetasBound>(raw_num_metas).value();
    return Checked{checked};
}

// An image of a trace file that check() accepted (the load door): a checked
// header, the records of its counts, and a name table that holds the names of
// its count and ends at the end of the image.  It borrows the bytes of the
// image, so it must not outlive them.  Only check() makes one.
class CheckedTraceImage {
public:
    // Checks an image whose first bytes are the checked header.  Records of
    // the counts that do not fit give CountPastFile.  A name count past
    // kTraceNumNamesBound gives CountPastLimit.  The errors of the names are
    // those of the table (TraceLoadError).  It gives a Result of a
    // CheckedTraceImage or of the TraceLoadError, with a deduced return type,
    // as CheckedTraceHeader::check.  The test of a repeated hash keeps the
    // hashes of the names on the heap, through the allocation capability.
    // Complexity: linear in the bytes of the names, and linear in the count of
    // the names for the test of a repeated hash (has_repeated_hash_).  The
    // count is at most TRACE_NAMES_MAX.
    [[nodiscard]] static auto check(CheckedTraceHeader const& header, ::fixy::View<std::byte const> image,
                                    ::foundation::effects::Alloc allocation) noexcept;

    // Checks a whole image: its header, then the rest.  An image shorter than
    // a header gives HeaderTruncated.
    [[nodiscard]] static auto check(::fixy::View<std::byte const> image,
                                    ::foundation::effects::Alloc allocation) noexcept;

    [[nodiscard]] CheckedTraceHeader const& header() const noexcept { return header_; }

    // The op records and the metadata records, each of the length of its
    // format times its count.
    [[nodiscard]] ::fixy::View<std::byte const> op_records() const noexcept { return op_records_; }
    [[nodiscard]] ::fixy::View<std::byte const> meta_records() const noexcept { return meta_records_; }

    // The tail records, TRACE_TAIL_BYTES each.  An image of the first format
    // has none.
    [[nodiscard]] ::fixy::View<std::byte const> tail_records() const noexcept { return tail_records_; }

    // The names of the table, after its count, and the count.  The names end
    // at the end of the image.
    [[nodiscard]] ::fixy::View<std::byte const> names() const noexcept { return names_; }
    [[nodiscard]] uint32_t num_names() const noexcept { return num_names_; }

private:
    CheckedTraceImage() noexcept = default;

    CheckedTraceHeader header_ = CheckedTraceHeader{};
    ::fixy::View<std::byte const> op_records_{};
    ::fixy::View<std::byte const> meta_records_{};
    ::fixy::View<std::byte const> tail_records_{};
    ::fixy::View<std::byte const> names_{};
    uint32_t num_names_ = 0;
};

inline auto CheckedTraceImage::check(CheckedTraceHeader const& header, ::fixy::View<std::byte const> image,
                                     ::foundation::effects::Alloc allocation) noexcept {
    using Checked = ::fixy::Result<CheckedTraceImage, TraceLoadError>;
    const uint64_t records_end = header.records_end();
    if (records_end > image.size()) {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: the header counts do not fit in the file "
                       "(num_ops={} num_metas={}, {} bytes in the file)\n",
                       header.num_ops(), header.num_metas(), image.size());
        return Checked{::fixy::err(TraceLoadError::CountPastFile)};
    }
    CheckedTraceImage checked{};
    checked.header_ = header;
    const std::size_t op_bytes = header.num_ops() * header.op_record_bytes();
    // The header check holds the records of the counts before records_end,
    // and the test above holds records_end inside the image, so each window
    // fits.  The windows of data from the file stay total: a window that does
    // not fit gives the error of a count past the file.
    CRUCIBLE_LET_ELSE(op_records, image.window(TRACE_HEADER_BYTES, op_bytes),
                      Checked{::fixy::err(TraceLoadError::CountPastFile)});
    CRUCIBLE_LET_ELSE(meta_records,
                      image.window(TRACE_HEADER_BYTES + op_bytes, records_end - TRACE_HEADER_BYTES - op_bytes),
                      Checked{::fixy::err(TraceLoadError::CountPastFile)});
    checked.op_records_ = op_records;
    checked.meta_records_ = meta_records;
    // The tails: a count of at most the op count, and the records of the
    // count.  A file that ends before them gives CountPastFile.
    uint64_t table_at = records_end;
    if (header.format() == TraceFormat::current) {
        CRUCIBLE_LET_ELSE(count_field, image.template window<TRACE_TAIL_COUNT_BYTES>(records_end),
                          Checked{::fixy::err(TraceLoadError::CountPastFile)});
        const uint32_t num_tails = detail::read_record_field_<uint32_t, 0>(count_field);
        if (num_tails > header.num_ops()) {
            ::fixy::report(::fixy::Sink::Err, "load_trace: the file counts {} tails for {} ops\n", num_tails,
                           header.num_ops());
            return Checked{::fixy::err(TraceLoadError::CountPastLimit)};
        }
        CRUCIBLE_LET_ELSE(tail_records,
                          image.window(records_end + TRACE_TAIL_COUNT_BYTES, uint64_t{num_tails} * TRACE_TAIL_BYTES),
                          Checked{::fixy::err(TraceLoadError::CountPastFile)});
        checked.tail_records_ = tail_records;
        table_at = records_end + TRACE_TAIL_COUNT_BYTES + uint64_t{num_tails} * TRACE_TAIL_BYTES;
    }
    CRUCIBLE_LET_ELSE(table, image.window(table_at, image.size() - table_at),
                      Checked{::fixy::err(TraceLoadError::CountPastFile)});
    CRUCIBLE_LET_ELSE(count_field, table.template window<detail::kTraceNameCountBytes>(0),
                      Checked{::fixy::err(detail::refuse_name_table_(TraceLoadError::NameTableTruncated, table_at))});
    const auto raw_num_names = detail::read_record_field_<uint32_t, 0>(count_field);
    if (!kTraceNumNamesBound(raw_num_names)) {
        detail::report_name_table_(TraceLoadError::CountPastLimit, table_at);
        return Checked{::fixy::err(TraceLoadError::CountPastLimit)};
    }
    checked.num_names_ = ::fixy::mint_refined<kTraceNumNamesBound>(raw_num_names).value();
    CRUCIBLE_LET_ELSE(names, table.window(detail::kTraceNameCountBytes, table.size() - detail::kTraceNameCountBytes),
                      Checked{::fixy::err(detail::refuse_name_table_(TraceLoadError::NameTableTruncated, table_at))});
    checked.names_ = names;
    // The first refusal of a name, and the count of the names before it.
    ::fixy::View<std::byte const> rest = checked.names_;
    ::fixy::Option<TraceLoadError> refusal = ::fixy::none;
    std::size_t passed = 0;
    for (uint32_t index = 0; index < checked.num_names_ && refusal.is_none(); ++index) {
        refusal = detail::take_trace_name_(rest).match(
            [](detail::TraceName name) noexcept { return detail::check_trace_name_(name); },
            [](TraceLoadError error) noexcept { return ::fixy::some(error); });
        if (refusal.is_none()) ++passed;
    }
    // The hashes of the names that passed.  Each of them comes before the
    // first refusal of a name in the file, so a repeated hash among them is
    // the first refusal in the order of the file.
    if (detail::has_repeated_hash_(
            allocation,
            detail::trace_name_hashes_(allocation, checked.names_,
                                       ::fixy::HeapCount<uint64_t>::expect_fits(
                                           passed, "the names of a checked image are fewer than a layout holds"))))
        refusal = ::fixy::some(TraceLoadError::NameRepeated);
    if (refusal.is_some()) {
        const TraceLoadError error = std::move(refusal).value_or(TraceLoadError::NameTableTruncated);
        detail::report_name_table_(error, table_at);
        return Checked{::fixy::err(error)};
    }
    if (rest.size() != 0) {
        detail::report_name_table_(TraceLoadError::TrailingBytes, table_at);
        return Checked{::fixy::err(TraceLoadError::TrailingBytes)};
    }
    return Checked{checked};
}

inline auto CheckedTraceImage::check(::fixy::View<std::byte const> image,
                                     ::foundation::effects::Alloc allocation) noexcept {
    using Checked = ::fixy::Result<CheckedTraceImage, TraceLoadError>;
    CRUCIBLE_LET_ELSE(header_bytes, image.template window<TRACE_HEADER_BYTES>(0),
                      Checked{::fixy::err(detail::refuse_truncated_header_())});
    const ::fixy::Result<CheckedTraceHeader, TraceLoadError> header = CheckedTraceHeader::check(header_bytes);
    return header.match(
        [image, allocation](CheckedTraceHeader const& checked_header) noexcept {
            return check(checked_header, image, allocation);
        },
        [](TraceLoadError error) noexcept { return Checked{::fixy::err(error)}; });
}

namespace detail {

// Decodes the op records and then the metadata records of a checked image of
// the format of OpBytes and MetaBytes into trace, whose metadata array holds
// the count of the image.  The first refusal of a record ends the decode.
// The op records come from the file, so the decode checks each one at this
// boundary, in each build, one time.  The columns of the ops start in a local
// as constant rows, one row for each record of the image.  One pass decodes
// each record and writes its row as parts (set_row), because the decode
// computes the parts of a row together, with one cursor over the metadata.
// trace takes the columns after the last record of the two kinds, so a
// refused image leaves the columns of trace with no row: the local ends with
// the refusal, and no owner outside it holds a part of the rows.
// Complexity: linear in the records, with one decode of each op record.
template <std::size_t OpBytes, std::size_t MetaBytes>
[[nodiscard]] inline ::fixy::Result<::fixy::Unit, TraceLoadError>
decode_trace_records_(::foundation::effects::Alloc allocation, CheckedTraceImage const& image,
                      LoadedTrace& trace) noexcept {
    auto columns = ::fixy::mint_heap_columns(
        allocation, ::fixy::ElementCount{image.op_records().size() / OpBytes},
        [](std::size_t /*position*/) noexcept { return TraceRing::Entry{}; },
        [](std::size_t /*position*/) noexcept { return MetaIndex::none(); },
        [](std::size_t /*position*/) noexcept { return ScopeHash{}; },
        [](std::size_t /*position*/) noexcept { return CallsiteHash{}; },
        [](std::size_t /*position*/) noexcept { return OpDepth{}; },
        [](std::size_t /*position*/) noexcept { return OpTail{}; });
    // The tails first: each passes the test of a tail, and names an op of the
    // file after the op of the tail before it.  The op of a tail holds its op
    // index in the field of the position of the op.
    const std::size_t num_tails = image.tail_records().size() / TRACE_TAIL_BYTES;
    bool are_tails_well_formed = true;
    uint64_t next_op = 0;
    ::fixy::HeapArray<ScalarTail> tails = ::fixy::mint_heap_array_with<ScalarTail>(
        allocation, ::fixy::HeapCount<ScalarTail>::expect_fits(num_tails, "the tails of a checked image fit a layout"),
        [&image, &are_tails_well_formed, &next_op,
         num_ops = image.header().num_ops()](std::size_t index) noexcept -> ScalarTail {
            const auto raw = image.tail_records()
                                 .template window<TRACE_TAIL_BYTES>(index * TRACE_TAIL_BYTES)
                                 .expect("the check of the image holds each tail of its count");
            ::fixy::FixedArray<std::byte, TRACE_TAIL_BYTES> bytes{};
            bytes.copy_from(raw);
            // The decode refuses a tag that names no ScalarType2.
            ::fixy::Option<ScalarTail> decoded = ::fixy::decode<ScalarTail>(bytes);
            const bool is_decoded = decoded.is_some();
            const ScalarTail tail = std::move(decoded).value_or(ScalarTail{});
            const uint64_t op = ::fixy::bit_cast<uint64_t>(tail.trace_position());
            are_tails_well_formed = are_tails_well_formed && is_decoded && tail.is_well_formed() && !tail.empty()
                                 && op >= next_op && op < num_ops;
            next_op = op + 1;
            return tail;
        });
    if (!are_tails_well_formed) [[unlikely]] {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: a tail record breaks a claim of a tail, so the trace is corrupt\n");
        return ::fixy::err(TraceLoadError::TailCorrupt);
    }
    uint32_t meta_cursor = 0;
    std::size_t position = 0;
    uint32_t tail_cursor = 0;
    for (const ::fixy::View<std::byte const, OpBytes> op_record : image.op_records().template chunks<OpBytes>()) {
        CRUCIBLE_TRY(row, decode_trace_op_<OpBytes>(op_record, position, trace.num_metas, meta_cursor));
        // The op of the next tail, when the tail is of this op.  Only an
        // entry that holds the overflow digest in its last slot has a tail
        // with a value scalar.  A tail of list lengths, or of the count of the
        // tensors with no record, can be of an op with fewer scalars.
        OpTail op_tail{};
        bool has_tail = false;
        bool needs_digest = false;
        for (const auto next_tail : tails.view().get(tail_cursor)) {
            has_tail = ::fixy::bit_cast<uint64_t>(next_tail->trace_position()) == position;
            needs_digest = has_tail && next_tail->has_value_scalar();
        }
        if (has_tail) {
            if (needs_digest && row.at(::fixy::index<0>()).num_scalar_args != kScalarSlots) [[unlikely]] {
                ::fixy::report(::fixy::Sink::Err,
                               "load_trace: the op {} has a scalar in its tail and no overflow digest, so the trace "
                               "is corrupt\n",
                               position);
                return ::fixy::err(TraceLoadError::TailCorrupt);
            }
            op_tail = OpTail::at(tail_cursor);
            ++tail_cursor;
        }
        columns.set_row(position, row.at(::fixy::index<0>()), row.at(::fixy::index<1>()), row.at(::fixy::index<2>()),
                        row.at(::fixy::index<3>()), row.at(::fixy::index<4>()), op_tail);
        ++position;
    }
    trace.tails = std::move(tails);
    // Each record goes through the checked door of TensorMeta, so no byte of
    // the file reaches a TensorMeta unchecked.
    uint32_t index = 0;
    for (const ::fixy::View<std::byte const, MetaBytes> raw : image.meta_records().template chunks<MetaBytes>()) {
        const ::fixy::Option<TensorMeta> meta = decode_meta_record_<MetaBytes>(raw);
        if (meta.is_none()) [[unlikely]] {
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the metadata record {} breaks a claim of its type, so the trace is corrupt\n",
                           index);
            return ::fixy::err(TraceLoadError::MetaCorrupt);
        }
        for (const TensorMeta& decoded : meta) {
            trace.metas.set(index, decoded);
        }
        ++index;
    }
    trace.ops = std::move(columns);
    return ::fixy::Unit{};
}

// The report of a load of image that the schema table refused for the reason
// error.  The load registers no name of the trace.
[[gnu::cold, gnu::noinline]] inline void report_name_refusal_(TraceLoadError error,
                                                              CheckedTraceImage const& image) noexcept {
    switch (error) {
        case TraceLoadError::NameCollision:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the schema table holds a different name of a schema hash of the trace, so "
                           "the load refuses the trace and registers none of its {} names\n",
                           image.num_names());
            return;
        case TraceLoadError::NameTableFull:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the schema table takes at most {} names and {} bytes of names from outside, "
                           "and it has no place for each new name of the trace, so the load refuses the trace and "
                           "registers none of its {} names\n",
                           SCHEMA_TABLE_CAP - SchemaTable::kInternalRoomNames,
                           SchemaTable::kPoolBytes.raw() - SchemaTable::kInternalRoomBytes.raw(), image.num_names());
            return;
        case TraceLoadError::NameTableSealed:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: the schema table is sealed, so the load refuses the trace and registers none "
                           "of its {} names\n",
                           image.num_names());
            return;
        case TraceLoadError::NameReserved:
            ::fixy::report(::fixy::Sink::Err,
                           "load_trace: a name of the trace has a schema hash that the program reserves for a "
                           "different name, so the load refuses the trace and registers none of its {} names\n",
                           image.num_names());
            return;
        // An error of another step is no refusal of the schema table, and
        // the report of that step names it.
        case TraceLoadError::OpenFailed:
        case TraceLoadError::SizeUnknown:
        case TraceLoadError::HeaderTruncated:
        case TraceLoadError::WrongMagic:
        case TraceLoadError::WrongVersion:
        case TraceLoadError::CountPastLimit:
        case TraceLoadError::CountPastFile:
        case TraceLoadError::ReadTruncated:
        case TraceLoadError::ReadFailed:
        case TraceLoadError::MetaCorrupt:
        case TraceLoadError::OpCorrupt:
        case TraceLoadError::MetaRunPastCount:
        case TraceLoadError::TailCorrupt:
        case TraceLoadError::NameTableTruncated:
        case TraceLoadError::NameLengthPastLimit:
        case TraceLoadError::TrailingBytes:
        case TraceLoadError::NameCorrupt:
        case TraceLoadError::NameRepeated:
        default:
            return;
    }
}

}  // namespace detail

// Writer
//   The encoders below put each field of a record at the offset that the
//   loader reads it from, as the integer of its width.  So the writer of a
//   trace and the loader agree field by field.

namespace detail {

// Puts the bytes of value at the offset Offset of a record.  The inverse of
// read_record_field_: the bytes and the platform are little-endian.  The
// record lends its run to the write of the field, and the caller keeps the
// record for the next field.
template <std::size_t Offset, class Field, class Brand, std::size_t RecordBytes>
    requires(Offset <= RecordBytes && sizeof(Field) <= RecordBytes - Offset)
inline void write_record_field_(::fixy::ViewMut<std::byte, Brand, RecordBytes>& record, Field const& value) noexcept {
    record = ::fixy::reborrow(std::move(record), [&value](auto lent) noexcept {
        const auto image = ::fixy::bit_cast<::fixy::FixedArray<std::byte, sizeof(Field)>>(value);
        ::fixy::copy(::fixy::take_window_at<Offset, sizeof(Field)>(std::move(lent)), image.view());
    });
}

// The lanes of a block of sizes or strides, as the array that a record holds.
[[nodiscard]] inline ::fixy::FixedArray<int64_t, kMaxTensorNDim> record_lanes_(TensorDimArray const& block) noexcept {
    ::fixy::FixedArray<int64_t, kMaxTensorNDim> lanes{};
    lanes.copy_from(block.lanes());
    return lanes;
}

}  // namespace detail

// The header of a trace of num_ops ops and num_metas metadata records.
[[nodiscard]] inline ::fixy::FixedArray<std::byte, TRACE_HEADER_BYTES>
encode_trace_header(uint32_t num_ops, uint32_t num_metas) noexcept {
    using detail::write_record_field_;
    return ::fixy::build_fixed_array<std::byte, TRACE_HEADER_BYTES>([num_ops, num_metas](auto run) noexcept {
        write_record_field_<0>(run, TRACE_MAGIC);
        write_record_field_<4>(run, TRACE_FORMAT_VERSION);
        write_record_field_<8>(run, num_ops);
        write_record_field_<12>(run, num_metas);
    });
}

// The bytes of one op record, at the offsets of TraceOpRecord.
[[nodiscard]] inline ::fixy::FixedArray<std::byte, sizeof(TraceOpRecord)>
encode_trace_op(TraceOpRecord const& record) noexcept {
    using detail::write_record_field_;
    return ::fixy::build_fixed_array<std::byte, sizeof(TraceOpRecord)>([&record](auto run) noexcept {
        write_record_field_<offsetof(TraceOpRecord, schema_hash)>(run, record.schema_hash.raw());
        write_record_field_<offsetof(TraceOpRecord, shape_hash)>(run, record.shape_hash.raw());
        write_record_field_<offsetof(TraceOpRecord, scope_hash)>(run, record.scope_hash.raw());
        write_record_field_<offsetof(TraceOpRecord, callsite_hash)>(run, record.callsite_hash.raw());
        write_record_field_<offsetof(TraceOpRecord, scalar_values)>(run, record.scalar_values);
        write_record_field_<offsetof(TraceOpRecord, num_inputs)>(run, record.num_inputs);
        write_record_field_<offsetof(TraceOpRecord, num_outputs)>(run, record.num_outputs);
        write_record_field_<offsetof(TraceOpRecord, num_scalars)>(run, record.num_scalars);
        write_record_field_<offsetof(TraceOpRecord, grad_enabled)>(run, record.grad_enabled);
        write_record_field_<offsetof(TraceOpRecord, inference_mode)>(run, record.inference_mode);
        write_record_field_<offsetof(TraceOpRecord, depth)>(run, record.depth.raw());
        write_record_field_<offsetof(TraceOpRecord, scalar_types)>(run, record.scalar_types);
        write_record_field_<offsetof(TraceOpRecord, data_slots)>(run, record.data_slots);
    });
}

// The bytes of one metadata record, at the offsets of TensorMeta.  The data
// pointer is an address of this process, so the record holds zero there, as
// the image of Serialize.h does, and decode_trace_meta does not read it.  The
// bytes of the pad hold zero too.  So two exports of one computation in two
// runs give the same bytes.
[[nodiscard]] inline ::fixy::FixedArray<std::byte, TRACE_META_BYTES>
encode_trace_meta(TensorMeta const& meta) noexcept {
    using detail::record_lanes_;
    using detail::write_record_field_;
    return ::fixy::build_fixed_array<std::byte, TRACE_META_BYTES>([&meta](auto run) noexcept {
        write_record_field_<offsetof(TensorMeta, sizes)>(run, record_lanes_(meta.sizes));
        write_record_field_<offsetof(TensorMeta, strides)>(run, record_lanes_(meta.strides));
        write_record_field_<offsetof(TensorMeta, ndim)>(run, meta.ndim.count());
        write_record_field_<offsetof(TensorMeta, dtype)>(run, std::to_underlying(meta.dtype));
        write_record_field_<offsetof(TensorMeta, device_type)>(run, std::to_underlying(meta.device_type));
        write_record_field_<offsetof(TensorMeta, device_idx)>(run, meta.device_idx);
        write_record_field_<offsetof(TensorMeta, layout)>(run, std::to_underlying(meta.layout));
        write_record_field_<offsetof(TensorMeta, requires_grad)>(run, static_cast<uint8_t>(meta.requires_grad ? 1 : 0));
        write_record_field_<offsetof(TensorMeta, flags)>(run, meta.flags.bits());
        write_record_field_<offsetof(TensorMeta, output_nr)>(run, meta.output_nr);
        write_record_field_<offsetof(TensorMeta, storage_offset)>(run, meta.storage_offset);
        write_record_field_<offsetof(TensorMeta, version)>(run, meta.version);
        write_record_field_<offsetof(TensorMeta, storage_nbytes)>(run, meta.storage_nbytes);
        write_record_field_<offsetof(TensorMeta, grad_fn_hash)>(run, meta.grad_fn_hash.value());
    });
}

// The bytes of the tail record of the op at op_index: the bytes of the tail,
// with the op index in the field of the position of the op.
[[nodiscard]] inline ::fixy::FixedArray<std::byte, TRACE_TAIL_BYTES> encode_trace_tail(ScalarTail tail,
                                                                                       uint32_t op_index) noexcept {
    tail.set_trace_position(TracePosition{op_index});
    return ::fixy::bit_cast<::fixy::FixedArray<std::byte, TRACE_TAIL_BYTES>>(tail);
}

// The tail of the ops of a region from the tail slots of an op: the scalars
// in their order.  An op with no tail gives an empty tail.
[[nodiscard]] inline ScalarTail tail_of_op(TraceEntry const& op) noexcept {
    ScalarTail tail{};
    for (const ScalarTailSlot& slot : op.scalar_tail()) {
        const bool is_appended = tail.try_append_slot(slot);
        CRUCIBLE_FATAL_INVARIANT(is_appended);
    }
    return tail;
}

// The use of the names of a trace: a load that leaves the global schema table
// alone, or a load that registers each name of the trace in it.
enum class TraceNameUse : uint8_t {
    skip,
    register_names,
};

namespace detail {

// The trace file at the RootedPath rooted, or OpenFailed with a report of the
// error of its open.
template <class Ctx>
[[nodiscard]] inline ::fixy::Result<TraceFile, TraceLoadError>
open_trace_file_(Ctx const& io, ::fixy::fs::RootedPath<::fixy::fs::read_root_rights> const& rooted) noexcept {
    using Opened = ::fixy::Result<TraceFile, TraceLoadError>;
    return ::fixy::fs::mint_file_at<::fixy::fs::read_only>(io, rooted)
        .match([](::fixy::Linear<TraceFile> opened) noexcept -> Opened { return std::move(opened).consume(); },
               [](::foundation::os::Errno error) noexcept -> Opened {
                   ::fixy::report(::fixy::Sink::Err, "load_trace: cannot open the trace file (error {})\n",
                                  ::foundation::os::error_number(error));
                   return ::fixy::err(TraceLoadError::OpenFailed);
               });
}

// OpenFailed for a trace file beneath no root of the set that loads it, with a
// report of the refusal of the locate.
CRUCIBLE_COLD inline TraceLoadError report_unrooted_trace_(::foundation::os::RootRefusal refusal) noexcept {
    if (refusal == ::foundation::os::RootRefusal::outside_every_root) {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: the trace file is beneath no root of the set that loads it.  A vessel names "
                       "the directory of its traces in CRUCIBLE_VESSEL_ROOT.\n");
    } else {
        ::fixy::report(::fixy::Sink::Err, "load_trace: the root of the trace file does not take the read (error {})\n",
                       ::foundation::os::error_number(::foundation::os::error_of(refusal)));
    }
    return TraceLoadError::OpenFailed;
}

}  // namespace detail

// Loads the trace at path beneath a root of roots (the load door).  With
// register_names, the schema names of the trace go into the global table
// through schema_table_view after the whole trace decodes, each of them or
// none.  A name with a hash that reserve holds for a different name refuses
// the load (NameReserved) before the first registration.  A name that the
// table refuses refuses the load (NameCollision, NameTableFull), and an empty
// view means that the table is sealed (NameTableSealed).  Complexity: linear
// in the bytes of the file, and one search of the reserve for each name.
template <CtxFitsTraceLoad Ctx>
[[nodiscard]] inline ::fixy::Result<LoadedTrace, TraceLoadError>
load_trace_(Ctx const& io, ::foundation::os::RootSetRef const& roots, ::fixy::AbsolutePath const& path,
            ::fixy::Option<SchemaTable::MutableView> const& schema_table_view, TraceNameUse name_use,
            SchemaNameReserve const& reserve) {
    // A report names no path, because a report writes no raw text.  Each
    // caller knows the path that it gave.  The file opens beneath the number
    // of the root of roots that holds it, so the open reads no current
    // directory and no path outside the set.  A path beneath no root gives
    // OpenFailed.
    using Opened = ::fixy::Result<detail::TraceFile, TraceLoadError>;
    using Rooted = ::fixy::fs::RootedPath<::fixy::fs::read_root_rights>;
    CRUCIBLE_TRY(trace_file,
                 ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots, path)
                     .match([&io](Rooted rooted) noexcept -> Opened { return detail::open_trace_file_(io, rooted); },
                            [](::foundation::os::RootRefusal refusal) noexcept -> Opened {
                                return ::fixy::err(detail::report_unrooted_trace_(refusal));
                            }));
    const detail::TraceFileRef source = trace_file.ref();

    // The size of the file bounds every count in it, so it is read first.
    using Sized = ::fixy::Result<uint64_t, TraceLoadError>;
    CRUCIBLE_TRY(file_bytes, ::fixy::fs::file_size(io, source)
                                 .match(
                                     [](::fixy::fs::FileOffset size) noexcept -> Sized {
                                         if (size.raw() < 0) return ::fixy::err(TraceLoadError::SizeUnknown);
                                         return static_cast<uint64_t>(size.raw());
                                     },
                                     [](::foundation::os::Errno error) noexcept -> Sized {
                                         ::fixy::report(::fixy::Sink::Err,
                                                        "load_trace: cannot read the size of the trace file "
                                                        "(error {})\n",
                                                        ::foundation::os::error_number(error));
                                         return ::fixy::err(TraceLoadError::SizeUnknown);
                                     }));
    if (file_bytes < TRACE_HEADER_BYTES) {
        ::fixy::report(::fixy::Sink::Err, "load_trace: the header of the trace file is truncated\n");
        return ::fixy::err(TraceLoadError::HeaderTruncated);
    }

    auto [header_read, header] = ::fixy::build_fixed_array<std::byte, TRACE_HEADER_BYTES>(
        [&io, &source](auto run) noexcept { return detail::read_exact_(io, source, std::move(run)); });
    CRUCIBLE_TRY(_, std::move(header_read));
    CRUCIBLE_TRY(checked_header,
                 CheckedTraceHeader::check(::fixy::View<std::byte const, TRACE_HEADER_BYTES>{header.view()}));

    // A file longer than the records of its counts and the largest name table
    // holds bytes that no table reaches, so the load refuses it before it sizes
    // the buffer of the file.  A file shorter than its records gives
    // CountPastFile in the check of the image, after a read of that short
    // file, so a small file that claims millions of records allocates nothing.
    const uint64_t records_end = checked_header.records_end();
    const uint64_t after_records_max = checked_header.tail_bytes_max() + detail::kTraceNameTableMaxBytes;
    if (file_bytes > records_end && file_bytes - records_end > after_records_max) {
        ::fixy::report(::fixy::Sink::Err,
                       "load_trace: the file holds {} bytes after its records, and the tails and a name table hold "
                       "at most {}\n",
                       file_bytes - records_end, after_records_max);
        return ::fixy::err(TraceLoadError::TrailingBytes);
    }

    // The image of the file in one buffer: the header, then one read of the
    // rest.  Each step after the check reads the checked image, and no step
    // reads the file again.
    ::fixy::HeapArray<std::byte> image =
        ::fixy::mint_heap_array(io.cap().alloc,
                                ::fixy::HeapCount<std::byte>::expect_fits(
                                    file_bytes, "the size test bounds the bytes of the file below a layout"),
                                std::byte{0});
    auto [read, filled] = ::fixy::with_mut(std::move(image), [&io, &source, &header, file_bytes](auto run) noexcept {
        run = ::fixy::reborrow(std::move(run), [&header](auto lent) noexcept {
            ::fixy::copy(::fixy::take_window<TRACE_HEADER_BYTES>(std::move(lent), 0)
                             .expect("the size test keeps the header in the image"),
                         header.view());
        });
        return detail::read_exact_(
            io, source,
            ::fixy::take_window(std::move(run), TRACE_HEADER_BYTES, file_bytes - TRACE_HEADER_BYTES)
                .expect("the header is the start of the image"));
    });
    image = std::move(filled);
    CRUCIBLE_TRY(_, std::move(read));
    CRUCIBLE_TRY(checked,
                 CheckedTraceImage::check(checked_header, ::fixy::View<std::byte const>{image.view()}, io.cap().alloc));

    LoadedTrace trace{};
    trace.num_metas = checked_header.num_metas();
    trace.metas =
        ::fixy::mint_heap_array(io.cap().alloc, ::fixy::HeapCount<TensorMeta>::of_width(trace.num_metas), TensorMeta{});

    if (checked_header.format() == TraceFormat::first) {
        CRUCIBLE_TRY(_, (detail::decode_trace_records_<TRACE_FIRST_OP_BYTES, TRACE_FIRST_META_BYTES>(io.cap().alloc,
                                                                                                     checked, trace)));
    } else {
        CRUCIBLE_TRY(_, (detail::decode_trace_records_<sizeof(TraceOpRecord), TRACE_META_BYTES>(io.cap().alloc, checked,
                                                                                                trace)));
    }

    // The whole trace decodes before the first name goes into the table, so a
    // refused file registers no name.  The table then checks each name of the
    // trace before it writes the first one, in one write section
    // (SchemaTable::register_names).  So a name that the table refuses
    // refuses the whole load, and the load registers no name of the trace.
    // Once the table is sealed the background thread reads it with no lock,
    // so a sealed table refuses each trace that has names.  A load with no
    // name, or a load that skips the names, needs no table.
    if (name_use == TraceNameUse::skip || checked.num_names() == 0) return trace;
    // A name with a hash that the program reserves for a different name would
    // sit on the hash before the internal name of the program, whose
    // registration then ends the process at the collision.  So the load
    // refuses such a trace before it registers a name.  The check of the image
    // ran the validator of a schema name on each name, so each name passes it
    // here too, and the search reads the name that the validator gives.
    const bool has_reserved_name = [&checked, &reserve] noexcept {
        ::fixy::View<std::byte const> rest = checked.names();
        for (uint32_t index = 0; index < checked.num_names(); ++index) {
            const detail::TraceName entry =
                detail::take_trace_name_(rest).expect("the checked image holds each name of its count");
            const bool is_reserved_for_other =
                ::fixy::validate<SchemaNameCheck>(detail::trace_name_text_(entry), entry.hash)
                    .match(
                        [&reserve,
                         &entry](::fixy::Tagged<SchemaNameParts, ::fixy::tags::source::Sanitized> name) noexcept {
                            return reserve.is_reserved_for_other_name(entry.hash, name.value());
                        },
                        [](SchemaNameError) noexcept { return false; });
            if (is_reserved_for_other) return true;
        }
        return false;
    }();
    if (has_reserved_name) {
        detail::report_name_refusal_(TraceLoadError::NameReserved, checked);
        return ::fixy::err(TraceLoadError::NameReserved);
    }
    // The walk reads the image through a const reference, so the match that
    // lends the view of the table to it lends no place that it can write.
    const auto walk_names = [&image = ::fixy::as_const(checked)](AddSchemaName const& add_name) noexcept {
        ::fixy::View<std::byte const> rest = image.names();
        for (uint32_t index = 0; index < image.num_names(); ++index) {
            const detail::TraceName entry =
                detail::take_trace_name_(rest).expect("the checked image holds each name of its count");
            // The check of the image ran sanitize_schema_name on each name,
            // and the same validator gives the Sanitized name here.  Its
            // characters stay in the image, and the table copies them.
            add_name(sanitize_schema_name(entry.hash, detail::trace_name_text_(entry))
                         .expect("the check of the image ran the same validator on each name"));
        }
    };
    const SchemaRegistration registration = schema_table_view.match(
        [&io, &walk_names](SchemaTable::MutableView const& view) {
            SchemaTable& table = global_schema_table();
            return table.try_enter_write_section(io).match(
                [&table, &io, &view, &walk_names](WriteSection<SchemaTable> section) {
                    return table.register_names(section, view, walk_names);
                },
                [] noexcept { return SchemaRegistration{::fixy::err(SchemaRefusal::sealed)}; });
        },
        [] noexcept { return SchemaRegistration{::fixy::err(SchemaRefusal::sealed)}; });
    if (registration.is_ok()) return trace;
    const TraceLoadError error = detail::trace_refusal_error_(registration);
    detail::report_name_refusal_(error, checked);
    return ::fixy::err(error);
}

// Loads the trace at the absolute path, beneath a root of roots.  The open and
// the reads can wait on the file system, so the context must own IO and
// Block.  The foreground context of a Vigil owns neither.  The schema names of
// the trace stay out of the global table, because only a thread that holds a
// Vigil's producer claim writes there.
template <CtxFitsTraceLoad Ctx>
[[nodiscard]] inline ::fixy::Result<LoadedTrace, TraceLoadError>
load_trace(Ctx const& io, ::foundation::os::RootSetRef const& roots, ::fixy::AbsolutePath const& path) {
    return load_trace_(io, roots, path, ::fixy::none, TraceNameUse::skip, SchemaNameReserve::none());
}

// Loads the trace at path beneath a root of roots, and puts its schema names
// into the global table.  It takes two contexts, because no one context proves
// the two claims: io owns the file reads, and fg proves that the caller holds
// a Vigil's producer claim, which the table asks for before it takes a name.
// reserve holds the hashes that the internal names of the program take, such
// as the reserve of the generated table of the vessel (kAtenNameReserve), so
// no name of the trace takes such a hash with a different name.
template <CtxFitsTraceLoad Ctx>
[[nodiscard]] inline ::fixy::Result<LoadedTrace, TraceLoadError>
load_trace(Ctx const& io, VigilFgCtx const& fg, ::foundation::os::RootSetRef const& roots,
           ::fixy::AbsolutePath const& path, SchemaNameReserve const& reserve) {
    return load_trace_(io, roots, path, global_schema_table().mint_mutable_view(fg), TraceNameUse::register_names,
                       reserve);
}

}  // namespace crucible
