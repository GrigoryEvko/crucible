#pragma once

// The wire format is a 32-byte header followed by a flat payload. The header
// is a 4-byte magic, a 4-byte version, a 1-byte node kind, 7 zero pad bytes,
// an 8-byte merkle hash and an 8-byte content hash.  A region image ends with
// a 32-byte checksum of each byte before it (the checksum of a region image).
//
// Nothing in the format is a raw pointer, so a loaded image is independent of
// where it was written. A tensor's data pointer is written as zero, and a
// branch arm's target is written as the target's merkle hash and resolved
// through a caller-supplied lookup at load time.

#include <crucible/CKernelId.h>
#include <crucible/GuardWordVersion.h>
#include <crucible/LoadError.h>
#include <crucible/MerkleDag.h>
#include <crucible/PlanLoad.h>
#include <crucible/PoolAllocator.h>
#include <crucible/TensorFields.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <foundation/core/FieldPairs.h>
#include <foundation/core/KeyedHash.h>
#include <fixy/Core.h>
#include <fixy/Protocol.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible {

// The four bytes spell "CDAG" most significant first. A little-endian host
// stores them in the opposite order, so a hex dump of the file starts with
// 47 41 44 43, which prints as "GADC". Both spellings have been written down
// wrongly before; the value is what the reader compares, not the spelling.
static constexpr uint32_t CDAG_MAGIC = 0x43444147u;
using CdagFormatVersion = ::fixy::Tagged<uint32_t, ::fixy::tags::source::FormatVersion>;
using ExternalCdagVersion = ::fixy::Tagged<uint32_t, ::fixy::tags::source::External>;
// Loaded is an earned tag.  deserialize_region builds the node from Cipher
// bytes, so the node is Replayed first.  It becomes Loaded only after the
// fold of its operations matches the content hash that the image records,
// which is the discharge of the Replayed to Loaded edge.  The node is in the
// arena of the load, and a loaded value always holds a node, so the tag holds
// a Ref and not an address that can be null.
using LoadedRegionNode = ::fixy::Tagged<DagRef<RegionNode>, ::fixy::tags::source::Loaded>;
// 10 (2026-09-15): the content-hash fold changed mixer.  Every region on
// disk carries a content hash the current code no longer computes, so a
// version-9 file would deserialize into regions whose hashes disagree with
// their own contents and whose KernelCache entries key on nothing.  The
// bump makes cdag_version_matches reject those files outright.
// 11 (2026-11-13): the storage size of a tensor has 64 bits on the wire, so
// a storage of 4 GiB or more keeps its size.
// 12 (2026-11-16): each op has its nesting depth on the wire, after its kernel
// id, so a region of the store keeps the ops that a lowering takes.
// 13 (2026-11-16): each op has the tags of its scalars on the wire, after its
// depth, and the content hash folds them.
// 14 (2026-11-16): each region has the hash of its numerics policy on the wire,
// after its first schema, and the content hash folds it.
// 15 (2026-11-16): the shape hash of each op is its guard word, which folds
// the depth, the counts, the tags, the strides, the element types and the
// scalars.  A region of version 14 holds words that no live op gives, so it
// would diverge at its first op.  The bump refuses it at the load.
// 16 (2026-11-16): the word of each tensor in the content hash and in the guard
// word folds its rank, its layout, its negative and conjugate bits and its
// storage offset (pack_tensor_word).  A region of version 15 holds a content
// hash and guard words that the current code no longer computes.
// 17 (2026-11-17): the word of the tags of each op holds its data slots too
// (ScalarSlotKinds), and the guard word and the content hash read the tag of
// a data slot but not its value.  A region of version 16 holds a content hash
// and guard words that the current code no longer computes.
// 18 (2026-11-18): the hash of the Protocol family folds the blocks of the
// image with the step of foldhash-f, so the hash of each guard, the merkle
// hash of each branch, the signature of the feedback edges and the hash of a
// loop term change.  And each tensor descriptor goes on the wire as its image
// of the family, with no data pointer and no hash of the grad_fn: 16 bytes
// less for each tensor.  A region of version 17 holds other bytes and other
// hashes.
// 19 (2026-11-20): each region image ends with a checksum of each byte
// before it.  The content hash folds only the ops and the numerics, so a
// flipped bit of the merkle hash, the measured time, the variant or the plan
// loaded as a sound image.  A region of version 18 has no checksum, and the
// version refuses it.  The image of a branch changes only its version word.
// 20 (2026-11-27): the word of each tensor takes its element type as one byte
// (pack_tensor_word).  The element type Undefined no longer sets the high bits
// of the word, so the device, the rank, the layout and the two bits of such a
// tensor reach the content hash and the guard word.  A region of version 19
// with such a tensor holds a content hash and guard words that the current
// code no longer computes.
// 21 (2026-12-08): each op has its tail on the wire after its scalars: a count
// byte, then the value, the position and the tag of each data scalar past the
// inline slots (crucible/ScalarTail.h).  The content hash folds the position
// and the tag of each.  A region of version 20 has no tail, and its digest
// slot folds the value of each such scalar, so the version refuses it.
// 22 (2026-12-10): the content hash folds the guard word of each op after its
// schema, so two regions with one hash have the same guard words.  A region
// of version 21 holds a content hash that the current code no longer
// computes, and the version refuses it.
// 23 (2026-12-11): the header of the guard word of each op holds two marks of
// the front end in bits 47 and 48, and the depth in bits 49 to 63.  The depth
// of each nested op moved one bit up, so a region of version 22 with such an
// op holds guard words and a content hash that the current code no longer
// computes, and the version refuses it.
// 24 (2026-12-11): the guard word of an op with a list argument folds the
// length of each list (ListShape of vessel/torch/entry_slots.h), because the
// slots flatten each list with no length.  The kind byte of each scalar of a
// tail holds the role of the scalar in bits 6 and 7, and the tail of an op
// with two or more lists holds their lengths (crucible/ScalarTail.h).  A
// region of version 23 holds guard words and a content hash that the current
// code no longer computes, and the version refuses it.
// 25 (2026-12-23): each argument of an op leaves a trace in its slots (the
// slots of an argument with no plain value, vessel/torch/entry_slots.h).  In
// version 24, a text, a device, a generator and a complex number gave no slot,
// and the slot of an absent argument held no place.  So two ops that differ in
// such an argument, such as gelu with none and with tanh, had one content hash,
// and one key named two programs.  A region of version 24 can be one of them,
// and the version refuses it.  So a restart with a store of version 24 finds no
// region and records again.  A region with no such argument keeps its hash, and
// the next store of it writes an image of this version over the old one.  The
// tail of an op also counts its tensors that have no record (crucible/ScalarTail.h).
// 26 (2026-12-24): each input holds its source (StorageSource of
// crucible/Types.h) in the 4 bytes that held its producer op, and the content
// hash folds the source.  In version 25, two outputs of one op were one
// producer, and each external storage was no producer.  So a program that
// swapped the two outputs of std_mean, and a program that read one buffer in
// place of another, had one content hash with the first program.  Each output
// holds the source of its storage before the op in 4 more bytes, and the hash
// folds it too.  In version 25, resize_ of a tensor with a large storage and of
// one with a small storage had one hash, and so did set_ of two storages.  A
// region of version 25 holds a content hash that the current code no longer
// computes, and the version refuses it.
// 27 (2026-12-24): the word of a tensor, which the content hash and the guard
// word fold, takes independent constants for its lanes and joins their products
// by a sum (crucible/DimHash.h).  In version 26, each constant was a multiple of
// one seed, and the products joined by XOR.  So two equal products cancelled, and
// the head of a matrix with 2 rows and 1 column had the word of the head with 4
// rows and 2 columns.  One content hash then named two programs.  The bytes of
// an image keep their places.
// 28 (2026-12-24): the content hash folds the metadata and the source of a tensor
// in one step, and not in two.  The guard words and the bytes of an image keep
// their places and their values, apart from the hash.
// 29 (2027-01-02): the word of a source gives 18 bits to the op and 12 bits to the
// port (StorageSource of crucible/Types.h), so an op holds at most 4,096 inputs and
// 4,096 outputs, and a region at most 2^18 ops.  Version 28 gave them 24 bits and 6
// bits.  One word then names another output, and the content hash folds the word.  So
// a region of version 28 holds sources and a content hash that the current code reads
// wrong, and the version refuses it.
//
// A later change of the guard word raises GUARD_WORD_VERSION of
// crucible/GuardWordVersion.h and has its line there.  Each other change of the image,
// and each other change of the content hash, raises CDAG_LAYOUT_VERSION, and the list
// above names it.
static constexpr FileLayoutVersion CDAG_LAYOUT_VERSION{28};
static constexpr CdagFormatVersion CDAG_VERSION =
    ::fixy::mint_tagged<::fixy::tags::source::FormatVersion>(file_version_of(CDAG_LAYOUT_VERSION));

// The validator of the version word of an image: the version of this build.
struct CdagVersionCheck {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static constexpr ::fixy::Result<uint32_t, LoadError> check(uint32_t version) noexcept {
        if (version != CDAG_VERSION.value()) return ::fixy::err(LoadError::version_mismatch);
        return version;
    }
};

[[nodiscard]] constexpr bool cdag_version_matches(ExternalCdagVersion disk_version) noexcept {
    return ::fixy::validate<CdagVersionCheck>(std::move(disk_version)).is_ok();
}

// Ceilings on the counts a header may declare. A header is rejected against
// them before a single byte of the body is trusted, so a fabricated count
// cannot provoke a terabyte-scale allocation that only fails once the body
// turns out truncated.  The ops of a region are the ops that a source names.
// The build refuses a longer trace (BuildRefusal::OpsPastTheSources).
static constexpr uint32_t CDAG_MAX_OPS = StorageSource::MOST_OPS;
// The slot ceiling is the allocator's own, not a slack figure: a loaded plan
// goes straight into the allocator, whose matching precondition is only an
// assumption in a release build. Deriving the two from one constant makes
// "it deserialised" imply "it is safe to initialise" by construction, where a
// looser wire ceiling would admit counts the allocator cannot serve.
static constexpr uint32_t CDAG_MAX_SLOTS = ::crucible::PoolAllocator::kMaxNumSlots;
// The counts of an op are the counts of the entry of the ring that it came
// from: a region holds only ops that the ring recorded, and the build of a
// region copies each count of its entry.  So an op of an image holds at most
// kMaxOpInputs inputs, kMaxOpOutputs outputs and kScalarSlots scalars, the
// limits of the one validator of an entry (crucible/ValidatedOp.h).
static constexpr uint32_t CDAG_MAX_BRANCH_ARMS = 1u << 16;

namespace detail_ser {

// The writer of an image into the run of a frame.  It writes each value as
// its bytes, the low byte first, which is the layout that the reader reads.
// The writer holds the ViewMut of the frame, so it is the one writer of the
// run, and the brand keeps it in the frame body.  A write past the end of the
// image clears has_room, and the serialize function then gives zero.
template <class Brand, std::size_t Extent>
struct Writer {
    ::fixy::ViewMut<std::byte, Brand, Extent> image;
    size_t pos = 0;
    bool has_room = true;

    // Gives write the Count bytes at pos, and moves pos past them.  A
    // reborrow lends the run to the window, and the run comes back to image
    // after the write.  When the bytes do not fit, the function clears
    // has_room and writes nothing.  Complexity: O(1), and the cost of write.
    template <size_t Count, class Write>
    void write_window(Write const& write) noexcept {
        const size_t at = pos;
        bool is_written = false;
        image = ::fixy::reborrow(std::move(image), [at, &write, &is_written](auto lent) noexcept {
            ::fixy::take_window<Count>(std::move(lent), at)
                .match(
                    [&write, &is_written](auto window) noexcept {
                        write(std::move(window));
                        is_written = true;
                    },
                    []() noexcept {});
        });
        if (is_written) {
            pos += Count;
        } else {
            has_room = false;
        }
    }

    // One unsigned word as its sizeof(Word) bytes.  Complexity:
    // O(sizeof(Word)).
    template <::fixy::UnsignedInteger Word>
    void write_word(Word word) noexcept {
        write_window<sizeof(Word)>([word](auto bytes) noexcept {
            size_t shift = 0;
            for (std::byte& slot : bytes) {
                slot = static_cast<std::byte>(static_cast<uint8_t>(word >> shift));
                shift += 8;
            }
        });
    }

    // An integer, a bool, an enumerator or a float.  An enumerator gives its
    // underlying integer, and a bool gives one byte of 0 or 1.  A signed
    // integer and a float give the bits of the unsigned word of their size.
    template <typename T>
    void w(T value) {
        if constexpr (std::is_enum_v<T>) {
            w(std::to_underlying(value));
        } else if constexpr (std::is_same_v<T, bool>) {
            write_word(static_cast<uint8_t>(value ? 1 : 0));
        } else if constexpr (std::is_same_v<T, float>) {
            write_word(::fixy::bit_cast<uint32_t>(value));
        } else if constexpr (std::is_signed_v<T>) {
            write_word(::fixy::bit_cast<std::make_unsigned_t<T>>(value));
        } else {
            write_word(value);
        }
    }

    // N bytes of zero, which is the one value of a pad byte.
    template <size_t N>
    void write_zero_pad() {
        for (size_t index = 0; index < N; ++index) {
            write_word(uint8_t{0});
        }
    }

    // The image of a record of the Protocol family: each field in
    // declaration order, the low byte first, with no padding byte.
    // Complexity: O(encoded_size_v<T>).
    template <::fixy::Encodable T>
    void write_image(T const& value) noexcept {
        write_window<::fixy::encoded_size_v<T>>(
            [&value](auto window) noexcept { ::fixy::encode(value, std::move(window)); });
    }
};

// The writer of no image: it takes the calls of a Writer and counts the bytes that they
// write.  So the body of an image gives its size before a caller has storage for it.
struct SizeCounter {
    size_t pos = 0;

    // An enumerator has the size of its underlying integer, and a bool takes one byte.
    template <typename T>
    constexpr void w(T /*value*/) noexcept {
        pos += sizeof(T);
    }

    template <size_t N>
    constexpr void write_zero_pad() noexcept {
        pos += N;
    }

    template <::fixy::Encodable T>
    constexpr void write_image(T const& /*value*/) noexcept {
        pos += ::fixy::encoded_size_v<T>;
    }
};

// The reader of an image.  It reads each value from its bytes, the low byte
// first, as the writer laid them out on a little-endian host.  A read past
// the end of the image records the reason truncated and gives zero, and the
// parse that follows it is discarded.
struct Reader {
    ::fixy::View<const std::byte> image{};
    size_t pos = 0;
    // The first reason that a read refused the image, or none.  A later
    // refusal keeps the first reason, so the loader reports the first fault.
    // After a refusal the reads go on and give zeros or substitutes, and a
    // check of such a value would name a wrong reason.  So each refusal of
    // the loader reports this reason when it holds one.
    ::fixy::Option<LoadError> refusal{};

    void refuse(LoadError reason) noexcept {
        if (refusal.is_none()) refusal = ::fixy::Option<LoadError>::some(reason);
    }

    // The recorded reason, or reason when the reads refused nothing.
    [[nodiscard]] LoadError reason_or(LoadError reason) const noexcept {
        return ::fixy::Option<LoadError>{refusal}.value_or(reason);
    }

    // The next sizeof(Word) bytes as one unsigned word.  Complexity:
    // O(sizeof(Word)).
    template <::fixy::UnsignedInteger Word>
    [[nodiscard]] Word read_word() {
        return image.template window<sizeof(Word)>(pos).match(
            [this](::fixy::View<const std::byte, sizeof(Word)> bytes) noexcept {
                Word word = 0;
                for (const auto index : bytes.indices()) {
                    word = static_cast<Word>(word | (static_cast<Word>(bytes.at(index)) << (8 * index.raw())));
                }
                pos += sizeof(Word);
                return word;
            },
            [this] noexcept {
                refuse(LoadError::truncated);
                return Word{0};
            });
    }

    // An integer or a float of the image.  A signed integer and a float take
    // the bits of the unsigned word of their size.
    template <typename T>
    [[nodiscard]] T r() {
        if constexpr (std::is_same_v<T, float>) {
            return ::fixy::bit_cast<float>(read_word<uint32_t>());
        } else if constexpr (std::is_signed_v<T>) {
            return ::fixy::bit_cast<T>(read_word<std::make_unsigned_t<T>>());
        } else {
            return read_word<T>();
        }
    }

    // The real runtime branch behind every validated read in this file.
    //
    // A refinement type constructed straight from a wire byte is not enough
    // on its own. Its precondition is a genuine check only while contracts
    // are enforced. In a release build it degrades to a promise handed to the
    // optimiser, and a byte that breaks the predicate then becomes a lie the
    // optimiser is entitled to act on. So untrusted input is rejected here
    // first, by a plain predicate call that no build configuration removes,
    // and the refinement that follows it is a second, typed check that holds
    // by construction.
    //
    // A rejected read yields the substitute rather than the offending value.
    // The caller passes the result to a refinement constructor, and handing
    // that constructor a value its own precondition rejects would abort while
    // contracts are enforced and pass silently otherwise. Returning a value
    // the predicate accepts makes the outcome the same either way: the failure
    // travels as the refusal field_out_of_range, which every entry point
    // turns into its error, and the substituted value is discarded with the
    // rest of the parse. A value that passes is returned unchanged, so the
    // bytes a good image produces are untouched.
    //
    // Every value is judged, also after a refusal. An earlier refused read
    // leaves the bytes that follow it real, so a read after it returns a
    // wire byte, and the refinement that receives it assumes its predicate in
    // a release build. Each caller passes a substitute that its predicate
    // accepts.
    template <typename T, typename Pred>
    [[nodiscard]] T read_gated(Pred pred, T valid_substitute = T{0}) {
        const T v = r<T>();
        if (!pred(v)) [[unlikely]] {
            refuse(LoadError::field_out_of_range);
            return valid_substitute;
        }
        return v;
    }

    // A bool takes one byte, and only 0 and 1 are values of it.  Copying any
    // other byte into a bool makes a value that the program cannot read, so
    // the byte is judged as an integer first.
    [[nodiscard]] bool read_bool() {
        return read_gated<uint8_t>([](uint8_t byte) noexcept { return byte <= 1; }) != 0;
    }

    // An enumerator of a closed E.  fixy::enum_from gives the enumerator of
    // a byte, so a new enumerator needs no edit here.  A byte that names no
    // enumerator is refused, and none reaches a switch.  The caller gives an
    // enumerator as the substitute of a refused byte.
    template <::fixy::ClosedEnumeration E>
    [[nodiscard]] E read_enumerator(E valid_substitute) {
        return ::fixy::enum_from<E>(r<std::underlying_type_t<E>>())
            .match([](E value) noexcept { return value; },
                   [this, valid_substitute] noexcept {
                       refuse(LoadError::field_out_of_range);
                       return valid_substitute;
                   });
    }

    // A value that parse gives from one word of type T, as an Option or a
    // Result of the value.  A word that parse refuses is refused as
    // field_out_of_range, and the read gives valid_substitute, as read_gated
    // does.  The parse runs one time for each word, so no caller parses the
    // word a second time after a gate.
    template <typename T, typename Value, typename Parse>
    [[nodiscard]] Value read_parsed(Parse const& parse, Value valid_substitute) {
        return parse(r<T>()).match([](Value value) noexcept { return value; },
                                   [this, valid_substitute](auto... /*refusal*/) noexcept {
                                       refuse(LoadError::field_out_of_range);
                                       return valid_substitute;
                                   });
    }

    // Pad bytes carry no value.  A writer sets them to zero, so a non-zero
    // byte means the image is not one that a writer produced.  The reader
    // stores no pad byte: the pad of each object that it builds is zero from
    // the construction of the object.
    template <size_t N>
    void read_zero_pad() {
        for (size_t index = 0; index < N; ++index) {
            if (r<uint8_t>() != 0) [[unlikely]]
                refuse(LoadError::field_out_of_range);
        }
    }

    // The value that parse gives from a record of the Protocol family, as an
    // Option of the value, and the record comes from its image.  decode refuses
    // a bool byte other than 0 and 1, a value that names no enumerator and a pad
    // byte that is not zero.  A record that decode or parse refuses is refused
    // as field_out_of_range, and an image cut short is truncated.  A refused
    // read gives valid_substitute, as read_gated does.
    //
    // parse takes the record by reference, in the place where decode built it.
    // A copy of the record would go through the frame: narrow stores of its
    // small fields, and then wide loads that wait for them.
    // Complexity: O(encoded_size_v<T>), and the cost of parse.
    template <::fixy::Decodable T, typename Value, typename Parse>
    [[nodiscard]] Value read_parsed_image(Parse parse, Value const& valid_substitute) {
        constexpr size_t bytes = ::fixy::encoded_size_v<T>;
        return image.template window<bytes>(pos).match(
            [this, parse, &valid_substitute](::fixy::View<const std::byte, bytes> window) noexcept {
                pos += bytes;
                ::fixy::Result<T, ::fixy::DecodeFault> const record = ::fixy::decode<T>(window);
                return record
                    .match([parse](T const& fields) noexcept { return parse(fields); },
                           [](::fixy::DecodeFault const&) noexcept { return ::fixy::Option<Value>{::fixy::none}; })
                    .match([](Value value) noexcept { return value; },
                           [this, &valid_substitute] noexcept {
                               refuse(LoadError::field_out_of_range);
                               return valid_substitute;
                           });
            },
            [this, &valid_substitute] noexcept {
                refuse(LoadError::truncated);
                return valid_substitute;
            });
    }

    // A record of the Protocol family from its image, with the refusals of
    // read_parsed_image.  Complexity: O(encoded_size_v<T>).
    template <::fixy::Decodable T>
    [[nodiscard]] T read_image(T const& valid_substitute) {
        return read_parsed_image<T>([](T const& record) noexcept { return ::fixy::Option<T>::some(record); },
                                    valid_substitute);
    }

    [[nodiscard]] size_t remaining() const noexcept { return (pos <= image.size()) ? (image.size() - pos) : 0; }

    // Ask before growing the arena for count elements of element_bytes each.
    // A header can claim a count near the ceiling with a truncated body, and
    // without this the arena grows by the full amount before the first
    // element read discovers the end of the buffer, leaving space only a
    // detach can reclaim.  A product that wraps has no room.
    [[nodiscard]] bool has_remaining(size_t count, size_t element_bytes) const noexcept {
        return ::foundation::core::checked_mul(count, element_bytes).is_some_and([this](size_t need) noexcept {
            return remaining() >= need;
        });
    }
};

// A tensor descriptor goes on the wire as its image of the Protocol family
// (Writer::write_image): each field in declaration order, the low byte first.
// The data pointer, the storage generation and the hash of the grad_fn are
// local parts of a TensorMeta, so the image holds no byte of them, and no
// image can carry an address or an identity of one process to another.
template <class Sink>
inline void write_meta(Sink& w, const TensorMeta& m) {
    w.write_image(m);
}

// The reader decodes the image as an UncheckedTensorMeta, whose image has the
// same bytes, and decode_tensor_meta makes the TensorMeta of it.  That door
// refuses each field that breaks a claim of a descriptor: a rank past
// kMaxTensorNDim, a size or a stride past kMaxTensorDimExtent, a lane past
// the rank that holds no zero, an element type, a device type or a layout
// that names no enumerator, a device index below -1, a gradient byte other
// than 0 and 1, and a reserved bit of the flags.  Each refusal is
// field_out_of_range.  A refused descriptor gives the default TensorMeta,
// and the parse that follows it is discarded.  The descriptor has no data
// pointer and no grad_fn.
inline TensorMeta read_meta(Reader& r) {
    return r.read_parsed_image<UncheckedTensorMeta>(
        [](UncheckedTensorMeta const& fields) noexcept {
            return decode_tensor_meta(fields, ::fixy::Option<TensorDataKey>{::fixy::none});
        },
        TensorMeta{});
}

// The counts of an op that stand in its fixed part.  The entry of the op derives
// them from its arrays.
struct OpCounts {
    uint16_t num_inputs = 0;
    uint16_t num_outputs = 0;
    uint16_t num_scalar_args = 0;
};

// The fixed part of an op on the wire, as its image of the Protocol family
// (Writer::write_image): each field in declaration order, the low byte first, with
// no padding byte.  The arrays of the op and its tail follow it.
//
// The writer and the reader pair the fields of TraceEntry and of OpCounts with the
// fields of the record by name (foundation/core/FieldPairs.h).  So a field that a
// person adds to TraceEntry stops the build until the record has it, and a field
// that the record gets changes the format, which needs a new CDAG_VERSION.
struct[[= ::fixy::derive_protocol{}]] OpRecord {
    SchemaHash schema_hash;
    ShapeHash shape_hash;
    ScopeHash scope_hash;
    CallsiteHash callsite_hash;
    uint16_t num_inputs = 0;
    uint16_t num_outputs = 0;
    uint16_t num_scalar_args = 0;
    bool grad_enabled = false;
    uint8_t flags = 0;  // the byte of StoredOpFlags
    CKernelId kernel_id = CKernelId::OPAQUE;
    OpDepth depth{};
    uint16_t scalar_kinds = 0;  // the word of ScalarSlotKinds
};

// The least bytes of an op on the wire: its fixed part and the count byte of its
// tail.
inline constexpr size_t kOpMinWireBytes = ::fixy::encoded_size_v<OpRecord> + sizeof(uint8_t);

// The words of an op in its record.
struct OpToRecordRule {
    [[nodiscard]] constexpr uint8_t operator()(StoredOpFlags flags, std::type_identity<uint8_t> /*to*/) const noexcept {
        return flags.bits();
    }
    [[nodiscard]] constexpr uint16_t operator()(ScalarSlotKinds kinds,
                                                std::type_identity<uint16_t> /*to*/) const noexcept {
        return kinds.bits();
    }
};

// The fields of an op from the words of its record.  A byte that sets the gradient
// mode or the tag of slot 4, and a word with the bit above the data slots, are no
// image that the writer produced, so each gives no value.
struct OpFromRecordRule {
    [[nodiscard]] constexpr ::fixy::Option<StoredOpFlags>
    operator()(uint8_t byte, std::type_identity<StoredOpFlags> /*to*/) const noexcept {
        return OpFlags::from_stored_byte(byte).ok().map(
            [](OpFlags flags) noexcept { return StoredOpFlags::of(flags); });
    }
    [[nodiscard]] constexpr ::fixy::Option<ScalarSlotKinds>
    operator()(uint16_t word, std::type_identity<ScalarSlotKinds> /*to*/) const noexcept {
        return ScalarSlotKinds::from_bits(word);
    }
};

// The record of the fixed part of an op.
[[nodiscard]] inline OpRecord op_record_of(const TraceEntry& te) noexcept {
    OpCounts counts{};
    // The binding names each count, so a count that a person adds to OpCounts stops
    // the build here.
    auto& [num_inputs, num_outputs, num_scalar_args] = counts;
    num_inputs = te.num_inputs();
    num_outputs = te.num_outputs();
    num_scalar_args = te.num_scalar_args();
    return ::foundation::core::gather_fields<OpRecord, OpToRecordRule>(te, counts);
}

// A plan slot and a guard go on the wire as their images of the Protocol
// family (Writer::write_image, Reader::read_image): each field in declaration
// order, the low byte first, with each pad byte zero.  The reader judges each
// enumerator, the bool and each pad byte before it becomes a field, so a slot
// and a guard hold only values of their field types.  A guard kind outside
// the enumeration would reach the replay switch on the kind.
inline constexpr size_t kTensorSlotWireBytes = ::fixy::encoded_size_v<TensorSlot>;
// The bytes of one scalar of the tail of an op on the wire: the value, the
// position and the kind byte (tail_kind_byte of crucible/ScalarTail.h).
inline constexpr size_t kScalarTailSlotWireBytes = sizeof(int64_t) + 2;
// The bytes of one tensor of an op on the wire: its descriptor, its source and its slot id.
inline constexpr size_t kTensorWireBytes = ::fixy::encoded_size_v<TensorMeta> + sizeof(StorageSource) + sizeof(SlotId);

// The zero bytes between the node kind and the merkle hash of a header.
inline constexpr size_t kHeaderPadBytes = 7;

template <class Sink>
inline void write_header(Sink& w, TraceNodeKind kind, MerkleHash merkle_hash, ContentHash content_hash) {
    w.w(CDAG_MAGIC);
    w.w(CDAG_VERSION.value());
    w.w(std::to_underlying(kind));
    w.template write_zero_pad<kHeaderPadBytes>();
    w.w(merkle_hash.raw());
    w.w(content_hash.raw());
}

struct Header {
    uint32_t magic = 0;
    ExternalCdagVersion version{};
    TraceNodeKind kind{};
    MerkleHash merkle_hash;
    ContentHash content_hash;
};

inline Header read_header(Reader& r) {
    Header h{};
    h.magic = r.r<uint32_t>();
    h.version = ::fixy::mint_tagged<::fixy::tags::source::External>(r.r<uint32_t>());
    h.kind = r.read_enumerator(TraceNodeKind::REGION);
    r.read_zero_pad<kHeaderPadBytes>();
    h.merkle_hash = MerkleHash{r.r<uint64_t>()};
    h.content_hash = ContentHash{r.r<uint64_t>()};
    return h;
}

// The bytes of a header: the magic, the version, the kind byte, the pad, the
// merkle hash and the content hash.
inline constexpr size_t kHeaderWireBytes = 4 + 4 + 1 + kHeaderPadBytes + 8 + 8;

// The first fault of a header that read_header read, in the order of its
// fields, or none.  An image shorter than a header is truncated, and a
// different magic number or version comes before a bad byte of the kind or
// the pad, so a file of another format reports its format.  The kind of the
// loader comes last.
[[nodiscard]] inline ::fixy::Option<LoadError> header_fault(Reader const& r, Header const& hdr, TraceNodeKind kind) {
    if (r.image.size() < kHeaderWireBytes) return ::fixy::some(LoadError::truncated);
    if (hdr.magic != CDAG_MAGIC) return ::fixy::some(LoadError::bad_magic);
    if (!cdag_version_matches(hdr.version)) return ::fixy::some(LoadError::version_mismatch);
    if (r.refusal.is_some()) return r.refusal;
    if (hdr.kind != kind) return ::fixy::some(LoadError::wrong_kind);
    return ::fixy::none;
}

// The facts of the fixed part of a region that no field of the region holds.
struct RegionFacts {
    uint32_t magic = CDAG_MAGIC;
    uint32_t version = CDAG_VERSION.value();
    uint32_t num_ops = 0;
    bool has_plan = false;
};

// The fixed part of a region on the wire, as its image of the Protocol family: the
// header, which read_header reads too, and then the fields of the region.  The plan
// and the ops follow it.  The fields pair by name with the fields of RegionNode, of
// its base TraceNode and of RegionFacts, as the fields of OpRecord do.
struct[[= ::fixy::derive_protocol{}]] RegionRecord {
    uint32_t magic = 0;
    uint32_t version = 0;
    TraceNodeKind kind{};
    [[= ::fixy::pad_part{}]] ::fixy::FixedArray<uint8_t, kHeaderPadBytes> pad{};
    MerkleHash merkle_hash;
    ContentHash content_hash;
    uint32_t num_ops = 0;
    SchemaHash first_op_schema;
    NumericsHash numerics;
    float measured_ms = 0.0f;
    uint32_t variant_id = 0;  // the value of RegionNode::VariantCounter
    bool has_plan = false;
};

struct RegionToRecordRule {
    [[nodiscard]] constexpr uint32_t operator()(RegionNode::VariantCounter const& variant,
                                                std::type_identity<uint32_t> /*to*/) const noexcept {
        return variant.get();
    }
};

// The two fields of a new region that take no assignment.  The constructor of the
// node wrote its kind, so the record must state the same one.  The counter of the
// variant is zero in a new node, and it advances to the stored value.
struct RegionFromRecordRule {
    [[nodiscard]] constexpr bool operator()(TraceNodeKind stored, TraceNodeKind const& own) const noexcept {
        return stored == own;
    }
    [[nodiscard]] constexpr bool operator()(uint32_t stored, RegionNode::VariantCounter& variant) const noexcept {
        return variant.try_advance(stored);
    }
};

// The record of the fixed part of a region.  The caller reads the link of the plan
// one time and says if it holds a plan.
[[nodiscard]] inline RegionRecord region_record_of(const RegionNode& region, const PlanLink& plan_link) noexcept {
    RegionFacts facts{};
    // The binding names each fact, so a fact that a person adds stops the build here.
    // The magic and the version have their values from the class.
    [[maybe_unused]] auto& [magic, version, num_ops, has_plan] = facts;
    num_ops = region.num_ops();
    has_plan = plan_link.is_some();
    return ::foundation::core::gather_fields<RegionRecord, RegionToRecordRule>(region, facts);
}

// The count of the slots of a plan, which the plan derives from its run.
struct PlanCounts {
    uint32_t num_slots = 0;
};

// The fixed part of a memory plan on the wire.  The slots follow it.  The fields pair
// by name with the fields of MemoryPlan and of PlanCounts.
struct[[= ::fixy::derive_protocol{}]] PlanRecord {
    uint64_t pool_bytes = 0;
    uint32_t num_slots = 0;
    uint32_t num_external = 0;
    DeviceType device_type = DeviceType::CPU;
    int8_t device_idx = 0;
    [[= ::fixy::pad_part{}]] ::fixy::FixedArray<uint8_t, 2> pad0{};
    uint64_t device_capability = 0;
    int32_t rank = 0;
    int32_t world_size = 0;
};

// The two sides of a plan have one type for each field, so the rule converts nothing.
struct PlanRule {};

[[nodiscard]] inline PlanRecord plan_record_of(const MemoryPlan& plan) noexcept {
    return ::foundation::core::gather_fields<PlanRecord, PlanRule>(plan, PlanCounts{plan.num_slots()});
}

// Checksum of a region image
//   A region image ends with the keyed BLAKE3 of each byte before it, under
//   the key of kRegionChecksumKeyText.  The content hash stays the identity
//   of the region, and it folds only the ops and the numerics.  The checksum
//   covers the other fields too: the merkle hash, the measured time, the
//   variant and the plan.  So a flipped bit of a stored image gives another
//   checksum, and the loader refuses the image.  The key is a constant of the
//   format and names no secret.  Anyone who writes the store can compute the
//   checksum, so it finds a damaged image, and the checks of the fields stay
//   the defense against a hostile writer.  The loader checks the checksum
//   after the fields, so a field that a check refuses keeps its reason.

// The text whose 32 bytes are the key of the checksum of a region image.
inline constexpr ::fixy::TextView kRegionChecksumKeyText{"crucible cdag region checksum 01"};

// The key whose 32 bytes are the characters of text.  A text of another size
// is no constant expression, so a wrong key text does not compile.
[[nodiscard]] consteval ::foundation::core::KeyedHashKeyBytes key_of_text(::fixy::TextView text) noexcept {
    if (text.size() != 32) ::fixy::unreachable();
    const auto bytes = ::fixy::build_fixed_array<std::byte, 32>([text](auto run) noexcept {
        auto cursor = run.begin();
        for (char const letter : text) {
            *cursor = static_cast<std::byte>(letter);
            ++cursor;
        }
    });
    return ::foundation::core::KeyedHashKeyBytes{bytes.view()};
}

inline constexpr ::foundation::core::KeyedHashKeyBytes kRegionChecksumKey = key_of_text(kRegionChecksumKeyText);

// The bytes of the checksum at the end of a region image.
inline constexpr size_t kRegionChecksumBytes = 32;

// The checksum of the bytes of a region image before its checksum.
// Complexity: linear in the count of the bytes.
[[nodiscard]] inline ::fixy::FixedArray<std::byte, kRegionChecksumBytes>
region_checksum(::fixy::View<const std::byte> covered) noexcept {
    return ::foundation::core::keyed_hash(kRegionChecksumKey, covered).bytes();
}

// The fault of an image whose last kRegionChecksumBytes bytes must be the
// checksum of each byte before them, or none.  An image shorter than covered
// and a checksum is truncated.  A checksum that differs, and a byte between
// the covered bytes and the checksum, give checksum_mismatch.  Complexity:
// linear in the size of the image.
[[nodiscard]] inline ::fixy::Option<LoadError> checksum_fault(::fixy::View<const std::byte> image,
                                                              size_t covered) noexcept {
    if (covered > image.size() || image.size() - covered < kRegionChecksumBytes) {
        return ::fixy::some(LoadError::truncated);
    }
    if (image.size() - covered != kRegionChecksumBytes) return ::fixy::some(LoadError::checksum_mismatch);
    const ::fixy::FixedArray<std::byte, kRegionChecksumBytes> expected =
        region_checksum(image.window(0, covered).expect("the covered bytes are inside the image"));
    const bool is_same = ::fixy::equal(
        image.window(covered, kRegionChecksumBytes).expect("the checksum is inside the image"), expected.view());
    if (!is_same) return ::fixy::some(LoadError::checksum_mismatch);
    return ::fixy::none;
}

}  // namespace detail_ser

// The node that a serialize reads: a Ref of a RegionNode or of a BranchNode,
// with or without a const and with any brand.  A Ref is never null, and the
// serialize only reads it.
template <class Node, class Kind>
concept SerializedNode = std::same_as<std::remove_const_t<Node>, Kind>;

namespace detail_ser {

// The bytes of the image of region before its ops, into the sink w: the fixed part, and
// the plan with its slots.  The function stays a call, so its records take no room in the
// frame of write_region_body, whose loop reads its sink from that frame for each op.
template <class Sink>
CRUCIBLE_NOINLINE void write_region_head(Sink& w, const RegionNode& region) {
    // The writes of the image are byte writes, and the compiler cannot prove
    // that they leave the link of the region as it is.  The copy of the link
    // keeps one test of the plan.
    const PlanLink plan_link = region.plan.option();
    w.write_image(region_record_of(region, plan_link));
    for (const DagRef<MemoryPlan const>& plan_ref : plan_link) {
        const MemoryPlan& plan = *plan_ref;
        w.write_image(plan_record_of(plan));
        for (const TensorSlot& slot : plan.slots.view()) {
            w.write_image(slot);
        }
    }
}

// Each byte of the image of region before its checksum, into the sink w: a Writer or a
// SizeCounter.
template <class Sink>
CRUCIBLE_INLINE void write_region_body(Sink& w, const RegionNode& region) {
    write_region_head(w, region);
    for (const TraceEntry& te : region.ops.view()) {
        w.write_image(op_record_of(te));

        // Each array of the entry holds its count.  The binding names each array, so an
        // array that a person adds to the entry stops the build here, as it stops the
        // build of the reader at TraceEntry::require_each_run.
        const auto [output_slot_ids, input_slot_ids, input_sources, input_metas, output_metas, scalar_args, scalar_tail,
                    output_sources] = TraceEntry::run_indexes();
        for (const TensorMeta& meta : te.run(input_metas)) {
            write_meta(w, meta);
        }
        for (const TensorMeta& meta : te.run(output_metas)) {
            write_meta(w, meta);
        }
        for (const int64_t value : te.run(scalar_args)) {
            w.w(value);
        }
        // The tail: its count in one byte, then the value, the position and
        // the kind byte (the tag and the role) of each scalar, 10 bytes each.
        w.w(::fixy::narrow<uint8_t>(te.num_tail_scalars()).expect("a tail holds at most kScalarTailCapacity scalars"));
        for (const ScalarTailSlot& slot : te.run(scalar_tail)) {
            w.w(slot.value);
            w.w(slot.position);
            w.w(tail_kind_byte(slot.tag, slot.role));
        }
        for (const StorageSource source : te.run(input_sources)) {
            w.w(source.bits());
        }
        for (const StorageSource source : te.run(output_sources)) {
            w.w(source.bits());
        }
        for (const SlotId slot_id : te.run(input_slot_ids)) {
            w.w(slot_id.raw());
        }
        for (const SlotId slot_id : te.run(output_slot_ids)) {
            w.w(slot_id.raw());
        }
    }
}

// The body of serialize_region.  It takes the ViewMut of the frame, so it is
// a template on the brand of the frame, and each frame of a caller makes one
// copy of it.
template <class Brand, std::size_t Extent>
CRUCIBLE_COLD [[nodiscard]] inline size_t write_region_image(const RegionNode& region,
                                                             ::fixy::ViewMut<std::byte, Brand, Extent> image) {
    Writer<Brand, Extent> w{.image = std::move(image)};
    write_region_body(w, region);

    // The checksum of each byte before it is the last field (the checksum of
    // a region image).
    if (w.has_room) {
        const ::fixy::FixedArray<std::byte, kRegionChecksumBytes> checksum = region_checksum(
            ::fixy::View<const std::byte>{w.image.view()}.window(0, w.pos).expect("the writer wrote inside its image"));
        for (const std::byte byte : checksum) {
            w.write_word(static_cast<uint8_t>(byte));
        }
    }

    return w.has_room ? w.pos : 0;
}

// The body of serialize_branch.  It takes the ViewMut of the frame, so it is
// a template on the brand of the frame, and each frame of a caller makes one
// copy of it.
template <class Brand, std::size_t Extent>
[[nodiscard]] inline size_t write_branch_image(const BranchNode& branch,
                                               ::fixy::ViewMut<std::byte, Brand, Extent> image) {
    Writer<Brand, Extent> w{.image = std::move(image)};

    // A branch node repurposes the header's content-hash field to hold the
    // merkle hash of the continuation, the suffix the arms merge back into.
    const MerkleHash cont_hash = branch.next.match(
        [](DagRef<TraceNode const> const& continuation) noexcept { return continuation->merkle_hash; },
        []() noexcept { return MerkleHash{}; });
    write_header(w, TraceNodeKind::BRANCH, branch.merkle_hash, ContentHash{cont_hash.raw()});

    w.write_image(branch.guard);

    w.w(branch.num_arms());
    for (const BranchNode::Arm& arm : branch.arms()) {
        w.w(arm.value);
        // An arm with no target writes the hash zero.
        const uint64_t target_hash =
            arm.target.match([](DagRef<TraceNode const> target) noexcept { return target->merkle_hash.raw(); },
                             []() noexcept { return uint64_t{0}; });
        w.w(target_hash);
    }

    return w.has_room ? w.pos : 0;
}

}  // namespace detail_ser

// Writes the image of the region into the first bytes of the run of image,
// the ViewMut of a frame.  Returns the byte count written, or zero if image
// was too small.  Each entry of the region carries its own tensor metadata,
// so the function reads no metadata log.  The serialize reads the region
// only as const.
template <class Region, ::foundation::brand::IsBrand Brand, class ImageBrand, std::size_t Extent>
    requires SerializedNode<Region, RegionNode>
[[nodiscard]] inline size_t serialize_region(::fixy::Ref<Region, Brand> node,
                                             ::fixy::ViewMut<std::byte, ImageBrand, Extent> image) {
    return detail_ser::write_region_image(*node, std::move(image));
}

// The bytes that serialize_region writes for region.  Complexity: linear in the ops,
// the arrays of the ops and the slots of the plan.
CRUCIBLE_COLD [[nodiscard]] inline ::fixy::ByteCount region_image_size(const RegionNode& region) {
    detail_ser::SizeCounter counter{};
    detail_ser::write_region_body(counter, region);
    return ::fixy::ByteCount{counter.pos + detail_ser::kRegionChecksumBytes};
}

// The content hash that the load of an image folds over ops, for a region that states
// the numerics hash numerics: the fold of the background pipeline under that policy, or
// the fold of make_region with no recipe when the hash is zero.  It gives none for the
// sentinel, which names no policy.  A region hashed under a recipe has another hash,
// because its image does not carry the recipe.  Complexity: linear in the ops.
[[nodiscard]] inline ::fixy::Option<ContentHash> loadable_content_hash(::fixy::View<const TraceEntry> ops,
                                                                       NumericsHash numerics) noexcept {
    if (numerics.is_sentinel()) return ::fixy::none;
    if (!::foundation::decide::is_non_zero(numerics)) return ::fixy::some(compute_content_hash(ops));
    return ::fixy::some(compute_content_hash(ops, ::fixy::mint_refined<foldable_hash>(numerics)));
}

namespace detail_ser {

// The load of deserialize_region below, in one frame on its arena: the node,
// the plan and each run of the region are objects of the frame.
template <class Fresh>
[[nodiscard]] ::fixy::Result<LoadedRegionNode, LoadError>
read_region_(::foundation::effects::Alloc a, ::fixy::View<const std::byte> image, DagFrame<Fresh>& frame) {
    Reader r{.image = image};

    const Header hdr = read_header(r);
    for (const LoadError fault : header_fault(r, hdr, TraceNodeKind::REGION))
        return ::fixy::err(fault);

    // The record of the region starts with the bytes of the header, whose faults
    // stand above, so the read goes back to the first byte.
    r.pos = 0;
    const RegionRecord record = r.read_image(RegionRecord{});
    const uint32_t num_ops = record.num_ops;
    if (num_ops > CDAG_MAX_OPS) return ::fixy::err(r.reason_or(LoadError::count_above_limit));
    // The numerics hash that the content hash folds, or zero for a region
    // that its maker hashed with no policy.  The sentinel names no policy.
    if (record.numerics.is_sentinel()) [[unlikely]] {
        return ::fixy::err(r.reason_or(LoadError::content_hash_mismatch));
    }
    // RegionNode::set_measured_ms keeps the time finite and not negative.
    // The comparison also refuses a NaN.
    const bool is_time = record.measured_ms >= 0.0f && record.measured_ms <= ::fixy::max_of<float>;
    if (!is_time) [[unlikely]] {
        return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
    }

    // The plan of the region, and its slots.  A region with no plan binds to no
    // slot table, and it has no slot.
    ::fixy::Option<DagFrameRef<MemoryPlan, Fresh>> plan{};
    ::fixy::View<TensorSlot const> plan_slots{};
    const bool has_plan = record.has_plan;
    if (has_plan) {
        const DagFrameRef<MemoryPlan, Fresh> loaded_plan = frame.template make<MemoryPlan>(a);
        plan = ::fixy::Option<DagFrameRef<MemoryPlan, Fresh>>::some(loaded_plan);
        // The decode of the record refuses a device type that names no enumerator,
        // which would reach the selection of the pool.
        const PlanRecord plan_record = r.read_image(PlanRecord{});
        // The checks of the pool size, of the count of slots, of the count of
        // external slots and of each slot all guard the same thing: a loaded
        // plan goes on to initialise the replay pool, whose own preconditions are
        // only assumptions in a release build. Each bound is taken from the
        // allocator's own constant, or is the structural relation the
        // allocator assumes, so a value that survives here is one the
        // allocator can serve. The pool size bound is inclusive, so only a
        // strictly larger value is refused.
        if (plan_record.pool_bytes > ::crucible::PoolAllocator::kMaxPoolBytes) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::plan_unservable));
        }
        PlanCounts plan_counts{};
        if (!::foundation::core::scatter_fields<PlanRule>(plan_record, *loaded_plan, plan_counts)) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
        }
        const auto [num_slots] = plan_counts;
        if (num_slots > CDAG_MAX_SLOTS) return ::fixy::err(r.reason_or(LoadError::count_above_limit));
        if (!r.has_remaining(num_slots, kTensorSlotWireBytes)) {
            return ::fixy::err(r.reason_or(LoadError::truncated));
        }
        DagFrameRun<TensorSlot, Fresh> slots_run = frame.template array<TensorSlot>(a, num_slots, TensorSlot{});
        const ::fixy::View<TensorSlot> slots = slots_run.view();
        frame.store(loaded_plan, &MemoryPlan::slots, slots_run);
        uint32_t slot_position = 0;
        uint32_t external_slots = 0;
        for (TensorSlot& slot : slots) {
            slot = r.read_image(TensorSlot{});
            // The pool allocator aborts on a slot it cannot serve, so a
            // loaded plan holds only slots that it can serve.
            if (!::crucible::PoolAllocator::can_serve_slot(slot, loaded_plan->pool_bytes)) [[unlikely]] {
                return ::fixy::err(r.reason_or(LoadError::plan_unservable));
            }
            // The ops name a slot by its position, and the replay registers
            // each external slot under its position.  The build of a region
            // gives each slot its position as its id, the planner refuses
            // another id, and the writer writes each slot as it is.  So the
            // load refuses a slot with another id, in place of a replay that
            // reads the slots under other ids.
            if (slot.slot_id != SlotId{slot_position}) [[unlikely]] {
                return ::fixy::err(r.reason_or(LoadError::slot_out_of_place));
            }
            // The build gives a slot a life from its first use to its last one or
            // to a later op, so each life is inside the region.
            if (slot.birth_op.raw() > slot.death_op.raw() || slot.death_op.raw() >= num_ops) [[unlikely]] {
                return ::fixy::err(r.reason_or(LoadError::slot_life_out_of_range));
            }
            if (slot.is_external) ++external_slots;
            ++slot_position;
        }
        if (loaded_plan->num_external != external_slots) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::plan_unservable));
        }
        // The packing gives no byte to two slots that live at one op, and each
        // replay relies on it.  So the load proves it one time for a plan from
        // outside the process.  The proof also refuses a life past the longest
        // region that the build makes.
        for (const PlanFault fault : check_plan_lives(a, slots).err()) {
            return ::fixy::err(r.reason_or(fault == PlanFault::SharedByte ? LoadError::slots_share_a_byte
                                                                          : LoadError::slot_life_out_of_range));
        }
        plan_slots = slots;
    }

    // Why the op at position cannot use the slot of the id, or none.
    //
    // A slot id indexes the replay slot table, and replay checks only that the id is
    // not the none sentinel: the upper bound is a construction-time invariant it
    // assumes rather than tests, so indexing with an out-of-range id reads past the
    // table.  When the region carries a plan the table is built from that plan, so the
    // bound is known here and enforced here.  A region without a plan binds to no
    // table and cannot execute until one is supplied elsewhere, so there is no bound
    // to enforce for it.
    //
    // The plan holds the bytes of a slot for its life alone.  The build ends the life
    // of a slot at its last use or later, so an op that uses a slot outside its life
    // would read or write the bytes of another slot.
    const auto slot_fault = [has_plan, plan_slots](SlotId sid,
                                                   std::size_t position) noexcept -> ::fixy::Option<LoadError> {
        if (!has_plan || !sid.is_valid()) return ::fixy::none;
        CRUCIBLE_LET_ELSE(slot, plan_slots.get(sid.raw()), ::fixy::some(LoadError::slot_out_of_range));
        const bool is_alive = slot->birth_op.raw() <= position && position <= slot->death_op.raw();
        return is_alive ? ::fixy::Option<LoadError>{::fixy::none} : ::fixy::some(LoadError::slot_life_out_of_range);
    };

    // An entry is variable-length, but its fixed part gives a floor per entry,
    // which is enough to reject a declared op count that the remaining bytes
    // cannot possibly hold.
    if (!r.has_remaining(num_ops, kOpMinWireBytes)) {
        return ::fixy::err(r.reason_or(LoadError::truncated));
    }
    DagFrameRun<TraceEntry, Fresh> ops_run = make_op_run(a, frame, num_ops);
    const ::fixy::View<TraceEntry> ops = ops_run.view();
    // The external storages that the tensors before this one name.
    uint32_t num_externals = 0;

    for (std::size_t position = 0; position < num_ops; ++position) {
        // The op, as the holder of the stores of its arrays.
        const auto op = hold_op(ops_run, position);
        TraceEntry& te = *op;
        // The decode of the record refuses a gradient byte other than 0 and 1
        // and a kernel id that names no kernel.  A refused record gives the
        // default one, and its schema hash of zero ends the load below with
        // the reason of the record.
        const OpRecord op_record = r.read_image(OpRecord{});
        const bool is_count_above_limit = op_record.num_inputs > kMaxOpInputs || op_record.num_outputs > kMaxOpOutputs;
        if (is_count_above_limit) return ::fixy::err(r.reason_or(LoadError::count_above_limit));
        // The count of the scalars is the count of the tagged slots, at most
        // kScalarSlots.
        CRUCIBLE_LET_ELSE(tagged, ScalarCount::check(op_record.num_scalar_args),
                          ::fixy::err(r.reason_or(LoadError::count_above_limit)));
        OpCounts counts{};
        if (!::foundation::core::scatter_fields<OpFromRecordRule>(op_record, te, counts)) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
        }
        const auto [num_inputs, num_outputs, num_scalar_args] = counts;
        // The writer writes only the bits of the slots below the count, so a
        // word with a bit of a later slot is not an image that the writer
        // produced.
        if (te.scalar_kinds.first(tagged) != te.scalar_kinds) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
        }
        // The op passes the one validator of an entry, as the entry of the
        // ring that it came from did, before the arrays of its counts take
        // arena memory.  The counts and the data slots passed their tests
        // above, so the validator refuses a schema hash of zero, the sentinel
        // of no schema, on which the content hash and the region cache key.
        {
            TraceRing::Entry probe{};
            probe.schema_hash = te.schema_hash;
            probe.num_inputs = num_inputs;
            probe.num_outputs = num_outputs;
            probe.num_scalar_args = static_cast<uint8_t>(num_scalar_args);
            probe.set_data_slots(te.scalar_kinds.data_slots());
            if (!entry_is_well_formed(probe)) [[unlikely]] {
                return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
            }
        }

        // The bytes that are left hold each tensor of the two counts, so a
        // count that the image does not hold takes no arena memory.
        if (!r.has_remaining(size_t{num_inputs} + num_outputs, kTensorWireBytes)) {
            return ::fixy::err(r.reason_or(LoadError::truncated));
        }

        DagFrameRun<TensorMeta, Fresh> input_metas_run = frame.template array<TensorMeta>(a, num_inputs, TensorMeta{});
        for (TensorMeta& meta : input_metas_run.view()) {
            meta = read_meta(r);
        }

        DagFrameRun<TensorMeta, Fresh> output_metas_run =
            frame.template array<TensorMeta>(a, num_outputs, TensorMeta{});
        for (TensorMeta& meta : output_metas_run.view()) {
            meta = read_meta(r);
        }

        DagFrameRun<int64_t, Fresh> scalar_args_run = frame.template array<int64_t>(a, num_scalar_args, int64_t{0});
        for (int64_t& value : scalar_args_run.view()) {
            value = r.r<int64_t>();
        }
        const auto stored_scalars = TraceEntry::set_scalar_args(frame, op, scalar_args_run);

        // The tail.  The writer writes at most kScalarTailCapacity scalars,
        // each with a kind byte that names a tag and a role, in the order of
        // crucible/ScalarTail.h (TailOrder).  So the load refuses each other
        // image.
        const uint8_t num_tail_scalars = r.r<uint8_t>();
        if (num_tail_scalars > kScalarTailCapacity) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::count_above_limit));
        }
        if (!r.has_remaining(num_tail_scalars, kScalarTailSlotWireBytes)) {
            return ::fixy::err(r.reason_or(LoadError::truncated));
        }
        DagFrameRun<ScalarTailSlot, Fresh> tail_run =
            frame.template array<ScalarTailSlot>(a, num_tail_scalars, ScalarTailSlot{});
        TailOrder order{};
        for (ScalarTailSlot& slot : tail_run.view()) {
            const int64_t value = r.r<int64_t>();
            const uint8_t argument = r.r<uint8_t>();
            const uint8_t kind = r.r<uint8_t>();
            bool is_taken = false;
            for (const ScalarTailSlot named : tail_kind_of(kind)) {
                slot = ScalarTailSlot{.value = value, .position = argument, .tag = named.tag, .role = named.role};
                is_taken = order.take(slot);
            }
            if (!is_taken) [[unlikely]] {
                return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
            }
        }
        if (!order.is_complete()) [[unlikely]] {
            return ::fixy::err(r.reason_or(LoadError::field_out_of_range));
        }
        const auto stored_tail = TraceEntry::set_scalar_tail(frame, op, tail_run);

        // The source of a tensor is an output of an op that runs before this
        // op, an external storage, or none.  A reader that follows an op at or
        // past this position reads an op that runs later, or an op past the
        // region, so the load refuses it, and a port past the outputs of the
        // op.  An output can also name an earlier output of its own op, which
        // has the same storage: own_ports is the count of these.  The build
        // numbers the external storages in the order in which the inputs and
        // the outputs name them first.  So a tensor names an earlier number or
        // the next one, and the load refuses a number past the next one.
        const auto read_source = [&r, &num_externals, ops,
                                  position](uint16_t own_ports) noexcept -> ::fixy::Option<StorageSource> {
            const StorageSource source = r.template read_parsed<uint32_t>(
                [](uint32_t word) noexcept { return StorageSource::from_bits(word); }, StorageSource{});
            const bool is_written_before =
                source.output().is_none_or([ops, position, own_ports](OpOutput const& written) noexcept {
                    if (written.op.raw() == position) return written.port < own_ports;
                    return written.op.raw() < position
                        && ops.get(written.op.raw()).is_some_and([&written](auto const& producer) noexcept {
                               return written.port < producer->num_outputs();
                           });
                });
            const bool is_in_order = source.external().is_none_or(
                [num_externals](ExternalStorage const& storage) noexcept { return storage.raw() <= num_externals; });
            if (!is_written_before || !is_in_order) [[unlikely]]
                return ::fixy::none;
            if (source.external() == ::fixy::some(ExternalStorage{num_externals})) ++num_externals;
            return ::fixy::some(source);
        };
        DagFrameRun<StorageSource, Fresh> input_sources_run =
            frame.template array<StorageSource>(a, num_inputs, StorageSource{});
        for (StorageSource& source : input_sources_run.view()) {
            CRUCIBLE_LET_ELSE(read, read_source(0), ::fixy::err(r.reason_or(LoadError::source_out_of_order)));
            source = read;
        }
        DagFrameRun<StorageSource, Fresh> output_sources_run =
            frame.template array<StorageSource>(a, num_outputs, StorageSource{});
        uint16_t port = 0;
        for (StorageSource& source : output_sources_run.view()) {
            CRUCIBLE_LET_ELSE(read, read_source(port), ::fixy::err(r.reason_or(LoadError::source_out_of_order)));
            source = read;
            ++port;
        }

        DagFrameRun<SlotId, Fresh> input_slot_ids_run = frame.template array<SlotId>(a, num_inputs, SlotId{});
        for (SlotId& slot_id : input_slot_ids_run.view()) {
            const SlotId sid = SlotId{r.r<uint32_t>()};
            for (const LoadError fault : slot_fault(sid, position))
                return ::fixy::err(r.reason_or(fault));
            slot_id = sid;
        }
        const auto stored_inputs =
            TraceEntry::set_inputs(frame, op, input_metas_run, input_sources_run, input_slot_ids_run);

        DagFrameRun<SlotId, Fresh> output_slot_ids_run = frame.template array<SlotId>(a, num_outputs, SlotId{});
        for (SlotId& slot_id : output_slot_ids_run.view()) {
            const SlotId sid = SlotId{r.r<uint32_t>()};
            for (const LoadError fault : slot_fault(sid, position))
                return ::fixy::err(r.reason_or(fault));
            slot_id = sid;
        }
        const auto stored_outputs =
            TraceEntry::set_outputs(frame, op, output_metas_run, output_sources_run, output_slot_ids_run);
        // The four stores fill each array of the entry, so the load forgets none.
        TraceEntry::require_each_run(stored_scalars, stored_tail, stored_inputs, stored_outputs);
    }

    for (const LoadError refusal : r.refusal)
        return ::fixy::err(refusal);

    // The content hash is the region's identity and the key of its kernels
    // in the cache.  The header states it, and the header comes from outside,
    // so the loader folds the operations again and refuses a region whose
    // stated hash is not the hash of its operations.  A peer that could state
    // any hash could make this region take the kernels of another one.
    if (loadable_content_hash(ops, record.numerics) != ::fixy::some(record.content_hash)) [[unlikely]] {
        return ::fixy::err(LoadError::content_hash_mismatch);
    }
    // make_region sets the first schema from the operations, so the field is
    // not free to disagree with them.
    if (record.first_op_schema != first_op_schema_of(ops)) [[unlikely]] {
        return ::fixy::err(LoadError::first_schema_mismatch);
    }
    // The checksum covers the fields that no fold covers (the checksum of a
    // region image).  It comes after the checks of the fields, so a field that
    // a check refuses keeps its reason.
    for (const LoadError fault : checksum_fault(image, r.pos))
        return ::fixy::err(fault);

    // A new node holds no continuation, and the caller links it.  The checks above
    // took the kind of the header, and a counter at zero advances to each value, so
    // the rule refuses nothing here.
    const DagFrameRef<RegionNode, Fresh> node = mint_dag_node<RegionNode>(a, frame);
    RegionFacts facts{};
    if (!::foundation::core::scatter_fields<RegionFromRecordRule>(record, *node, facts)) [[unlikely]] {
        return ::fixy::err(LoadError::field_out_of_range);
    }
    frame.store(node, &RegionNode::ops, ops_run);
    // The plan of the image is a node of this frame, so frame.store links it.
    for (DagFrameRef<MemoryPlan, Fresh> const& image_plan : plan)
        frame.store(node, &RegionNode::plan, image_plan);
    // The node is rebuilt from Cipher bytes, and the fold above matched the
    // content hash that the image records, so it crosses the edge to Loaded.
    return ::fixy::mint_tagged<::fixy::tags::source::Replayed>(node.weaken())
        .template retag<::fixy::tags::source::Loaded>();
}

}  // namespace detail_ser

// Gives the region of the image, or the reason that refused the image: a
// parse error, a version mismatch, a count or a plan past its bound, or a
// content hash that the operations do not fold to.  An image with one fault gives
// the reason of that fault.  The load judges the fixed part of the region, of its
// plan and of each op as a whole before the bounds of its counts, so a part with
// two faults can give the reason of the later one.  The load opens one frame on the
// arena, and it builds each structure of the region in that frame.  The result is a
// family Ref, so no slot of another frame takes the loaded node.
CRUCIBLE_COLD [[nodiscard]] inline ::fixy::Result<LoadedRegionNode, LoadError>
deserialize_region(::foundation::effects::Alloc a, ::fixy::View<const std::byte> image,
                   ::fixy::BumpArena<DagArena>& arena) {
    return ::foundation::core::with_arena_frame(
        arena, [a, image](auto& frame) noexcept { return detail_ser::read_region_(a, image, frame); });
}

// The fault of a stored image of the region of hash, or none, with no parse of
// its body: a header of a region of this version, the content hash hash in
// that header, and the checksum at the end (the checksum of a region image).
// The object store reads it before it counts an object that a writer stored
// as durable, so a torn or a cut object does not count.  A hostile writer can
// compute the checksum, so the load of deserialize_region stays the check of
// the fields.  Complexity: linear in the size of the image.
[[nodiscard]] inline ::fixy::Option<LoadError> stored_region_fault(::fixy::View<const std::byte> image,
                                                                   ContentHash hash) {
    using namespace detail_ser;
    Reader r{.image = image};
    const Header hdr = read_header(r);
    for (const LoadError fault : header_fault(r, hdr, TraceNodeKind::REGION))
        return ::fixy::some(fault);
    if (hdr.content_hash != hash) return ::fixy::some(LoadError::object_hash_mismatch);
    if (image.size() < kHeaderWireBytes + kRegionChecksumBytes) return ::fixy::some(LoadError::truncated);
    return checksum_fault(image, image.size() - kRegionChecksumBytes);
}

// Writes the image of the branch into the first bytes of the run of image,
// the ViewMut of a frame.  Returns the byte count written, or zero if image
// was too small.  The serialize reads the branch only as const.
template <class Branch, ::foundation::brand::IsBrand Brand, class ImageBrand, std::size_t Extent>
    requires SerializedNode<Branch, BranchNode>
[[nodiscard]] inline size_t serialize_branch(::fixy::Ref<Branch, Brand> node,
                                             ::fixy::ViewMut<std::byte, ImageBrand, Extent> image) {
    return detail_ser::write_branch_image(*node, std::move(image));
}

// The resolver turns each persisted merkle hash back into a node of the frame,
// or into no node.  Gives the branch, or the reason that refused the image: a
// parse error, a version mismatch, a count past its bound, or arms out of the
// order of their values.  The branch and the target of each arm are in the
// arena of the frame.
template <class Fresh, typename Resolve>
    requires std::is_invocable_r_v<::fixy::Option<DagFrameRef<TraceNode, Fresh>>, Resolve&, MerkleHash>
[[nodiscard]] ::fixy::Result<DagFrameRef<BranchNode, Fresh>, LoadError>
deserialize_branch(::foundation::effects::Alloc a, ::fixy::View<const std::byte> image, DagFrame<Fresh>& frame,
                   Resolve&& resolve) {
    Resolve resolver = std::forward<Resolve>(resolve);
    using namespace detail_ser;
    Reader r{.image = image};

    const Header hdr = read_header(r);
    for (const LoadError fault : header_fault(r, hdr, TraceNodeKind::BRANCH))
        return ::fixy::err(fault);
    // The header's content-hash field holds the continuation's merkle hash.

    const Guard guard = r.read_image(Guard{});

    const uint32_t num_arms = r.r<uint32_t>();
    if (num_arms > CDAG_MAX_BRANCH_ARMS) return ::fixy::err(r.reason_or(LoadError::count_above_limit));

    // Reject a truncated body before growing the arena for the arms. The wire
    // cost is spelled out rather than taken from the in-memory arm: the two
    // sizes coincide today, but the in-memory arm holds a resolved link
    // where the wire holds a hash, so only one of them is the file's business.
    constexpr size_t kArmWireBytes = sizeof(int64_t) + sizeof(uint64_t);
    if (!r.has_remaining(num_arms, kArmWireBytes)) {
        return ::fixy::err(r.reason_or(LoadError::truncated));
    }

    const DagFrameRef<BranchNode, Fresh> node = mint_dag_node<BranchNode>(a, frame);
    node->merkle_hash = hdr.merkle_hash;
    // A new node holds no continuation, and the caller resolves it separately.
    node->guard = guard;
    DagFrameRun<BranchNode::Arm, Fresh> arms = frame.template build_array<BranchNode::Arm>(
        a, ::fixy::ElementCount{num_arms}, [](::fixy::RunStart) noexcept { return BranchNode::Arm{}; });
    frame.store(node, &BranchNode::arm_run, arms);
    // The resolver gives a node of the frame, so frame.store links it to the
    // arm.  An arm with no resolved node keeps its empty target.
    for (size_t index = 0; index < num_arms; ++index) {
        const auto arm =
            arms.element(::fixy::RunStart{::fixy::ElementCount{index}}).expect("the run holds each arm of the image");
        arm->value = r.r<int64_t>();
        const MerkleHash target_h = MerkleHash{r.r<uint64_t>()};
        const ::fixy::Option<DagFrameRef<TraceNode, Fresh>> target = resolver(target_h);
        for (DagFrameRef<TraceNode, Fresh> const& resolved : target)
            frame.store(arm, &BranchNode::Arm::target, resolved);
    }

    // Replay finds an arm by binary search on the value, so an image with
    // unsorted arms would route a guard outcome to the wrong target.
    for (const LoadError refusal : r.refusal)
        return ::fixy::err(refusal);
    if (!node->are_arms_sorted_by_value()) return ::fixy::err(LoadError::arms_unsorted);
    return node;
}

// The branch with no resolver: the target of each arm stays empty, and the
// caller resolves the targets later.
template <class Fresh>
[[nodiscard]] ::fixy::Result<DagFrameRef<BranchNode, Fresh>, LoadError>
deserialize_branch(::foundation::effects::Alloc a, ::fixy::View<const std::byte> image, DagFrame<Fresh>& frame) {
    return deserialize_branch(a, image, frame,
                              [](MerkleHash) noexcept { return ::fixy::Option<DagFrameRef<TraceNode, Fresh>>{}; });
}

}  // namespace crucible
