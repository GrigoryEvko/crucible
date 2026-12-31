// The members of crucible/Cipher.h that read or write files, and the members
// that encode a region or a session-event batch.  The header keeps the
// members that a context parameterizes.

#include <crucible/Cipher.h>

#include <crucible/MerkleDag.h>
#include <crucible/Serialize.h>
#include <crucible/cipher/CipherDurable.h>
#include <crucible/cipher/FederationProtocol.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Sort.h>
#include <foundation/os/PathText.h>
#include <foundation/reflect/Mix.h>

#include <cstring>
#include <span>
#include <vector>

namespace crucible {

namespace detail_store_open {

// The id that the next open of a store takes.  One count for the process, whatever shared
// library opens the store, so no two opens have one id.  The id zero names no open, so
// the count starts at one.  Only Cipher::read_root_state_ changes it.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::Atomic<std::uint64_t> next_open{std::uint64_t{1}};

}  // namespace detail_store_open

namespace {

// The path of an entry under the root of the store, with no leading slash,
// because each file call reads it relative to the descriptor of the root.
// The longest is the directory of the events of a session: "session_events/"
// (15) and 16 digits, 31 characters.  The durable replace of fixy/os/Fs.h
// makes the temporary name of a write.
using EntryPath = ::foundation::os::PathText<64>;

// The name of the shard directory of the object of hash under objects: the
// first two hexadecimal digits of the hash.
using ShardName = ::foundation::os::PathText<2>;

// The name of the object of hash in its shard directory: the last fourteen
// hexadecimal digits of the hash.
using LeafName = ::foundation::os::PathText<14>;

// The name of the directory of the events of a session under
// session_events: the sixteen hexadecimal digits of the session.
using SessionName = ::foundation::os::PathText<16>;

// The text whose 32 bytes are the key of the session-event batches.
constexpr ::fixy::TextView kSessionEventBatchKeyText{"crucible cipher session events 2"};

constexpr ::foundation::core::KeyedHashKeyBytes kSessionEventBatchHashKey =
    detail_ser::key_of_text(kSessionEventBatchKeyText);

[[nodiscard]] ShardName object_shard_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<ShardName::capacity>(::fixy::HexText<2>{hash >> 56U});
}

[[nodiscard]] LeafName object_leaf_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<LeafName::capacity>(::fixy::HexText<14>{hash});
}

// The entry of the object of hash: "objects/<2 digits>/<14 digits>", the
// sixteen hexadecimal digits of the hash.
[[nodiscard]] EntryPath object_entry_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<EntryPath::capacity>(::fixy::TextLiteral{"objects/"}, object_shard_(hash),
                                                            ::fixy::TextLiteral{"/"}, object_leaf_(hash));
}

[[nodiscard]] SessionName session_name_(::fixy::session::SessionTagId session) noexcept {
    return ::foundation::os::join_path<SessionName::capacity>(::fixy::HexText<16>{session.raw()});
}

// The entry of the directory of the events of a session:
// "session_events/<16 digits>".
[[nodiscard]] EntryPath session_entry_(::fixy::session::SessionTagId session) noexcept {
    return ::foundation::os::join_path<EntryPath::capacity>(::fixy::TextLiteral{"session_events/"},
                                                            session_name_(session));
}

// The sixteen hexadecimal digits of value, in lower case.
[[nodiscard]] ::fixy::FixedText<16> hex_digits_(std::uint64_t value) noexcept {
    return ::fixy::join_text<16>(::fixy::HexText<16>{value});
}

// Gives the result of call for the context of the caller.  The context is
// one of three types, so the call compiles one time for each capability.  It
// does not throw when no form of call throws.
template <class Call>
[[nodiscard]] auto with_file_ctx_(Cipher::FileCtx const& file_ctx,
                                  Call const& call) noexcept(noexcept(file_ctx.match(call, call, call))) {
    return file_ctx.match(call, call, call);
}

// The commit of an object and of a session-event batch.  Their content names them, so
// a sound entry at the name does not change: the commit keeps it and gives
// ReplaceOutcome::kept_entry, and the caller checks the entry.
using EntryCommit = ::fixy::fs::atomicity::RenameAt2NoReplace;

// True for the one fault of an EntryCommit that no later try repairs: the file system of
// the store has no call that keeps an entry (DurableStep::keep of fixy/os/Fs.h).  Another
// step can give the same errno, and then the reason is another one.
[[nodiscard]] bool has_no_keep_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::keep;
}

// The reason of a store whose EntryCommit gave fault.
[[nodiscard]] StoreError store_error_of_(::fixy::fs::DurableFault fault) noexcept {
    return has_no_keep_(fault) ? StoreError::no_keep_commit : StoreError::write_failed;
}

// One name of an entry in a directory: a constant text with no slash.  The
// constructor is consteval, so a name with a slash does not compile.  Thus
// the fsync of the parent of a file that append_entry_at_ writes reaches the
// directory that holds the file.
class EntryName final {
public:
    consteval explicit EntryName(::fixy::CText name) noexcept : name_{name} {
        if (::fixy::find(name.view(), '/').is_some()) ::fixy::fatal("an entry name is one name, with no slash");
    }

    [[nodiscard]] constexpr ::fixy::CText text() const noexcept { return name_; }

private:
    ::fixy::CText name_{};
};

// Durable append for the files that only grow: the log of the commits and
// the index of a session.  Each record is one frame of the framed log of
// fixy/os/Fs.h, whose payload is the text of the record.  The record of the
// log has a line of at most 58 bytes for each commit of a group, and a record
// of the index has at most 79 bytes.
//
// The framed log holds the steps.  Its mint syncs dir before it writes the
// header of a new file, so the entry of the file is durable before its first
// record.  Before the append, it cuts a torn last frame or syncs the frames
// that another writer left.  Each append writes the frame and syncs it.  A failed
// write cuts the file back to its whole frames.  A failed sync poisons the
// file for the process, so each next append and each next open of a store on
// the file gives the step poisoned.  A frame that is damaged with data after
// it refuses the mint with the step corrupt, and the append writes nothing.
// A record that would take the file past most, the bound of its reader, gives
// the step log_size and writes nothing.
//
// Write-tmp-and-rename is the alternative and it loses here: logs grow to many
// megabytes and a rename does not compose with an append.  A crash can
// tear a record, and the read of the framed log skips a torn last frame.
// The commit of a torn record did not happen, and HEAD did not move, because
// a commit writes HEAD only after its log record is durable.
//
// One writer appends to a file at a time: the log has the one owner of the
// store, and the index of a session has the one writer of the session.
// Unit only when the record bytes and the entry of the file are durable.
template <class Ctx>
[[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::fs::DurableFault>
append_entry_at_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, EntryName name, ::fixy::TextView record,
                 ::fixy::ByteCount most) noexcept {
    return ::fixy::fs::mint_framed_log_at(ctx, dir.ref(), name.text())
        .and_then([&ctx, record, most](::fixy::fs::FramedLog log) noexcept {
            return ::fixy::fs::append_frame(ctx, std::move(log), record, most);
        })
        .map([&ctx](::fixy::fs::FramedLog log) noexcept {
            ::fixy::fs::close_framed_log(ctx, std::move(log));
            return ::fixy::Unit{};
        });
}

// True when fault is the refusal of an append that would take its file past its bound.
[[nodiscard]] bool is_full_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::log_size;
}

// True when fault is the refusal of a poisoned log.
[[nodiscard]] bool is_poisoned_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::poisoned;
}

// True when fault is the open of a file that does not exist.
[[nodiscard]] bool is_missing_file_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::open && fault.error == ::foundation::os::Errno::enoent;
}

// True when fault is the refusal of the host of the memory of a read.
[[nodiscard]] bool is_out_of_memory_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.error == ::foundation::os::Errno::enomem;
}

// True when fault is the refusal of a framed log for its bytes: a damaged
// frame, or a header that is no header of a framed log.
[[nodiscard]] bool is_damaged_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::corrupt || fault.step == ::fixy::fs::DurableStep::format;
}

// True when fault is the refusal of a framed log of an earlier or a later version.
[[nodiscard]] bool is_of_another_version_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::format && fault.error == ::foundation::os::Errno::eopnotsupp;
}

// What a read past the damage of a framed log found, or no byte and no damage
// for a read that gave a fault.
[[nodiscard]] ::fixy::fs::FramesPastDamage
past_damage_of_(::fixy::Result<::fixy::fs::FramesPastDamage, ::fixy::fs::DurableFault> const& read) noexcept {
    return read.match([](::fixy::fs::FramesPastDamage const& found) noexcept { return found; },
                      [](::fixy::fs::DurableFault const&) noexcept { return ::fixy::fs::FramesPastDamage{}; });
}

// Opens the directory at path under dir, and gives an empty handle when it
// does not open.
template <class Ctx>
[[nodiscard]] ::fixy::fs::DirectoryHandle open_level_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir,
                                                      ::fixy::CText path) noexcept {
    return ::fixy::fs::open_directory_at(ctx, dir.ref(), path)
        .match([](::fixy::fs::DirectoryHandle opened) { return opened; },
               [](::foundation::os::Errno) { return ::fixy::fs::DirectoryHandle{}; });
}

// Makes the directory name under dir when it is missing, and syncs dir.  A new
// directory is a new entry of dir, and the sync of dir makes that entry
// durable.  The sync runs also when the directory is there, because the
// process that made it can have ended before its own sync.  False for a sync
// that fails.  An entry at name that is no directory shows only in its open.
template <class Ctx>
[[nodiscard]] bool make_durable_directory_at_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir,
                                              ::fixy::CText name) noexcept {
    static_cast<void>(::fixy::fs::make_directory_at(ctx, dir.ref(), name).is_ok());
    return ::fixy::fs::sync<::fixy::fs::sync_op::FsyncParentDir>(ctx, dir.ref()).is_ok();
}

// Makes the directory name under dir durable (make_durable_directory_at_), and
// opens it.  An empty handle stands for a directory that does not open, or for
// a sync that fails.  The store owns each directory that it opens here.
template <class Ctx>
[[nodiscard]] ::fixy::fs::DirectoryHandle
open_durable_directory_at_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name) noexcept {
    if (!make_durable_directory_at_(ctx, dir, name)) return ::fixy::fs::DirectoryHandle{};
    return open_level_(ctx, dir, name);
}

// The reason of the error of a make or an open of a part of the root.
[[nodiscard]] Cipher::OpenError open_error_of_(::foundation::os::Errno error) noexcept {
    using ::foundation::os::Errno;
    if (error == Errno::enoent) return Cipher::OpenError::missing;
    if (error == Errno::enotdir || error == Errno::eloop) return Cipher::OpenError::not_a_directory;
    if (error == Errno::eacces || error == Errno::eperm) return Cipher::OpenError::no_permission;
    return Cipher::OpenError::open_failed;
}

// The bytes of path under dir, when the file holds more than zero and at
// most maximum bytes.  A file that does not open gives file_open_failed, and a
// file of another size or a short read gives file_size.  Complexity: one
// read of the file.
template <class Ctx>
[[nodiscard]] ::fixy::Result<::fixy::HeapArray<std::byte>, LoadError>
read_batch_at_(Ctx const& ctx, ::foundation::effects::Alloc allocation, ::fixy::fs::DirectoryHandle const& dir,
               ::fixy::CText path, std::size_t maximum) noexcept {
    CRUCIBLE_TRY(opened, ::fixy::fs::mint_file_at<::fixy::fs::read_only>(ctx, dir.ref(), path)
                             .map_err([](::foundation::os::Errno) noexcept { return LoadError::file_open_failed; }));
    const ::fixy::fs::FileOf<::fixy::fs::read_only> file = std::move(opened).consume();
    const std::int64_t size = ::fixy::fs::file_size(ctx, file.ref()).value_or(::fixy::fs::FileOffset{0}).raw();
    if (size <= 0 || static_cast<std::uint64_t>(size) > maximum) {
        return ::fixy::err(LoadError::file_size);
    }
    // The size comes from the file, so a host with no storage for it refuses
    // the read with storage_refused, and the process goes on.
    const ::fixy::ElementCount byte_count{static_cast<std::size_t>(size)};
    CRUCIBLE_TRY(bytes, ::fixy::try_mint_heap_array_zeroed<std::byte>(allocation, byte_count)
                            .map_err([](::fixy::AllocError) noexcept { return LoadError::storage_refused; }));
    auto [count_read, filled] = ::fixy::with_mut(std::move(bytes), [&ctx, &file](auto run) noexcept {
        return ::fixy::fs::read_full(ctx, file.ref(), std::move(run)).value_or(0);
    });
    if (count_read != filled.size()) {
        return ::fixy::err(LoadError::file_size);
    }
    return std::move(filled);
}

// True when the object leaf in shard_dir is a sound stored image of the region
// of hash (stored_region_fault of crucible/Serialize.h).  An object that a
// crash or a second writer cut, or that holds the bytes of another hash, is
// not sound, so the store does not count it as durable.  Complexity: one read
// of the object and linear in its size.
template <class Ctx>
[[nodiscard]] bool is_sound_object_(Ctx const& ctx, ::foundation::effects::Alloc allocation,
                                    ::fixy::fs::DirectoryHandle const& shard_dir, ::fixy::CText leaf,
                                    ContentHash hash) noexcept {
    const ::fixy::Result<::fixy::HeapArray<std::byte>, LoadError> read =
        read_batch_at_(ctx, allocation, shard_dir, leaf, Cipher::MAX_OBJECT_BYTES);
    return read.is_ok_and([hash](::fixy::HeapArray<std::byte> const& bytes) noexcept {
        return stored_region_fault(bytes.view(), hash).is_none();
    });
}

// The image of the object of region, or the reason that no load would take it.  A commit
// of a StoredObject must give a head that loads.  So the store writes no region that no load
// takes: an image past the bound of a load, more ops than a load takes, or a hash that is
// not the fold of the load.  The build of a region in the background pipeline holds the
// other claims that a load checks, and the store does not check them for a region that a
// caller made by hand.  Complexity: linear in the ops of the region and in the image.
[[nodiscard]] ::fixy::Result<::fixy::HeapArray<std::byte>, StoreError>
loadable_image_(::foundation::effects::Alloc allocation, RegionNode const& region) noexcept {
    const ::fixy::ByteCount image_size = region_image_size(region);
    if (!Cipher::is_loadable_size(::fixy::ElementCount{region.num_ops()}, image_size)) {
        return ::fixy::err(StoreError::unloadable_size);
    }
    if (loadable_content_hash(region.ops.view(), region.numerics) != ::fixy::some(region.content_hash)) {
        return ::fixy::err(StoreError::unloadable_hash);
    }
    auto [written_bytes, image] =
        ::fixy::with_mut(::fixy::mint_heap_array(allocation,
                                                 ::fixy::HeapCount<std::byte>::expect_fits(
                                                     image_size.raw(), "the image of a region fits a layout"),
                                                 std::byte{0}),
                         [&region](auto run) noexcept { return serialize_region(::fixy::to(region), std::move(run)); });
    CRUCIBLE_FATAL_INVARIANT(written_bytes == image_size.raw());
    return std::move(image);
}

// An owned copy of bytes in new storage of allocation.  Complexity: one
// allocation and a copy of each byte.
[[nodiscard]] ::fixy::HeapArray<std::byte> copy_bytes_(::foundation::effects::Alloc allocation,
                                                       ::fixy::View<const std::byte> bytes) noexcept {
    return ::fixy::mint_heap_array_copy<std::byte>(allocation, bytes);
}

// The characters of the payload of a frame of the log or of an index.  The
// bytes come from a file, so each parse checks each character.
[[nodiscard]] ::fixy::TextView record_text_(::fixy::View<std::byte const> payload) noexcept {
    return ::foundation::core::mint_text_of_bytes(payload).characters();
}

// The text before the first comma of a text, and the text after it, or
// none when the text holds no comma.
struct CommaSplit {
    ::fixy::TextView head{};
    ::fixy::TextView tail{};
};

[[nodiscard]] ::fixy::Option<CommaSplit> split_at_comma_(::fixy::TextView text) noexcept {
    const std::size_t comma = ::fixy::find(text, ',').value_or(text.size());
    if (comma == text.size()) return ::fixy::none;
    return ::fixy::some(CommaSplit{
        .head = text.window(0, comma).value_or(::fixy::TextView{}),
        .tail = text.window(comma + 1, text.size() - comma - 1).value_or(::fixy::TextView{}),
    });
}

// The value of a field of decimal digits.  The parse of the base reads a
// "0x" prefix as hexadecimal digits, and a field of the store holds no
// prefix, so a field with the prefix gives none.
[[nodiscard]] ::fixy::Option<std::uint64_t> parse_decimal_(::fixy::TextView field) noexcept {
    if (::fixy::starts_with(field, "0x")) return ::fixy::none;
    return ::fixy::parse<std::uint64_t>(field).ok();
}

// The value of a field of bare hexadecimal digits.
[[nodiscard]] ::fixy::Option<std::uint64_t> parse_hex_field_(::fixy::TextView field) noexcept {
    return ::foundation::core::parse_hex<std::uint64_t>(field).ok();
}

// The most regions of one group of a commit of many regions.  Each of them has an entry in
// the ring of the group, and a line in the frame of the group.
constexpr std::size_t kGroupRegions = 64;

// One line of the head log: "<step>,<16 hexadecimal digits>,<order>".  The payload of a frame
// is the line of one commit, or the lines of a group of commits with a newline between two of
// them.
struct LogLine {
    std::uint64_t step = 0;
    std::uint64_t hash = 0;
    std::uint64_t order = 0;
};

// The bytes of the longest line with its newline: 20 digits of a step, a comma, the hash, a
// comma, and 20 digits of an order.  One frame holds the lines of a group.
constexpr std::size_t kLineBytes = 20 + 1 + 16 + 1 + 20 + 1;
static_assert(kGroupRegions * kLineBytes <= ::fixy::fs::kMaxFramePayload);

// The most commits that bytes of whole frames hold, and at least one for a part of a frame.
// The shortest line has a step of one digit, a comma, the hash, a comma, an order of one digit
// and a newline, which the last line of a frame does not have.  Each frame has the same bytes
// beside its lines, so the frames with the most lines hold the most commits.
[[nodiscard]] constexpr std::uint64_t most_commits_in_(std::size_t bytes) noexcept {
    constexpr std::size_t kShortestLine = 1 + 1 + 16 + 1 + 1 + 1;
    constexpr std::size_t kBesideLines = ::fixy::fs::kFrameOverheadBytes - 1;
    constexpr std::size_t kFullFrame = kBesideLines + kGroupRegions * kShortestLine;
    const std::size_t rest = bytes % kFullFrame;
    const std::size_t in_rest = rest > kBesideLines ? (rest - kBesideLines) / kShortestLine : 0;
    return bytes / kFullFrame * kGroupRegions + (rest == 0 ? 0 : ::fixy::max(std::size_t{1}, in_rest));
}

// Gives each line of the payload of a frame of the log to take, in order.  take gives
// Visit::stop to end the walk.  A frame has at most kGroupRegions lines, so the text after the
// line before the last one goes to take as one line, which then does not parse.  Complexity:
// linear in the payload.
template <class Take>
[[nodiscard]] ::foundation::os::Visit for_each_log_line_(::fixy::View<std::byte const> payload,
                                                         Take const& take) noexcept {
    ::fixy::TextView rest = record_text_(payload);
    for (std::size_t line = 1;; ++line) {
        const std::size_t end = line == kGroupRegions ? rest.size() : ::fixy::find(rest, '\n').value_or(rest.size());
        if (take(rest.window(0, end).value_or(::fixy::TextView{})) == ::foundation::os::Visit::stop) {
            return ::foundation::os::Visit::stop;
        }
        if (end == rest.size()) return ::foundation::os::Visit::proceed;
        rest = rest.window(end + 1, rest.size() - end - 1).value_or(::fixy::TextView{});
    }
}

// The start of the second name of a damaged log (log_aside_name of fixy/os/Fs.h), and
// the most entries of a root that an open lists.
constexpr ::fixy::TextView kSetAsidePrefix{"log.damaged-"};
constexpr ::foundation::os::EntryBound kRootEntryBound = ::foundation::os::EntryBound::constant<65536>();

[[nodiscard]] ::fixy::Option<LogLine> parse_log_line_(::fixy::TextView line) noexcept {
    CRUCIBLE_TRY(first_split, split_at_comma_(line));
    CRUCIBLE_TRY(hash_split, split_at_comma_(first_split.tail));
    CRUCIBLE_TRY(step, parse_decimal_(first_split.head));
    CRUCIBLE_TRY(hash, parse_hex_field_(hash_split.head));
    CRUCIBLE_TRY(order, parse_decimal_(hash_split.tail));
    return ::fixy::some(LogLine{.step = step, .hash = hash, .order = order});
}

// The reason that the load of the head log skips a line.
enum class LogLineSkip : std::uint8_t {
    // The line is not a decimal step, a hexadecimal hash and a decimal
    // order, each after a comma but the first.
    malformed,
    // The step is above Cipher::MAX_COMMIT_STEP.
    step_above_limit,
    // The order is above Cipher::MAX_COMMIT_ORDER.
    order_above_limit,
    // The hash is zero, the sentinel of no content, and no commit names it.
    zero_hash,
    // The step is below the step of the last line that the load took.
    step_order,
    // The order is not above the order of the last line that the load took.
    order_not_growing,
};

// The text of a reason, for the report of a skipped line.
[[nodiscard]] ::fixy::TextView log_line_skip_text_(LogLineSkip reason) noexcept {
    switch (reason) {
        case LogLineSkip::malformed:
            return ::fixy::TextView{"the line is not a decimal step, a hexadecimal hash and a decimal order"};
        case LogLineSkip::step_above_limit:
            return ::fixy::TextView{"the step is above MAX_COMMIT_STEP"};
        case LogLineSkip::order_above_limit:
            return ::fixy::TextView{"the order is above MAX_COMMIT_ORDER"};
        case LogLineSkip::zero_hash:
            return ::fixy::TextView{"the hash is zero, and no commit names the hash zero"};
        case LogLineSkip::step_order:
            return ::fixy::TextView{"the step is below the step of the last line that the load took"};
        case LogLineSkip::order_not_growing:
            return ::fixy::TextView{"the order is not above the order of the last line that the load took"};
        default:
            ::fixy::unreachable();
    }
}

// One line of a session-event index, the payload of one frame:
// "<first_step>,<last_step>,<count>,<16 hexadecimal digits>".
struct IndexLine {
    std::uint64_t first = 0;
    std::uint64_t last = 0;
    std::uint64_t count = 0;
    std::uint64_t hash = 0;

    [[nodiscard]] constexpr bool operator==(IndexLine const& other) const noexcept = default;
};

[[nodiscard]] ::fixy::Option<IndexLine> parse_index_line_(::fixy::TextView line) noexcept {
    CRUCIBLE_TRY(first_split, split_at_comma_(line));
    CRUCIBLE_TRY(last_split, split_at_comma_(first_split.tail));
    CRUCIBLE_TRY(count_split, split_at_comma_(last_split.tail));
    CRUCIBLE_TRY(first, parse_decimal_(first_split.head));
    CRUCIBLE_TRY(last, parse_decimal_(last_split.head));
    CRUCIBLE_TRY(count, parse_decimal_(count_split.head));
    CRUCIBLE_TRY(hash, parse_hex_field_(count_split.tail));
    // The highest value of the word is no step of a log (next_step_ of
    // fixy/session/EventLog.h).
    if (first > last || last == ::fixy::max_of<std::uint64_t>) return ::fixy::none;
    return ::fixy::some(IndexLine{.first = first, .last = last, .count = count, .hash = hash});
}

// The lines of an index in the order of their first steps, and two lines with the same
// first step in the order of the file.  The list of the lines ends here, so the load holds
// one copy of them.  Complexity: the complexity of a stable sort, with two arrays of the
// count of the lines.
[[nodiscard]] ::fixy::HeapArray<IndexLine> sort_index_lines_(::foundation::effects::Alloc allocation,
                                                             ::fixy::SegmentList<IndexLine> lines) noexcept {
    const auto count =
        ::fixy::HeapCount<IndexLine>::expect_fits(lines.size(), "the lines of a read index fit a layout");
    ::fixy::HeapArray<IndexLine> sorted = ::fixy::mint_heap_array(allocation, count, IndexLine{});
    std::size_t place = 0;
    for (IndexLine const& line : lines) {
        sorted.set(place, line);
        ++place;
    }
    ::fixy::HeapArray<IndexLine> room = ::fixy::mint_heap_array(allocation, count, IndexLine{});
    bool is_sorted = false;
    sorted = ::fixy::with_mut(std::move(sorted), [&room, &is_sorted](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run, &is_sorted](auto scratch) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(scratch),
                                                        ::foundation::core::order_by_key(&IndexLine::first))
                            .is_ok();
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_sorted);
    return sorted;
}

// The name of the batch file of hash in its session directory:
// "<16 hexadecimal digits>.cfed".
[[nodiscard]] EntryPath batch_entry_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<EntryPath::capacity>(::fixy::HexText<16>{hash}, ::fixy::TextLiteral{".cfed"});
}

}  // namespace

template <class Commit, class Ctx, class Content>
::fixy::Result<::fixy::fs::DurableCommitted<Commit>, ::fixy::fs::DurableFault>
Cipher::put_file_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name,
                  Content content) noexcept {
    namespace fs = ::fixy::fs;
    bool has_exclusive_name = false;
    auto placed = fs::mint_durable_file_at<Commit>(ctx, proc_root_.ref(), dir.ref())
                      .and_then([&ctx, content, &has_exclusive_name](
                                    fs::DurableFile<fs::durable_state::Open, Commit> opened) noexcept {
                          has_exclusive_name = opened.has_exclusive_name();
                          return fs::write_full(ctx, std::move(opened), content);
                      })
                      .and_then([&ctx](fs::DurableFile<fs::durable_state::Written, Commit> written) noexcept {
                          return fs::sync(ctx, std::move(written));
                      })
                      .and_then([this, &ctx, name](fs::DurableFile<fs::durable_state::Synced, Commit> synced) noexcept {
                          return fs::commit_at(ctx, proc_root_.ref(), std::move(synced), name);
                      });
    remove_left_names_once_(ctx, has_exclusive_name);
    return placed;
}

template <class Ctx>
void Cipher::remove_left_names_once_(Ctx const& ctx, bool has_exclusive_name) noexcept {
    if (!has_exclusive_name || has_removed_left_names_) return;
    has_removed_left_names_ = true;
    static_cast<void>(::fixy::fs::remove_left_names(ctx, root_lock_, root_directory_.ref()).is_ok());
}

bool Cipher::is_loadable_size(::fixy::ElementCount ops, ::fixy::ByteCount image) noexcept {
    return ops.raw() <= CDAG_MAX_OPS && image.raw() <= MAX_OBJECT_BYTES;
}

// Each receiver of an open view below takes OpenView, the view on the erased
// identity that mint_open_view gives.  The bodies are in this file and are not
// templates, so no receiver can take the brand of a caller.
StoreResult Cipher::store_(FileCtx const& file_ctx, OpenView const&, ContentAddressedRegionPayload payload) {
    CRUCIBLE_LET_ELSE(held, payload.get(), ::fixy::err(StoreError::no_payload));
    const RegionNode& region = *held;
    const ContentHash hash = region.content_hash;
    if (!hash) return ::fixy::err(StoreError::no_payload);
    // A child after a fork owns no store, so it writes nothing.
    if (!root_lock_.is_of_this_process()) return ::fixy::err(StoreError::forked_child);
    const StoredObject stored{hash, open_id_};

    // The object is objects/<shard>/<leaf>.  The shard directory holds the
    // objects of one first byte of the hash, and it holds the rename of the
    // object, so its sync makes the object durable.  The open makes the
    // shard when it is missing and syncs objects, which holds the shard.
    const ShardName shard = object_shard_(hash.raw());
    const LeafName leaf = object_leaf_(hash.raw());
    const ::fixy::fs::DirectoryHandle shard_dir = with_file_ctx_(file_ctx, [&](auto ctx) {
        return open_durable_directory_at_(ctx, open_level_(ctx, root_directory_, "objects"), shard.c_text());
    });
    if (!shard_dir.is_open()) return ::fixy::err(StoreError::directory_failed);

    // An object of the hash that is there counts as durable only when it is
    // a sound image of the hash: a crash or a second writer can leave a cut
    // object.  The durable file of fixy/os/Fs.h puts a name on an object only
    // after the sync of its bytes, so the bytes of each entry are on the disk.
    // A sync of the bytes here would prove nothing: after a failed writeback
    // of another process, Linux marks the pages clean, and the sync gives
    // zero.  The entry can still be only in memory: its writer can have ended
    // before the sync of the shard.  So the skip path syncs the shard.
    const auto is_sound_and_flushed = [&](auto ctx) {
        return is_sound_object_(ctx, allocation_, shard_dir, leaf.c_text(), hash)
            && ::fixy::fs::sync<::fixy::fs::sync_op::FsyncParentDir>(ctx, shard_dir.ref()).is_ok();
    };
    const bool is_present = with_file_ctx_(file_ctx, [&](auto const& ctx) {
        return ::fixy::fs::has_entry_at(ctx, shard_dir.ref(), leaf.c_text()).value_or(false);
    });
    if (is_present && with_file_ctx_(file_ctx, is_sound_and_flushed)) return stored;

    // The store that wrote an object checked it, so the checks and the image stand on the
    // path of a write alone.
    CRUCIBLE_TRY(image, loadable_image_(allocation_, region));
    const ::fixy::View<const std::byte> written = image.view();

    // The write puts the image in a temporary file of this writer in the
    // shard, flushes its bytes, renames it onto the object, and syncs the
    // shard (the durable replace of fixy/os/Fs.h).  A reader then sees the
    // whole object or no object, and a hash that this function returns is
    // loadable after a crash.  A new object keeps an object that another
    // writer made in the meantime: a sound one counts as durable, and a
    // damaged one takes the image of this writer.  A damaged object that was
    // there before takes it at once.
    using Placed = ::fixy::Result<::fixy::fs::ReplaceOutcome, StoreError>;
    const auto replace_object = [&]() -> Placed {
        return with_file_ctx_(file_ctx, [&](auto const& ctx) -> Placed {
            return put_file_<::fixy::fs::atomicity::Rename>(ctx, shard_dir, leaf.c_text(), written)
                .map([](::fixy::Unit) noexcept { return ::fixy::fs::ReplaceOutcome::written; })
                .map_err([](::fixy::fs::DurableFault) noexcept { return StoreError::write_failed; });
        });
    };
    const auto place_object = [&]() -> Placed {
        return with_file_ctx_(file_ctx, [&](auto const& ctx) -> Placed {
            return put_file_<EntryCommit>(ctx, shard_dir, leaf.c_text(), written).map_err(store_error_of_);
        });
    };
    CRUCIBLE_TRY(placed, is_present ? replace_object() : place_object());
    if (placed == ::fixy::fs::ReplaceOutcome::kept_entry) {
        if (with_file_ctx_(file_ctx, is_sound_and_flushed)) return stored;
        CRUCIBLE_TRY(_, replace_object());
    }

    remember_cached_bytes(hash, written);
    return stored;
}

namespace {

// The most bytes of the images of a group with more than one image.
constexpr std::size_t kGroupImageBytes = std::size_t{64} << 20;

using GroupEngine = ::fixy::atom::io::engine<::fixy::io::engine::IoUring>;
using GroupEntries = ::fixy::atom::io::sq_entries<std::uint32_t{kGroupRegions}>;
using GroupIssuer = ::fixy::atom::io::ring_flag<::fixy::io::ring_flag::SingleIssuer>;
using GroupTaskrun = ::fixy::atom::io::ring_flag<::fixy::io::ring_flag::DeferTaskrun>;

// The new objects of a group: the files that the disk does not have yet, their images and
// their names.  The three lists have one order.
using GroupFiles = ::fixy::fs::OpenFiles<EntryCommit, kGroupRegions>;
struct GroupObjects final {
    ::fixy::FixedList<::fixy::HeapArray<std::byte>, kGroupRegions> images{};
    ::fixy::FixedList<LeafName, kGroupRegions> leaves{};
    std::size_t image_bytes = 0;
};

// What add_object_ did with a region.
enum class AddedObject : std::uint8_t {
    // The group has the file of the object.
    opened,
    // The store has an entry at the name of the object.  The group does nothing with it.
    present,
    // The image of the object is past the bound of the group.
    no_room,
};

// Opens the file of the object of payload in its shard under objects_dir, and adds it to the
// group with its image.
template <class Ctx>
[[nodiscard]] ::fixy::Result<AddedObject, StoreError>
add_object_(Ctx const& ctx, ::foundation::effects::Alloc allocation, ::fixy::fs::ProcRootRef proc,
            ::fixy::fs::DirectoryHandle const& objects_dir, Cipher::ContentAddressedRegionPayload payload,
            GroupObjects& objects, GroupFiles& files) noexcept {
    CRUCIBLE_LET_ELSE(held, payload.get(), ::fixy::err(StoreError::no_payload));
    const RegionNode& region = *held;
    const std::uint64_t hash = region.content_hash.raw();
    if (hash == 0) return ::fixy::err(StoreError::no_payload);
    const ShardName shard = object_shard_(hash);
    const LeafName leaf = object_leaf_(hash);
    const ::fixy::fs::DirectoryHandle shard_dir = open_level_(ctx, objects_dir, shard.c_text());
    if (!shard_dir.is_open()) return ::fixy::err(StoreError::directory_failed);
    if (::fixy::fs::has_entry_at(ctx, shard_dir.ref(), leaf.c_text()).value_or(false)) return AddedObject::present;
    const std::size_t image_bytes = region_image_size(region).raw();
    if (objects.image_bytes != 0 && image_bytes > kGroupImageBytes - objects.image_bytes) return AddedObject::no_room;
    CRUCIBLE_TRY(image, loadable_image_(allocation, region));
    CRUCIBLE_TRY(file,
                 ::fixy::fs::mint_durable_file_at<EntryCommit>(ctx, proc, shard_dir.ref()).map_err(store_error_of_));
    static_cast<void>(files.append(std::move(file)).expect("a group has room for each of its files"));
    static_cast<void>(objects.images.append(std::move(image)).expect("a group has room for each of its images"));
    static_cast<void>(objects.leaves.append(leaf).expect("a group has room for each of its names"));
    objects.image_bytes = image_bytes > kGroupImageBytes ? kGroupImageBytes : objects.image_bytes + image_bytes;
    return AddedObject::opened;
}

}  // namespace

Cipher::StoredGroup Cipher::store_in_turn_(FileCtx const& file_ctx, OpenView const& view,
                                           ::fixy::View<RegionCommit const> commits) {
    std::size_t count = 0;
    for (RegionCommit const& commit : commits) {
        const StoreResult stored = store_(file_ctx, view, commit.payload);
        if (stored.is_err()) return StoredGroup{.count = count, .stop = stored.err()};
        ++count;
    }
    return StoredGroup{.count = count};
}

template <class Ring, class Ctx>
Cipher::StoredGroup Cipher::store_together_(Ctx const& ctx, FileCtx const& file_ctx, OpenView const& view,
                                            ::fixy::View<RegionCommit const> commits, ::fixy::Linear<Ring> ring) {
    namespace fs = ::fixy::fs;
    // Make each shard directory, and then sync the directory of the shards one time.  The
    // sync puts each new shard on the disk, and also one whose maker ended before its sync.
    const fs::DirectoryHandle objects_dir = open_level_(ctx, root_directory_, "objects");
    for (RegionCommit const& commit : commits) {
        for (const auto region : commit.payload.get()) {
            const ShardName shard = object_shard_(region->content_hash.raw());
            static_cast<void>(fs::make_directory_at(ctx, objects_dir.ref(), shard.c_text()).is_ok());
        }
    }
    const bool has_shards = fs::sync<fs::sync_op::FsyncParentDir>(ctx, objects_dir.ref()).is_ok();

    // The group has the regions before the first one whose object does not open, and the next
    // group starts with that one.  A group has two descriptors for each region, so a process
    // near its limit of open files gets smaller groups and no failure.
    GroupFiles files{};
    GroupObjects objects{};
    ::fixy::BitSet<kGroupRegions> is_new{};
    std::size_t prepared = 0;
    for (RegionCommit const& commit : commits) {
        if (!has_shards) break;
        const ::fixy::Result<AddedObject, StoreError> added =
            add_object_(ctx, allocation_, proc_root_.ref(), objects_dir, commit.payload, objects, files);
        if (!added.is_ok_and([](AddedObject what) { return what != AddedObject::no_room; })) break;
        if (added.is_ok_and([](AddedObject what) { return what == AddedObject::opened; })) {
            is_new.set(::fixy::Index<kGroupRegions>::check(prepared).expect("a group has at most 64 regions"));
        }
        ++prepared;
    }

    bool has_exclusive_name = false;
    for (auto const& file : files)
        has_exclusive_name = has_exclusive_name || file.has_exclusive_name();
    auto [ends, ring_back] = fs::commit_each_at(
        ctx, proc_root_.ref(), std::move(ring), std::move(files),
        [&objects](std::size_t place) noexcept {
            return ::fixy::View<std::byte const>{objects.images.get(place).expect("each file has its image")->view()};
        },
        [&objects](std::size_t place) noexcept {
            return objects.leaves.get(place).expect("each file has its name")->c_text();
        });
    static_cast<void>(std::move(ring_back).consume());
    remove_left_names_once_(ctx, has_exclusive_name);
    // The first object does not open.  store() needs fewer descriptors, and it gives the reason.
    if (prepared == 0) return store_in_turn_(file_ctx, view, commits.window(0, 1).expect("a group has a region"));

    // An entry that was there, or that another writer or the same call made, takes the way of
    // store(): a sound one counts as stored, and a damaged one gets the image of this region.
    std::size_t new_place = 0;
    std::size_t place = 0;
    for (RegionCommit const& commit : commits.window(0, prepared).expect("the group holds its first regions")) {
        const auto index = ::fixy::Index<kGroupRegions>::check(place).expect("a group has at most 64 regions");
        bool is_written = false;
        if (is_new.test(index)) {
            ::fixy::Result<fs::ReplaceOutcome, fs::DurableFault> given =
                *ends.get(new_place).expect("each file has its end");
            const ::fixy::Result<fs::ReplaceOutcome, StoreError> end = std::move(given).map_err(store_error_of_);
            if (end.is_err()) return StoredGroup{.count = place, .stop = end.err()};
            is_written = end.is_ok_and([](fs::ReplaceOutcome placed) { return placed == fs::ReplaceOutcome::written; });
            if (is_written) {
                remember_cached_bytes(commit.payload.get().expect("a new object has its region")->content_hash,
                                      objects.images.get(new_place).expect("each file has its image")->view());
            }
            ++new_place;
        }
        if (!is_written) {
            const StoreResult stored = store_(file_ctx, view, commit.payload);
            if (stored.is_err()) return StoredGroup{.count = place, .stop = stored.err()};
        }
        ++place;
    }
    return StoredGroup{.count = prepared};
}

template <class Ctx>
Cipher::StoredGroup Cipher::store_group_(Ctx const& ctx, FileCtx const& file_ctx, OpenView const& view,
                                         ::fixy::View<RegionCommit const> commits) {
    const ::fixy::View<RegionCommit const> group =
        commits.window(0, ::fixy::min(commits.size(), kGroupRegions)).expect("a group is a part of its call");
    // A child after a fork owns no store, and store() gives its reason.
    if (group.size() == 1 || !root_lock_.is_of_this_process()) return store_in_turn_(file_ctx, view, group);
    return ::fixy::io::mint_io_uring_ring<GroupEngine, GroupEntries, GroupIssuer, GroupTaskrun>(ctx).match(
        [&](auto ring) { return store_together_(ctx, file_ctx, view, group, std::move(ring)); },
        [&](::foundation::os::Errno) { return store_in_turn_(file_ctx, view, group); });
}

Cipher::CommitRegionsResult Cipher::commit_regions_(FileCtx const& file_ctx, OpenView const& view,
                                                    ::fixy::View<RegionCommit const> commits) {
    std::size_t committed = 0;
    ::fixy::Option<StoreRegionsStop> stop{};
    while (committed != commits.size() && stop.is_none()) {
        const ::fixy::View<RegionCommit const> rest =
            commits.window(committed, commits.size() - committed).expect("the loop stays in the call");
        const StoredGroup stored =
            with_file_ctx_(file_ctx, [&](auto const& ctx) { return store_group_(ctx, file_ctx, view, rest); });
        CRUCIBLE_FATAL_INVARIANT(stored.count != 0 || stored.stop.is_some());
        ::fixy::FixedList<StoredCommit, kGroupRegions> records{};
        for (RegionCommit const& commit : rest.window(0, stored.count).expect("a group is a part of its call")) {
            static_cast<void>(
                records
                    .append(StoredCommit{.hash = commit.payload.get().expect("a stored region is there")->content_hash,
                                         .step_id = commit.step_id})
                    .expect("a group has room for each of its records"));
        }
        const AppendedCommits appended = append_commits_(file_ctx, records.view());
        committed += appended.count;
        for (const CommitError reason : appended.stop) {
            stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = reason});
        }
        for (const StoreError reason : stored.stop) {
            if (stop.is_none()) stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = reason});
        }
    }
    // HEAD is a copy of the last commit of the log.  After another failure, HEAD that stays
    // behind the log is no failure of its own.
    if (committed != 0 && !write_head_(file_ctx) && stop.is_none()) {
        stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = CommitError::head_write});
    }
    return stop.match([](StoreRegionsStop const& at) -> CommitRegionsResult { return ::fixy::err(at); },
                      []() -> CommitRegionsResult { return ::fixy::Unit{}; });
}

::fixy::cipher_tier::Hot<StoreResult> Cipher::publish_hot(OpenView const&,
                                                          ContentAddressedRegionPayload /*payload*/) noexcept {
    return ::fixy::mint_band<::fixy::cipher_tier::Hot<StoreResult>>(
        StoreResult{::fixy::err(StoreError::tier_not_built)});
}

::fixy::cipher_tier::Cold<StoreResult> Cipher::publish_cold(OpenView const&,
                                                            ContentAddressedRegionPayload /*payload*/) noexcept {
    return ::fixy::mint_band<::fixy::cipher_tier::Cold<StoreResult>>(
        StoreResult{::fixy::err(StoreError::tier_not_built)});
}

Cipher::LoadResult Cipher::load_content_addressed_(FileCtx const& file_ctx, OpenView const&,
                                                   ::foundation::effects::Alloc a, ContentHash content_hash,
                                                   ::fixy::BumpArena<DagArena>& arena) const {
    if (!content_hash) return ::fixy::err(LoadError::none_hash);

    // A cached image that gives no region of the hash falls through to the
    // file, and the file gives the reason of a refusal.
    const ::fixy::View<const std::byte> cached = cached_bytes(content_hash);
    if (cached.size() != 0) {
        for (const LoadedRegionNode& loaded_region : deserialize_region(a, cached, arena).ok()) {
            if (loaded_region.value()->content_hash == content_hash) {
                return LoadedContentAddressedRegionPayload{loaded_region.value(), true};
            }
        }
    }

    // The read refuses a missing object, an empty object and an object
    // past MAX_OBJECT_BYTES, and the mint states the same ceiling again.
    // If the read is later changed and drops its bound, the mint's
    // precondition still fires.
    const EntryPath object = object_entry_(content_hash.raw());
    ::fixy::Result<::fixy::HeapArray<std::byte>, LoadError> read = with_file_ctx_(file_ctx, [&](auto const& ctx) {
        return read_batch_at_(ctx, a, root_directory_, object.c_text(), MAX_OBJECT_BYTES);
    });
    CRUCIBLE_TRY(image, std::move(read));
    [[maybe_unused]] const ValidatedObjectSize validated_len =
        ::fixy::mint_refined<::fixy::bounded_above<MAX_OBJECT_BYTES>>(image.size());

    CRUCIBLE_TRY(loaded_region, deserialize_region(a, image.view(), arena));
    // The file name is the key, and anyone who writes the store can put
    // any region under any name.  A region whose own hash is not the key
    // is refused, the same as on the cache path above, so a lookup never
    // returns another region.
    if (loaded_region.value()->content_hash != content_hash) return ::fixy::err(LoadError::object_hash_mismatch);
    remember_cached_bytes(content_hash, image.view());
    return LoadedContentAddressedRegionPayload{loaded_region.value(), false};
}

namespace {

// The header of the payload of a session-event batch.  Each bit pattern of
// each field is a value, so its decode cannot fail, and the loader tests the
// magic word and the version before it reads the other fields.
struct[[= ::fixy::derive_protocol{}]] SessionEventBatchHeader {
    std::uint64_t magic = 0;
    std::uint32_t version = 0;
    std::uint32_t image_count = 0;
    std::uint64_t image_bytes = 0;
};

// "SEVBATCH", in the order of the bytes of a little-endian word.
constexpr std::uint64_t kSessionEventBatchMagic = 0x4843544142564553ULL;

// The format that this build writes and reads.  The format 1 had no header
// and held the records of the events and no image, so this build refuses it.
constexpr std::uint32_t kSessionEventBatchVersion = 2;

constexpr std::size_t kSessionEventBatchHeaderBytes = Cipher::SESSION_EVENT_BATCH_HEADER_BYTES;
static_assert(::fixy::encoded_size_v<SessionEventBatchHeader> == kSessionEventBatchHeaderBytes,
              "the header of a session-event batch is the size that Cipher.h states");

// The image of the payload of an event: the reference of a send or a receive
// with an image, and none for each other event.
[[nodiscard]] ::fixy::Option<::fixy::session::ImageRef> image_of_event(Cipher::SessionEvent const& event) noexcept {
    const bool has_image_lanes =
        event.op() == ::fixy::session::SessionOp::Send || event.op() == ::fixy::session::SessionOp::Recv;
    if (!has_image_lanes) return ::fixy::none;
    return event.image_ref();
}

// The count of the bytes of the image of an event, or zero for an event with
// no image.
[[nodiscard]] std::size_t image_length_of_event(Cipher::SessionEvent const& event) noexcept {
    return image_of_event(event).match(
        [](::fixy::session::ImageRef image) noexcept -> std::size_t { return image.length.raw(); },
        []() noexcept -> std::size_t { return 0; });
}

}  // namespace

::fixy::HeapArray<std::byte> Cipher::encode_session_event_batch(::foundation::effects::Alloc allocation,
                                                                ::fixy::View<SessionEvent const> events,
                                                                ::fixy::View<std::byte const> images) noexcept {
    std::size_t image_count = 0;
    for (const SessionEvent& event : events) {
        if (image_of_event(event).is_some()) ++image_count;
    }
    const SessionEventBatchHeader header{
        .magic = kSessionEventBatchMagic,
        .version = kSessionEventBatchVersion,
        .image_count = ::fixy::narrow<std::uint32_t>(image_count).expect("a batch holds fewer than 2^32 events"),
        .image_bytes = images.size(),
    };
    const std::size_t events_bytes = ::fixy::strict_mul(events.size(), sizeof(SessionEvent));
    const std::size_t payload_bytes =
        ::fixy::strict_add(::fixy::strict_add(kSessionEventBatchHeaderBytes, events_bytes), images.size());
    // The run of the payload splits into the header, the records and the
    // images, and each part takes its writer through its own window.
    return ::fixy::with_mut(
        ::fixy::mint_heap_array(allocation,
                                ::fixy::HeapCount<std::byte>::expect_fits(
                                    payload_bytes, "the payload of a batch below the limit fits a layout"),
                                std::byte{0}),
        [&header, events, images, events_bytes](auto run) noexcept {
            auto [head, body] =
                ::fixy::split_at(std::move(run), kSessionEventBatchHeaderBytes).expect("the payload holds the header");
            ::fixy::encode(header, ::fixy::take_window<kSessionEventBatchHeaderBytes>(std::move(head), 0)
                                       .expect("the head of the payload holds the header"));
            auto [records, image_run] =
                ::fixy::split_at(std::move(body), events_bytes).expect("the payload holds a record for each event");
            std::size_t position = 0;
            for (const SessionEvent& event : events) {
                const auto record = event.encode();
                records = ::fixy::reborrow(std::move(records), [&record, position](auto lent) noexcept {
                    ::fixy::copy(
                        ::fixy::take_window<sizeof(SessionEvent)>(std::move(lent), position * sizeof(SessionEvent))
                            .expect("the payload holds a record for each event"),
                        ::fixy::bytes(record));
                });
                ++position;
            }
            if (images.size() != 0) {
                ::fixy::copy(::fixy::take_window(std::move(image_run), 0, images.size())
                                 .expect("the payload holds the images after the records"),
                             images)
                    .expect("the window holds the count of the images");
            }
        });
}

Cipher::PersistResult Cipher::persist_session_events_(FileCtx const& file_ctx, OpenView const&,
                                                      ::foundation::effects::Alloc allocation,
                                                      ::fixy::View<SessionEvent const> events,
                                                      ::fixy::View<std::byte const> images) {
    if (events.size() == 0) return ::fixy::err(PersistRefusal::empty_batch);
    if (!root_lock_.is_of_this_process()) return ::fixy::err(PersistRefusal::forked_child);

    if (events.size() > MAX_SESSION_EVENT_BATCH_EVENTS) {
        return ::fixy::err(PersistRefusal::batch_above_limit);
    }

    const ::fixy::session::SessionTagId session = events.get(0).expect("the batch holds an event")->session();
    const uint64_t first_step = events.get(0).expect("the batch holds an event")->step_id().raw();
    const uint64_t last_step = events.get(events.size() - 1).expect("the batch holds an event")->step_id().raw();
    // The events are a window of one persisted log, so they belong to one
    // session and carry consecutive steps by the type of the log.  The images
    // are the images of the window, each after the one before.
    bool has_previous = false;
    uint64_t previous_step = 0;
    std::size_t image_bytes = 0;
    for (const SessionEvent& event : events) {
        CRUCIBLE_FATAL_INVARIANT(event.session() == session);
        const uint64_t step = event.step_id().raw();
        CRUCIBLE_FATAL_INVARIANT(!has_previous
                                 || (previous_step != ::fixy::max_of<uint64_t> && previous_step + 1 == step));
        previous_step = step;
        has_previous = true;
        image_bytes += image_length_of_event(event);
    }
    CRUCIBLE_FATAL_INVARIANT(image_bytes == images.size());

    const std::size_t events_bytes = events.size() * sizeof(SessionEvent);
    const bool is_above_limit =
        images.size() > MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES
        || events_bytes > MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES - images.size()
        || kSessionEventBatchHeaderBytes > MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES - images.size() - events_bytes;
    if (is_above_limit) return ::fixy::err(PersistRefusal::batch_above_limit);
    const std::size_t payload_bytes = kSessionEventBatchHeaderBytes + events_bytes + images.size();

    // The hash consumes the bytes of the payload structurally.  Complexity:
    // linear in the events and the bytes of the images.
    ::fixy::HeapArray<std::byte> payload = encode_session_event_batch(allocation, events, images);
    const ContentHash hash = session_event_batch_hash(payload.view());
    const cipher::federation::FederationKey key = session_event_batch_key(payload.view());

    // The entry fills its buffer: the header and then the payload.
    auto [entry_written, encoded_entry] = ::fixy::with_mut(
        ::fixy::mint_heap_array(allocation,
                                ::fixy::HeapCount<std::byte>::expect_fits(
                                    ::fixy::strict_add(cipher::federation::FEDERATION_HEADER_BYTES, payload_bytes),
                                    "the entry of a batch below the limit fits a layout"),
                                std::byte{0}),
        [&key, &payload](auto run) noexcept {
            return cipher::federation::serialize_federation_entry(std::move(run), key, payload.view())
                .map_err(
                    [](cipher::federation::FederationError) noexcept { return PersistRefusal::entry_encode_failed; });
        });
    CRUCIBLE_TRY(_, std::move(entry_written));
    ::fixy::HeapArray<std::byte> const encoded = std::move(encoded_entry);

    // The index line, the payload of one frame:
    // "<first_step>,<last_step>,<count>,<16-hex hash>".  The longest form is
    // 20 + 1 + 20 + 1 + 20 + 1 + 16 = 79 bytes, well under kMaxFramePayload.
    //
    // A crash in the middle of a record leaves a torn last frame.  The next
    // append cuts it, and load_session_events skips it, so a crash drops one
    // index entry.  The batch file itself is already on disk, and the next
    // persist_session_events call appends the entry again.
    const ::fixy::FixedText<96> record =
        ::fixy::join_text<96>(::fixy::DecimalText{first_step}, ::fixy::TextLiteral{","}, ::fixy::DecimalText{last_step},
                              ::fixy::TextLiteral{","}, ::fixy::DecimalText{events.size()}, ::fixy::TextLiteral{","},
                              ::fixy::HexText<16>{hash.raw()});
    const ::fixy::TextView index_line = record.view();

    const EntryPath batch = batch_entry_(hash.raw());
    const SessionName session_name = session_name_(session);

    // The session subdirectory anchors the batch and the index at two
    // levels: root dirfd, then session dirfd, then the leaf under
    // O_NOFOLLOW.  Substituting the intermediate session_events directory
    // needs write access to the Cipher root, which is outside the threat
    // model.  The open of each level makes it when it is missing and syncs
    // the directory that holds it.  A batch file of the hash must hold the
    // same bytes, and the write makes a new batch file durable before the
    // index names it.  The write keeps a batch file that another writer made
    // in the meantime, and that file must hold the same bytes too.  A batch
    // file of the hash that does not read gives the LoadError of its read.
    using Indexed = ::fixy::Result<::fixy::Unit, PersistError>;
    Indexed indexed = with_file_ctx_(file_ctx, [&](auto ctx) -> Indexed {
        const ::fixy::fs::DirectoryHandle session_dir = open_durable_directory_at_(
            ctx, open_durable_directory_at_(ctx, root_directory_, "session_events"), session_name.c_text());
        if (!session_dir.is_open()) return ::fixy::err(PersistRefusal::session_directory_failed);
        const auto check_stored_batch = [&]() -> Indexed {
            CRUCIBLE_TRY(stored, read_batch_at_(ctx, allocation, session_dir, batch.c_text(), encoded.size()));
            if (!::fixy::equal(stored.view(), encoded.view())) return ::fixy::err(PersistRefusal::stored_batch_differs);
            return ::fixy::Unit{};
        };
        const bool is_batch_present = ::fixy::fs::has_entry_at(ctx, session_dir.ref(), batch.c_text()).value_or(false);
        if (is_batch_present) {
            CRUCIBLE_TRY(_, check_stored_batch());
        } else {
            CRUCIBLE_TRY(placed, put_file_<EntryCommit>(ctx, session_dir, batch.c_text(),
                                                        ::fixy::View<std::byte const>{encoded.view()})
                                     .map_err([](::fixy::fs::DurableFault fault) noexcept {
                                         return has_no_keep_(fault) ? PersistRefusal::no_keep_commit
                                                                    : PersistRefusal::batch_write_failed;
                                     }));
            if (placed == ::fixy::fs::ReplaceOutcome::kept_entry) {
                CRUCIBLE_TRY(_, check_stored_batch());
            }
        }
        return append_entry_at_(ctx, session_dir, EntryName{"index"}, index_line, ::fixy::ByteCount{MAX_INDEX_BYTES})
            .map_err([](::fixy::fs::DurableFault fault) noexcept -> PersistError {
                if (is_full_(fault)) return PersistRefusal::index_full;
                if (is_poisoned_(fault)) return PersistRefusal::index_poisoned;
                return is_damaged_(fault) ? PersistRefusal::index_damaged : PersistRefusal::index_append_failed;
            });
    });
    CRUCIBLE_TRY(_, std::move(indexed));
    return hash;
}

Cipher::PersistResult Cipher::persist_window_(FileCtx const& file_ctx, OpenView const& view,
                                              ::foundation::effects::Alloc allocation,
                                              ::fixy::session::PersistedSessionEventLog const& log,
                                              SessionEventWindow window) {
    const auto is_in_window = [window](SessionEvent const& event) noexcept {
        const uint64_t step = event.step_id().raw();
        return window.first.raw() <= step && step <= window.last.raw();
    };
    // The recorder appends the image of an event just before the event, so
    // the images of the log are in the order of their events, and the images
    // of the window are one run of the bytes of the images.
    std::size_t count = 0;
    std::size_t first_place = 0;
    std::size_t place = 0;
    std::uint64_t next_image = 0;
    std::size_t image_offset = 0;
    std::size_t window_image_first = 0;
    std::size_t window_image_end = 0;
    for (const SessionEvent& event : log.events()) {
        const bool is_window_event = is_in_window(event);
        if (is_window_event) {
            if (count == 0) {
                first_place = place;
                window_image_first = image_offset;
                window_image_end = image_offset;
            }
            ++count;
        }
        image_of_event(event).match(
            [&](::fixy::session::ImageRef image) noexcept {
                CRUCIBLE_FATAL_INVARIANT(image.index.raw() == next_image);
                ++next_image;
                image_offset += image.length.raw();
                if (is_window_event) window_image_end = image_offset;
            },
            []() noexcept {});
        ++place;
    }
    if (count == 0) return ::fixy::err(PersistRefusal::empty_batch);
    if (count > MAX_SESSION_EVENT_BATCH_EVENTS) return ::fixy::err(PersistRefusal::batch_above_limit);
    if (window_image_end - window_image_first > MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES) {
        return ::fixy::err(PersistRefusal::batch_above_limit);
    }

    // The window of the log, in one array, so the batch encodes from one run.
    ::fixy::HeapArray<SessionEvent> window_events = ::fixy::mint_heap_array(
        allocation, ::fixy::HeapCount<SessionEvent>::expect_fits(count, "the window of a log fits a layout"),
        *log.events().get(first_place).expect("the window holds an event"));
    std::size_t position = 0;
    for (const SessionEvent& event : log.events()) {
        if (!is_in_window(event)) continue;
        window_events.set(position, event);
        ++position;
    }

    // The images of the window, in one array.  Complexity: linear in the
    // bytes of the images of the log.
    ::fixy::HeapArray<std::byte> window_images = ::fixy::mint_heap_array(
        allocation,
        ::fixy::HeapCount<std::byte>::expect_fits(window_image_end - window_image_first,
                                                  "the images of the window of a log fit a layout"),
        std::byte{0});
    std::size_t byte_place = 0;
    for (const std::byte image_byte : log.images()) {
        if (byte_place >= window_image_end) break;
        if (byte_place >= window_image_first) window_images.set(byte_place - window_image_first, image_byte);
        ++byte_place;
    }
    return persist_session_events_(file_ctx, view, allocation, window_events.view(), window_images.view());
}

cipher::SessionLoad Cipher::load_session_events_(FileCtx const& file_ctx, OpenView const&,
                                                 ::foundation::effects::Alloc allocation,
                                                 ::fixy::session::SessionTagId session,
                                                 ::fixy::session::StepId from_step) const {
    ::fixy::Box<::fixy::session::RestoredSessionEventLog> log =
        ::fixy::mint_box<::fixy::session::RestoredSessionEventLog>(allocation, allocation, session);
    ::fixy::SegmentList<cipher::StepRange> gaps{};
    const cipher::SessionLoadAccount account = fill_session_log_(file_ctx, allocation, *log, from_step, gaps);
    for (cipher::StepRange const& gap : gaps) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the Cipher store lacks the steps {} to {} of a session: no batch that the load can "
                       "take holds them\n",
                       gap.first.raw(), gap.last.raw());
    }
    const bool is_gapless = gaps.size() == 0 && account.index_read == cipher::IndexRead::whole
                         && account.skipped_batches == 0 && account.contradicting_batches == 0;
    if (is_gapless) {
        return cipher::SessionLoad{cipher::GaplessSession{std::move(log), account.cut_index_bytes}};
    }
    return cipher::SessionLoad{cipher::PartialSession{std::move(log), account, std::move(gaps)}};
}

cipher::SessionLoadAccount Cipher::fill_session_log_(FileCtx const& file_ctx, ::foundation::effects::Alloc allocation,
                                                     ::fixy::session::RestoredSessionEventLog& log,
                                                     ::fixy::session::StepId from_step,
                                                     ::fixy::SegmentList<cipher::StepRange>& gaps) const {
    const ::fixy::session::SessionTagId session = log.session();
    cipher::SessionLoadAccount account{};
    // A session with no directory or no index holds no event, and the index
    // reads whole.  Each other error of the open or of the read refuses the
    // load: a read that stops gives a part of the index, and the account
    // cannot tell which part.  An index of another form refuses the load too.
    // The read goes on behind a damage, because each whole line names a batch
    // that proves itself, and the account then says that the index is damaged.
    // A torn last frame is no error of the read: the read stops before it.
    const auto is_missing = [](::foundation::os::Errno error) noexcept {
        return error == ::foundation::os::Errno::enoent;
    };
    const EntryPath session_directory = session_entry_(session);
    auto opened = with_file_ctx_(file_ctx, [&](auto const& ctx) {
        return ::fixy::fs::open_directory_at(ctx, root_directory_.ref(), session_directory.c_text());
    });
    if (opened.is_err()) {
        if (!opened.err().is_some_and(is_missing)) account.index_read = cipher::IndexRead::refused;
        return account;
    }
    auto session_dir = std::move(opened).expect("an open with no error gives the directory");

    // The lines of the index that parse, in the order of the file.  A line
    // that does not parse names no batch: the next persist of its batch
    // appends the line again.  The read refuses an index above MAX_INDEX_BYTES
    // before its first frame.
    ::fixy::SegmentList<IndexLine> index_lines{};
    const auto take_record = [&index_lines, allocation](::fixy::View<std::byte const> payload) noexcept {
        for (IndexLine const& index_line : parse_index_line_(record_text_(payload)))
            index_lines.append(allocation, index_line);
        return ::foundation::os::Visit::proceed;
    };
    const ::fixy::Result<::fixy::fs::FramesPastDamage, ::fixy::fs::DurableFault> read =
        with_file_ctx_(file_ctx, [&](auto const& ctx) {
            return ::fixy::fs::read_frames_past_damage_at(ctx, session_dir.ref(), "index",
                                                          ::fixy::ByteCount{MAX_INDEX_BYTES}, take_record);
        });
    if (read.is_err()) {
        if (!read.is_err_and(is_missing_file_)) account.index_read = cipher::IndexRead::refused;
        return account;
    }
    const ::fixy::fs::FramesPastDamage found = past_damage_of_(read);
    account.cut_index_bytes = found.torn_bytes;
    account.damaged_index_bytes = found.damaged_bytes;
    for (const ::fixy::fs::LogDamage damage : found.first_damage) {
        account.index_read = cipher::IndexRead::damaged;
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the index of a session of the Cipher store holds {} damaged bytes, the first at the "
                       "offset {}: the load gives the batches of its whole lines, and it can miss a stored batch\n",
                       found.damaged_bytes.raw(), damage.offset.raw());
    }
    if (account.cut_index_bytes.raw() != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the index of a session of the Cipher store ends with {} bytes of a cut line: a stop "
                       "of the host cut its append, and the next persist of the session removes the bytes\n",
                       account.cut_index_bytes.raw());
    }

    // The events of the batch of one index line and the images of their
    // payloads, or the reason that the load skips the batch.  The hashes
    // prove only that the batch is the one its writer stored, and anyone who
    // writes the store can compute them.  So each record goes through the
    // event decoder, which is the one route from bytes to an event and
    // refuses a record with a byte outside its field, and each image must
    // fit the event that names it.  Complexity: one read of the batch file
    // and linear in its size.
    struct BatchContents {
        ::fixy::HeapArray<SessionEvent, ::fixy::WithHolder> events{};
        ::fixy::HeapArray<std::byte, ::fixy::WithHolder> images{};
    };
    using CheckedBatch = ::fixy::Result<BatchContents, LoadError>;
    const auto read_checked_batch = [&](IndexLine const& index_line) noexcept -> CheckedBatch {
        const uint64_t first = index_line.first;
        const uint64_t last = index_line.last;
        const uint64_t count = index_line.count;
        if (count == 0 || count > MAX_SESSION_EVENT_BATCH_EVENTS || (last - first + 1u) != count) {
            return ::fixy::err(LoadError::batch_count_mismatch);
        }

        const ContentHash hash{index_line.hash};
        const EntryPath batch = batch_entry_(index_line.hash);
        CRUCIBLE_TRY(bytes, with_file_ctx_(file_ctx, [&](auto const& ctx) noexcept {
                         return read_batch_at_(ctx, allocation, session_dir, batch.c_text(),
                                               cipher::federation::FEDERATION_HEADER_BYTES
                                                   + MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES);
                     }));

        CRUCIBLE_TRY(view, cipher::federation::deserialize_untrusted_federation_entry(
                               bytes.view(), cipher::federation::FEDERATION_UNIVERSE_CARDINALITY)
                               .map_err([](cipher::federation::FederationError) noexcept {
                                   return LoadError::batch_entry_malformed;
                               }));
        CRUCIBLE_TRY(
            payload,
            view.prove_payload(kSessionEventBatchHashKey).map_err([](cipher::federation::FederationError) noexcept {
                return LoadError::batch_hash_mismatch;
            }));
        if (session_event_batch_hash(payload) != hash) return ::fixy::err(LoadError::batch_hash_mismatch);

        // The magic word and the version come first, so a batch of another
        // format is refused for its format and not for a count or a byte.
        CRUCIBLE_TRY(header_bytes,
                     payload.window<kSessionEventBatchHeaderBytes>(0).ok_or(LoadError::batch_format_unread));
        const SessionEventBatchHeader header =
            ::fixy::decode<SessionEventBatchHeader>(header_bytes).expect("each bit pattern of the header is a value");
        if (header.magic != kSessionEventBatchMagic || header.version != kSessionEventBatchVersion) {
            return ::fixy::err(LoadError::batch_format_unread);
        }
        const std::size_t body_bytes = payload.size() - kSessionEventBatchHeaderBytes;
        if (header.image_bytes > body_bytes) return ::fixy::err(LoadError::batch_image_mismatch);
        const std::size_t image_bytes = ::fixy::narrow<std::size_t>(header.image_bytes)
                                            .expect("the image bytes are at most the bytes of the payload");
        const std::size_t events_bytes = body_bytes - image_bytes;
        if ((events_bytes % sizeof(SessionEvent)) != 0u || events_bytes / sizeof(SessionEvent) != count) {
            return ::fixy::err(LoadError::batch_count_mismatch);
        }

        CRUCIBLE_TRY(
            events,
            ::fixy::session::decode_session_log(
                allocation,
                payload.window(kSessionEventBatchHeaderBytes, events_bytes).expect("the records lie after the header"))
                .map_err(
                    [](::fixy::session::EventLogDecodeFailure) noexcept { return LoadError::field_out_of_range; }));
        // The count check above gives the batch count events, and count is
        // above zero.
        const bool has_named_range =
            events.view().get(0).expect("the batch holds an event")->step_id().raw() == first
            && events.view().get(events.size() - 1).expect("the batch holds an event")->step_id().raw() == last;
        if (!has_named_range) return ::fixy::err(LoadError::batch_count_mismatch);
        bool has_previous = false;
        uint64_t previous_step = 0;
        for (const SessionEvent& event : events.view()) {
            const uint64_t step = event.step_id().raw();
            const bool is_out_of_sequence =
                has_previous && (previous_step == ::fixy::max_of<uint64_t> || previous_step + 1u != step);
            if (event.session() != session || is_out_of_sequence) return ::fixy::err(LoadError::batch_steps_mismatch);
            previous_step = step;
            has_previous = true;
        }
        // The images of the batch are the images of its events in their
        // order: the events name consecutive places of the log of the record,
        // and the lengths sum to the bytes of the images.  The count of an
        // image is at most 2^32 - 1, and a batch holds fewer than 2^32
        // events, so the sum does not wrap.
        bool has_first_image = false;
        bool is_in_order = true;
        std::uint64_t next_image = 0;
        std::size_t image_count = 0;
        std::size_t image_sum = 0;
        for (const SessionEvent& event : events.view()) {
            image_of_event(event).match(
                [&](::fixy::session::ImageRef image) noexcept {
                    if (!has_first_image) next_image = image.index.raw();
                    has_first_image = true;
                    is_in_order = is_in_order && image.index.raw() == next_image;
                    ++next_image;
                    ++image_count;
                    image_sum += image.length.raw();
                },
                []() noexcept {});
        }
        if (!is_in_order || image_count != header.image_count || image_sum != image_bytes) {
            return ::fixy::err(LoadError::batch_image_mismatch);
        }

        // The digest of a send or a receive is the hash of the value of its
        // image, and the hash of an image is that hash
        // (foundation/core/Protocol.h).  So each image must hash to the digest
        // of its event, and a damaged image is a skip here, before a replay
        // reads it.  Complexity: one fold for each 16 bytes of the images.
        const std::size_t first_image_byte = kSessionEventBatchHeaderBytes + events_bytes;
        std::size_t image_offset = 0;
        bool has_each_digest = true;
        for (const SessionEvent& event : events.view()) {
            const std::size_t length = image_length_of_event(event);
            if (image_of_event(event).is_some()) {
                const ::fixy::View<std::byte const> image =
                    payload.window(first_image_byte + image_offset, length)
                        .expect("the check of the lengths puts each image in the payload");
                has_each_digest =
                    has_each_digest && ::foundation::core::hash_image(image).raw() == event.payload_hash().raw();
            }
            image_offset += length;
        }
        if (!has_each_digest) return ::fixy::err(LoadError::batch_image_digest);

        ::fixy::HeapArray<std::byte> images = ::fixy::mint_heap_array_copy<std::byte>(
            allocation, payload.window(kSessionEventBatchHeaderBytes + events_bytes, image_bytes)
                            .expect("the images lie after the records"));
        return BatchContents{.events = std::move(events), .images = std::move(images)};
    };

    // The first step that the log lacks.  The steps of a persisted log start at 1.  The
    // decoder of an index line gives no last step at the ceiling of the word, because no
    // log writes it, so the step after a last one does not wrap.
    const std::uint64_t first_wanted = ::fixy::max(from_step.raw(), std::uint64_t{1});
    std::uint64_t next_step = first_wanted;

    const auto report_line = [](IndexLine const& index_line, LoadError reason) noexcept {
        const ::fixy::FixedText<16> hash_digits = hex_digits_(index_line.hash);
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the Cipher store skips the session-event batch {} of the steps {} to {}: {}\n",
                       hash_digits.view(), index_line.first, index_line.last, load_error_text(reason));
    };

    // True when the log holds the event of each step of the batch that it has already.
    // The lines come in the order of their first steps, so the log holds the steps from
    // the first one of the batch to next_step - 1 with no gap, and they are its last
    // events.  An image has another place in the log than in its batch, and its digest
    // is a part of the event, so the compare needs no byte of an image.
    const auto agrees_with_log = [&log, &next_step, first_wanted](BatchContents const& batch) noexcept {
        const auto held = log.events();
        for (const SessionEvent& event : batch.events.view()) {
            const std::uint64_t step = event.step_id().raw();
            if (step < first_wanted) continue;
            if (step >= next_step) break;
            const std::size_t behind = ::fixy::narrow<std::size_t>(next_step - step).expect("the log holds the step");
            if (!held.get(held.size() - behind).expect("the log holds the step")->records_same_step(event))
                return false;
        }
        return true;
    };

    // Puts the events of the batch from next_step on into the log.  The images of the
    // events before it stay out with their events.
    const auto append_batch = [&log, &next_step](BatchContents const& batch) noexcept {
        std::size_t image_offset = 0;
        for (const SessionEvent& event : batch.events.view()) {
            const std::size_t length = image_length_of_event(event);
            if (event.step_id().raw() >= next_step) {
                if (image_of_event(event).is_some()) {
                    log.restore(event, batch.images.view()
                                           .window(image_offset, length)
                                           .expect("the check of the batch puts each image in its bytes"));
                } else {
                    log.restore(event);
                }
            }
            image_offset += length;
        }
    };

    // Loads the batch of one index line, or reports the reason that the load takes no
    // event of it.
    const auto load_line = [&](IndexLine const& index_line) noexcept {
        read_checked_batch(index_line)
            .match(
                [&](BatchContents batch) noexcept {
                    if (!agrees_with_log(batch)) {
                        report_line(index_line, LoadError::batch_contradicts_log);
                        ++account.contradicting_batches;
                        return;
                    }
                    if (index_line.last < next_step) return;
                    if (index_line.first > next_step) {
                        gaps.append(allocation,
                                    cipher::StepRange{.first = ::fixy::session::StepId{next_step},
                                                      .last = ::fixy::session::StepId{index_line.first - 1}});
                    }
                    append_batch(batch);
                    next_step = index_line.last + 1;
                },
                [&](LoadError reason) noexcept {
                    report_line(index_line, reason);
                    ++account.skipped_batches;
                });
    };

    // A writer that stores a batch again appends its line again.  When the second line
    // stands directly behind the first one here, the load reads the batch one time.
    ::fixy::Option<IndexLine> loaded{};
    const ::fixy::HeapArray<IndexLine> sorted_lines = sort_index_lines_(allocation, std::move(index_lines));
    for (IndexLine const& index_line : sorted_lines) {
        const bool is_loaded_again =
            loaded.is_some_and([&index_line](IndexLine const& before) noexcept { return before == index_line; });
        if (index_line.last < first_wanted || is_loaded_again) continue;
        const std::uint64_t before = next_step;
        load_line(index_line);
        if (next_step != before) loaded = ::fixy::some(index_line);
    }
    return account;
}

ContentHash Cipher::hash_at_step(OpenView const&, ::fixy::session::StepId step_id) const {
    if (log_.empty()) return ContentHash{};

    // Find the first entry after step_id, then walk back to the latest
    // event that actually commits the head.  The log entry type is the
    // shared session-event record, which can also carry events that do
    // not move the head.
    std::size_t lo = 0;
    std::size_t hi = log_.size();

    while (lo < hi) {
        auto const mid = ::fixy::midpoint(lo, hi);
        if (log_[mid].step_id().raw() <= step_id.raw()) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    while (lo > 0) {
        --lo;
        const LogEntry& entry = log_[lo];
        if (commits_head_(entry)) {
            return committed_hash_(entry);
        }
    }
    return ContentHash{};
}

ContentHash Cipher::session_event_batch_hash(::fixy::View<std::byte const> bytes) noexcept {
    uint64_t h = 0xcbf29ce484222325ULL ^ 0x53455353494f4e45ULL ^ bytes.size();
    for (const std::byte byte : bytes) {
        h ^= static_cast<uint64_t>(byte);
        h *= 0x100000001b3ULL;
    }
    h = ::foundation::reflect::fmix64(h);
    if (h == 0u) h = 0x53455353494f4e45ULL;
    if (h == ::fixy::max_of<uint64_t>) --h;
    return ContentHash{h};
}

cipher::federation::FederationKey Cipher::session_event_batch_key(::fixy::View<std::byte const> bytes) noexcept {
    return cipher::federation::FederationKey{::foundation::core::keyed_hash(kSessionEventBatchHashKey, bytes)};
}

ContentHash Cipher::latest_committed_head() const noexcept {
    std::size_t i = log_.size();
    while (i > 0) {
        --i;
        const LogEntry& entry = log_[i];
        if (commits_head_(entry)) {
            return committed_hash_(entry);
        }
    }
    return ContentHash{};
}

Cipher::CommitResult Cipher::advance_head(FileCtx const& file_ctx, OpenView const&, StoredObject object,
                                          ::fixy::session::StepId step_id) {
    if (!root_lock_.is_of_this_process()) {
        return ::fixy::err(CommitError::forked_child);
    }
    if (object.open_ != open_id_) {
        return ::fixy::err(CommitError::object_of_another_store);
    }
    const ::fixy::FixedArray<StoredCommit, 1> commits{StoredCommit{.hash = object.hash(), .step_id = step_id}};
    const AppendedCommits appended = append_commits_(file_ctx, commits.view());
    for (const CommitError reason : appended.stop)
        return ::fixy::err(reason);
    // The append of the event and the store of the head above state them, so
    // the check is an oracle of the test builds.
    CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                    head_ == object.hash() && !log_.empty() && log_.back().step_id() == step_id);
    if (!write_head_(file_ctx)) {
        return ::fixy::err(CommitError::head_write);
    }
    return ::fixy::Unit{};
}

bool Cipher::write_head_(FileCtx const& file_ctx) {
    // HEAD is a copy of the last commit of the log.  The durable replace of
    // fixy/os/Fs.h puts the new HEAD in place, so a reader sees the whole old
    // HEAD or the whole new one.  A failed write leaves HEAD at an earlier
    // commit, and the open takes the head from the log.
    const ::fixy::FixedText<17> head_line = ::fixy::join_text<17>(hex_digits_(head_.raw()), ::fixy::TextLiteral{"\n"});
    return with_file_ctx_(file_ctx, [&](auto ctx) {
        return put_file_<cipher::durable::head_advance_stance::commit_type>(ctx, root_directory_, "HEAD",
                                                                            head_line.view())
            .is_ok();
    });
}

Cipher::AppendedCommits Cipher::append_commits_(FileCtx const& file_ctx, ::fixy::View<StoredCommit const> commits) {
    CRUCIBLE_PRE(commits.size() <= kGroupRegions);
    ::fixy::FixedText<kGroupRegions * kLineBytes> lines{};
    ::fixy::FixedList<LogEntry, kGroupRegions> entries{};
    ::fixy::Option<CommitError> stop{};
    ::fixy::Option<::fixy::session::StepId> last = last_committed_step();
    for (StoredCommit const& commit : commits) {
        // Weakly increasing, not strictly: duplicate step ids are accepted
        // at this gate.  The strict consecutive-by-one check belongs to the
        // session-event batch invariant, not to the head log.  The log of an
        // earlier run can hold a later step than the caller, so a step out of
        // order is an error of the commit.  A refused step writes nothing and
        // takes no place, and load_log refuses a step above the ceiling, so each
        // commit that this function makes loads again.
        const std::uint64_t step = commit.step_id.raw();
        if (step > MAX_COMMIT_STEP) {
            stop = ::fixy::some(CommitError::step_above_limit);
        } else if (last.is_some_and([step](::fixy::session::StepId before) noexcept { return step < before.raw(); })) {
            stop = ::fixy::some(CommitError::step_order);
        } else if (commits_.get() == MAX_COMMIT_ORDER) {
            stop = ::fixy::some(CommitError::order_exhausted);
        }
        if (stop.is_some()) break;
        last = ::fixy::some(commit.step_id);
        // The commit takes the next place before its append.  A write that
        // passed before a failed flush can leave the record in the file, and a
        // reopen then reads that commit.  So a failed append keeps its place,
        // and the next commit gets a larger one.  The load takes no place above
        // MAX_COMMIT_ORDER, and the count stops there, so each place that this
        // function writes loads again.
        commits_.bump();
        const ::fixy::session::CipherEventOrder order{commits_.get()};
        if (entries.size() != 0) lines.append('\n').expect("the text has room for a line of each commit");
        const ::fixy::FixedText<kLineBytes - 1> line = ::fixy::join_text<kLineBytes - 1>(
            ::fixy::DecimalText{step}, ::fixy::TextLiteral{","}, hex_digits_(commit.hash.raw()),
            ::fixy::TextLiteral{","}, ::fixy::DecimalText{order.raw()});
        lines.append(line.view()).expect("the text has room for a line of each commit");
        static_cast<void>(
            entries
                .append(SessionEvent::cipher_event(::fixy::session::SessionOp::StoreCommitted, commit.step_id,
                                                   ::fixy::session::StateHash{commit.hash.raw()}, order))
                .expect("the list has room for each commit"));
    }
    if (entries.size() == 0) return AppendedCommits{.count = 0, .stop = stop};

    // The frame is the commit of each of its lines, and it is durable before
    // HEAD moves.  A failed append moves no head, so this store and a reopen
    // agree.  One frame has one checksum, so a stop of the host leaves all of its
    // commits or none.  A frame for each commit in one append would not do: the
    // disk can keep a later page of the append and lose an earlier one, and a torn
    // frame before a whole one is a damage of the log.
    const ::fixy::Result<::fixy::Unit, ::fixy::fs::DurableFault> appended = with_file_ctx_(file_ctx, [&](auto ctx) {
        return append_entry_at_(ctx, root_directory_, EntryName{"log"}, lines.view(), ::fixy::ByteCount{MAX_LOG_BYTES});
    });
    if (appended.is_err()) {
        const CommitError refusal = appended.is_err_and(is_full_)     ? CommitError::log_full
                                  : appended.is_err_and(is_poisoned_) ? CommitError::log_poisoned
                                                                      : CommitError::log_append;
        return AppendedCommits{.count = 0, .stop = ::fixy::some(refusal)};
    }
    for (LogEntry const& entry : entries) {
        head_ = committed_hash_(entry);
        log_.append(allocation_, LogEntry{entry});
    }
    return AppendedCommits{.count = entries.size(), .stop = stop};
}

// HEAD holds the hash in hexadecimal, with a newline after it.  The digits
// are the characters before the first newline, or the whole text when it
// holds no newline.  A corrupt HEAD gives no hash.
::fixy::Option<ContentHash> Cipher::parse_head_(::fixy::TextView text) noexcept {
    const std::size_t digit_count = ::fixy::find(text, '\n').value_or(text.size());
    return ::foundation::core::parse_hex<std::uint64_t>(text.window(0, digit_count).value_or(::fixy::TextView{}))
        .ok()
        .map([](std::uint64_t raw) noexcept { return ContentHash{raw}; });
}

// The two members of the resident cache are cold.  A store and a load wait
// on the disk, so the code of the cache needs no speed.  A cold body also
// takes no part of the inline budget of this unit.
[[gnu::cold]] ::fixy::View<const std::byte> Cipher::cached_bytes(ContentHash hash) const noexcept {
    // The hit moves to the end, so it becomes the last entry and the other
    // entries keep their order of use.  No two entries share a hash.
    // Complexity: linear in the count of entries.
    const auto hit =
        resident_cache_.move_to_back_if([hash](const CachedObjectBytes& entry) noexcept { return entry.hash == hash; });
    return hit.match([](const auto& entry) noexcept { return entry->bytes.view(); },
                     [] noexcept { return ::fixy::View<const std::byte>{}; });
}

[[gnu::cold]] void Cipher::remember_cached_bytes(ContentHash hash, ::fixy::View<const std::byte> bytes) const {
    if (!hash || bytes.size() == 0 || bytes.size() > MAX_RESIDENT_CACHE_BYTES) {
        return;
    }
    for (const CachedObjectBytes& entry : resident_cache_) {
        if (entry.hash == hash) return;
    }

    // The loop leaves at most MAX_RESIDENT_CACHE_ENTRIES - 1 entries, so
    // the append below stays in the capacity of the cache.  Each pass takes
    // the first entry, which is the least recent one, and the loop stops at
    // an empty cache.  Complexity: linear in the count of entries for each
    // pass.
    bool is_evicted = true;
    while (is_evicted
           && (resident_cache_.size() >= MAX_RESIDENT_CACHE_ENTRIES
               || resident_cache_bytes_ + bytes.size() > MAX_RESIDENT_CACHE_BYTES)) {
        is_evicted = resident_cache_.remove(::fixy::index<0>())
                         .match(
                             [this](CachedObjectBytes evicted) noexcept {
                                 resident_cache_bytes_ -= evicted.bytes.size();
                                 return true;
                             },
                             [] noexcept { return false; });
    }

    resident_cache_bytes_ += bytes.size();
    const bool is_full = resident_cache_
                             .append(CachedObjectBytes{
                                 .hash = hash,
                                 .bytes = copy_bytes_(allocation_, bytes),
                             })
                             .is_err();
    if (is_full) [[unlikely]] {
        ::fixy::fatal("the resident cache has no room after its eviction");
    }
}

::fixy::TextView Cipher::open_error_text(OpenError reason) noexcept {
    switch (reason) {
        case OpenError::missing:
            return ::fixy::TextView{"a part of the root does not exist, and the plan of the set does not make it"};
        case OpenError::not_a_directory:
            return ::fixy::TextView{"a part of the root is no directory or is a link, or the root is a link"};
        case OpenError::no_permission:
            return ::fixy::TextView{"the process may not make or open a part of the root"};
        case OpenError::open_failed:
            return ::fixy::TextView{"the make or the open of a part of the root fails"};
        case OpenError::log_unreadable:
            return ::fixy::TextView{
                "the log of the commits does not read whole: a read error, or more than MAX_LOG_BYTES"};
        case OpenError::log_not_framed:
            return ::fixy::TextView{"the log of the commits is no framed log: a store that predates the framed form of "
                                    "the log, or a file of another kind at the name of the log"};
        case OpenError::log_of_another_version:
            return ::fixy::TextView{"another build of Crucible wrote the store in another version of its log, which "
                                    "this build does not read: give the store a new root"};
        case OpenError::log_damaged:
            return ::fixy::TextView{"the log of the commits holds a damage that no stop of the host can leave, so the "
                                    "open keeps each byte of the log and takes no head from it, and only "
                                    "Cipher::open_past_damage goes on"};
        case OpenError::log_poisoned:
            return ::fixy::TextView{"a sync of the log failed in this process, so its records are not sure to be "
                                    "on the disk"};
        case OpenError::no_proc_root:
            return ::fixy::TextView{"the proc root of the set did not open, so the store has no proc root for the "
                                    "link of a durable file"};
        case OpenError::store_in_use:
            return ::fixy::TextView{"another store holds the root, in another process or in this one, and a root holds "
                                    "one open store at a time.  The command lslocks names the process, when the root "
                                    "user runs it on the host and outside a container"};
        case OpenError::root_not_local:
            return ::fixy::TextView{
                "the root is on a file system whose lock does not keep other machines out.  Put it "
                "on a local file system, and for a container on a volume and not into the layer of "
                "the container.  Or state LockReach::stated_one_machine_and_mount, when one machine "
                "opens the root through one mount"};
        case OpenError::root_not_lockable:
            return ::fixy::TextView{"the lock of the root fails, so nothing keeps a second store out"};
        case OpenError::log_changed:
            return ::fixy::TextView{"the log of the commits is not the log of the refusal, or another process changed "
                                    "it in the call.  The names of the files did not change"};
        case OpenError::log_changed_in_exchange:
            return ::fixy::TextView{"another process wrote the log of the commits while the store set it aside, or the "
                                    "look at it failed.  log is the new log now, and the next open passes.  Read the "
                                    "second file, which the report names, before you open the store again"};
        case OpenError::log_of_another_user:
            return ::fixy::TextView{"the log of the commits belongs to another user, and this process may not give the "
                                    "new log that owner.  Run the call as the user that the report names, or as root"};
        case OpenError::log_names_taken:
            return ::fixy::TextView{"a file stands at each second name of the damaged log.  Read the files "
                                    "log.damaged-* of the root, because one of them can hold a commit that log does "
                                    "not hold.  Then move them away"};
        case OpenError::log_not_set_aside:
            return ::fixy::TextView{"the new log of the commits was not written, or the file system did not exchange "
                                    "it with the damaged log, so the damaged log keeps its name and each byte"};
        case OpenError::log_exchange_not_synced:
            return ::fixy::TextView{"the new log of the commits is at the name of the log and the damaged log is at "
                                    "its second name, but the sync of the root failed, so a stop of the host can "
                                    "still change the two names back"};
        case OpenError::no_memory:
            return ::fixy::TextView{"the host refused the memory of the open, and a later open can work"};
        default:
            ::fixy::unreachable();
    }
}

::fixy::TextView Cipher::persist_refusal_text(PersistRefusal reason) noexcept {
    switch (reason) {
        case PersistRefusal::empty_batch:
            return ::fixy::TextView{"the batch holds no event"};
        case PersistRefusal::batch_above_limit:
            return ::fixy::TextView{"the batch holds more events than the limit of a batch"};
        case PersistRefusal::entry_encode_failed:
            return ::fixy::TextView{"the federation entry of the batch does not encode"};
        case PersistRefusal::session_directory_failed:
            return ::fixy::TextView{"the directory of the session does not open, or its sync fails"};
        case PersistRefusal::stored_batch_differs:
            return ::fixy::TextView{"the store holds a batch file of the hash with different bytes"};
        case PersistRefusal::batch_write_failed:
            return ::fixy::TextView{"the write or the flush of the batch file fails"};
        case PersistRefusal::no_keep_commit:
            return ::fixy::TextView{"the file system of the store has neither RENAME_NOREPLACE nor hard links, so the "
                                    "store writes no batch there: put the store on another file system"};
        case PersistRefusal::index_append_failed:
            return ::fixy::TextView{"the append or the flush of the index line fails"};
        case PersistRefusal::index_poisoned:
            return ::fixy::TextView{"a sync of the index of the session failed in this process, so no line of it is "
                                    "sure to be on the disk"};
        case PersistRefusal::forked_child:
            return ::fixy::TextView{"the process is a child after a fork, and its parent owns the store"};
        case PersistRefusal::index_damaged:
            return ::fixy::TextView{"the index of the session holds a damage and does not end with a whole line, or "
                                    "its header is damaged, so the append keeps each byte of it and writes no line"};
        case PersistRefusal::index_full:
            return ::fixy::TextView{"the index of the session holds the most bytes that a load reads"};
        default:
            ::fixy::unreachable();
    }
}

::fixy::Result<::fixy::fs::DirectoryHandle, Cipher::OpenError>
Cipher::open_root_directory_(FileCtx const& file_ctx, ::foundation::os::RootSetRef const& roots, RootKey key) {
    // The set opened the root with O_NOFOLLOW, so a root that is a link gives
    // not_a_directory: the durable-on-return contract needs a root directory
    // whose identity is stable for the life of this instance.  The duplicate
    // keeps that identity after the end of the set.
    using Opened = ::fixy::Result<::fixy::fs::DirectoryHandle, OpenError>;
    return with_file_ctx_(file_ctx, [&](auto const& ctx) -> Opened {
        return ::fixy::fs::open_root<::fixy::fs::directory_rights>(ctx, roots, key).map_err(open_error_of_);
    });
}

::fixy::Result<::fixy::fs::DirectoryLock, Cipher::OpenError>
Cipher::lock_root_(FileCtx const& file_ctx, ::fixy::fs::DirectoryHandle const& directory, ::fixy::fs::LockReach reach) {
    using Locked = ::fixy::Result<::fixy::fs::DirectoryLock, OpenError>;
    return with_file_ctx_(file_ctx, [&directory, reach](auto const& ctx) -> Locked {
        return ::fixy::fs::mint_directory_lock(ctx, directory.ref(), reach)
            .map_err([](::fixy::fs::DirectoryLockFault fault) noexcept {
                switch (fault.refusal) {
                    case ::fixy::fs::LockRefusal::in_use:
                        return OpenError::store_in_use;
                    case ::fixy::fs::LockRefusal::not_local:
                        return OpenError::root_not_local;
                    case ::fixy::fs::LockRefusal::failed:
                    default:
                        ::fixy::report(::fixy::Sink::Err,
                                       "[crucible] the lock of the root of the Cipher store fails with the errno {}\n",
                                       ::foundation::os::error_number(fault.error));
                        return OpenError::root_not_lockable;
                }
            });
    });
}

::fixy::Result<::fixy::fs::ProcRoot, Cipher::OpenError>
Cipher::open_proc_root_(FileCtx const& file_ctx, ::foundation::os::RootSetRef const& roots) {
    // The duplicate keeps the proc root after the end of the set.
    using Opened = ::fixy::Result<::fixy::fs::ProcRoot, OpenError>;
    return with_file_ctx_(file_ctx, [&roots](auto const& ctx) -> Opened {
        return ::fixy::fs::open_proc_root(ctx, roots).map_err([](::foundation::os::Errno) noexcept {
            return OpenError::no_proc_root;
        });
    });
}

::fixy::Result<::fixy::Unit, Cipher::OpenError> Cipher::set_log_aside_(FileCtx const& file_ctx,
                                                                       ::foundation::effects::Alloc allocation,
                                                                       cipher::DamagedLog const& damaged_log) {
    using ::fixy::fs::LogAsideRefusal;
    const auto open_error_of_fault = [&damaged_log](::fixy::fs::LogAsideFault fault) noexcept {
        // The second name is one that the door made, so it fits.
        const ::fixy::fs::LogAsideName aside =
            ::fixy::fs::log_aside_name("log", damaged_log.offset(), fault.name_number)
                .expect("the second name of the log fits one entry");
        const auto report_second_file = [&aside, fault]() noexcept {
            if (!fault.keeps_second_file) return;
            ::fixy::report(::fixy::Sink::Err,
                           "[crucible] the Cipher store did not set its damaged log aside: the files log and {} both "
                           "stay, and one of them can hold a record that the other one does not hold\n",
                           aside.c_text().view());
        };
        switch (fault.reason) {
            case LogAsideRefusal::unreadable:
                return fault.error == ::foundation::os::Errno::enomem ? OpenError::no_memory
                                                                      : OpenError::log_unreadable;
            case LogAsideRefusal::poisoned:
                return OpenError::log_poisoned;
            case LogAsideRefusal::other_owner:
                ::fixy::report(::fixy::Sink::Err,
                               "[crucible] the log of the Cipher store belongs to the user {}: run the call as that "
                               "user or as root\n",
                               std::to_underlying(fault.owner));
                return OpenError::log_of_another_user;
            case LogAsideRefusal::names_taken:
                return OpenError::log_names_taken;
            case LogAsideRefusal::changed:
                report_second_file();
                return OpenError::log_changed;
            case LogAsideRefusal::changed_in_exchange:
                ::fixy::report(::fixy::Sink::Err,
                               "[crucible] log is the new log of the Cipher store now, and the next open passes.  Read "
                               "{} before you open the store again: it can hold a commit that log does not hold, or "
                               "have other rights\n",
                               aside.c_text().view());
                return OpenError::log_changed_in_exchange;
            case LogAsideRefusal::not_locked:
            case LogAsideRefusal::not_exchanged:
                ::fixy::report(::fixy::Sink::Err,
                               "[crucible] a call for the new log of the Cipher store fails with the errno {}\n",
                               ::foundation::os::error_number(fault.error));
                report_second_file();
                return OpenError::log_not_set_aside;
            case LogAsideRefusal::exchange_not_synced:
                ::fixy::report(::fixy::Sink::Err,
                               "[crucible] log is the new log of the Cipher store now, and {} is the damaged log, but "
                               "the sync of the root failed\n",
                               aside.c_text().view());
                return OpenError::log_exchange_not_synced;
            default:
                ::fixy::unreachable();
        }
    };
    CRUCIBLE_TRY(aside, with_file_ctx_(file_ctx, [&](auto const& ctx) {
                            return ::fixy::fs::set_log_aside_at(ctx, allocation, root_lock_, proc_root_.ref(),
                                                                root_directory_.ref(), "log", damaged_log.damage_);
                        }).map_err(open_error_of_fault));
    log_loss_.damaged_bytes =
        ::fixy::ByteCount{::fixy::saturating_add(aside.damaged_bytes.raw(), aside.torn_bytes.raw())};
    log_loss_.lost_behind_last = most_commits_in_(aside.tail_bytes.raw());
    log_loss_.zero_bytes = aside.zero_bytes;
    for (const ::fixy::fs::GroupId group : aside.lost_group) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the new log of the Cipher store has no right for the group {} of the damaged log, "
                       "because this process may not give that group: set the group and the mode of log by hand\n",
                       std::to_underlying(group));
    }
    ::fixy::report(::fixy::Sink::Err,
                   "[crucible] the Cipher store keeps its damaged log as {}: {} bytes of it are in no whole record, "
                   "and the new log holds each whole record\n",
                   aside.name.c_text().view(), log_loss_.damaged_bytes.raw());
    return ::fixy::Unit{};
}

::fixy::Result<::fixy::Unit, Cipher::OpenRefusal> Cipher::read_root_state_(FileCtx const& file_ctx,
                                                                           ::foundation::effects::Alloc allocation) {
    open_id_ = StoreOpenId{detail_store_open::next_open.fetch_add_acq_rel(std::uint64_t{1})};

    // The open makes objects when it is missing and syncs the root, which
    // holds it.  It does not open objects, because each store of an object
    // opens it.  So a failure here, and an entry at objects that is no
    // directory, show in the first store.
    static_cast<void>(with_file_ctx_(
        file_ctx, [&](auto ctx) { return make_durable_directory_at_(ctx, root_directory_, "objects"); }));

    CRUCIBLE_TRY(_, load_log(file_ctx, allocation));
    CRUCIBLE_TRY(_, find_set_aside_commits_(file_ctx, allocation));

    // The log is the record of the commits, so its last commit is the
    // head.  HEAD can lag the log after a failed HEAD write, so it gives the
    // head only when the log holds no commit.  A missing, long or corrupt HEAD
    // gives no hash.
    ::fixy::GrowText head_text = ::fixy::mint_grow_text(MAX_HEAD_BYTES);
    const ::fixy::Result<std::size_t, ::foundation::os::Errno> head_read = with_file_ctx_(file_ctx, [&](auto ctx) {
        return ::fixy::fs::read_whole_at(ctx, allocation, root_directory_.ref(), "HEAD", head_text);
    });
    // A HEAD with no memory for it is no missing HEAD, so the store does not open on it.
    const bool is_refused = head_read.is_err_and(
        [](::foundation::os::Errno error) noexcept { return error == ::foundation::os::Errno::enomem; });
    if (is_refused) return ::fixy::err(OpenRefusal{OpenError::no_memory});
    const bool is_head_read = head_read.is_ok();
    const ::fixy::HeapText head = ::fixy::freeze(std::move(head_text));
    const ContentHash written_head = is_head_read ? parse_head_(head.view()).value_or(ContentHash{}) : ContentHash{};
    // A lagging HEAD names an earlier commit of the log.  So a hash that no
    // commit of the log has names a commit that the log lost.
    if (written_head && !holds_commit_of_(written_head)) log_loss_.unlogged_head = ::fixy::some(written_head);
    head_ = latest_committed_head();
    if (!head_) head_ = written_head;
    report_log_loss_();
    return ::fixy::Unit{};
}

bool Cipher::holds_commit_of_(ContentHash content_hash) const noexcept {
    std::size_t end = log_.size();
    while (end > 0) {
        --end;
        const LogEntry& entry = log_[end];
        if (commits_head_(entry) && committed_hash_(entry) == content_hash) return true;
    }
    return false;
}

bool Cipher::holds_commit_at_(::fixy::session::StepId step, ContentHash content_hash,
                              ::fixy::session::CipherEventOrder order) const noexcept {
    std::size_t first = 0;
    std::size_t end = log_.size();
    while (first < end) {
        const auto middle = ::fixy::midpoint(first, end);
        if (log_[middle].cipher_event_order().raw() < order.raw()) {
            first = middle + 1;
        } else {
            end = middle;
        }
    }
    if (first == log_.size()) return false;
    const LogEntry& entry = log_[first];
    return entry.cipher_event_order() == order && entry.step_id() == step && committed_hash_(entry) == content_hash;
}

::fixy::Result<::fixy::Unit, Cipher::OpenRefusal>
Cipher::find_set_aside_commits_(FileCtx const& file_ctx, ::foundation::effects::Alloc allocation) {
    bool is_refused = false;
    const auto read_file = [this, &file_ctx, &is_refused](const ::foundation::os::EntryName name) noexcept {
        std::size_t lost = 0;
        // A record that no load of a log takes (load_log) is no commit.
        const auto take_line = [this, name, &lost](::fixy::TextView text) noexcept {
            for (const LogLine& line : parse_log_line_(text)) {
                if (line.hash == 0 || line.step > MAX_COMMIT_STEP || line.order > MAX_COMMIT_ORDER) continue;
                if (holds_commit_at_(::fixy::session::StepId{line.step}, ContentHash{line.hash},
                                     ::fixy::session::CipherEventOrder{line.order})) {
                    continue;
                }
                ++lost;
                const ::fixy::FixedText<16> hash_digits = hex_digits_(line.hash);
                ::fixy::report(::fixy::Sink::Err,
                               "[crucible] the file {} of the Cipher store holds a commit that the store does not "
                               "have: the hash {} at the step {} with the place {}\n",
                               name.view(), hash_digits.view(), line.step, line.order);
            }
            return ::foundation::os::Visit::proceed;
        };
        const auto take_record = [&take_line](::fixy::View<std::byte const> payload) noexcept {
            return for_each_log_line_(payload, take_line);
        };
        const ::fixy::Result<::fixy::fs::FramesPastDamage, ::fixy::fs::DurableFault> read =
            with_file_ctx_(file_ctx, [&](auto const& ctx) {
                return ::fixy::fs::read_frames_past_damage_at(ctx, root_directory_.ref(), name.c_text(),
                                                              ::fixy::ByteCount{MAX_LOG_BYTES}, take_record);
            });
        log_loss_.set_aside_commits += lost;
        if (read.is_ok()) return;
        is_refused = read.is_err_and(is_out_of_memory_);
        if (is_refused) return;
        ++log_loss_.unread_set_aside_logs;
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the file {} of the Cipher store does not read as a log, so no open can tell if it "
                       "holds a commit that the store does not have\n",
                       name.view());
    };
    with_file_ctx_(file_ctx,
                   [&](auto const& ctx) {
                       return ::fixy::fs::list_entries(ctx, allocation, root_directory_.ref(), kRootEntryBound);
                   })
        .match(
            [&read_file, &is_refused](::foundation::os::EntryList entries) noexcept {
                entries.for_each([&read_file, &is_refused](::foundation::os::DirectoryEntry const& entry) noexcept {
                    if (::fixy::starts_with(entry.name().view(), kSetAsidePrefix)) read_file(entry.name());
                    return is_refused ? ::foundation::os::Visit::stop : ::foundation::os::Visit::proceed;
                });
            },
            [this, &is_refused](::foundation::os::ListingError fault) noexcept {
                is_refused = fault.error == ::foundation::os::Errno::enomem;
                if (is_refused) return;
                ++log_loss_.unread_set_aside_logs;
                ::fixy::report(
                    ::fixy::Sink::Err,
                    "[crucible] the root of the Cipher store does not list, with the errno {}, so no open can "
                    "tell if a file log.damaged-* holds a commit that the store does not have\n",
                    ::foundation::os::error_number(fault.error));
            });
    if (is_refused) return ::fixy::err(OpenRefusal{OpenError::no_memory});
    if (log_loss_.set_aside_commits != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] each open of the Cipher store names these {} commits until you move the files "
                       "log.damaged-* out of its root\n",
                       log_loss_.set_aside_commits);
    }
    return ::fixy::Unit{};
}

// The load of the log reports each record that it skips, with its number and
// its reason, so this report leaves them out.
void Cipher::report_log_loss_() const noexcept {
    if (log_loss_.cut_bytes.raw() != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the log of the Cipher store ends with {} bytes of a cut record: a stop of the host "
                       "cut its append, and the next commit removes the bytes\n",
                       log_loss_.cut_bytes.raw());
    }
    // A place with no record is a loss only beside a damage, because a failed
    // append takes a place too.
    if (log_loss_.damaged_bytes.raw() != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the Cipher store lost at most {} commits before the last record of its log, and at "
                       "most {} commits behind it\n",
                       log_loss_.missing_places, log_loss_.lost_behind_last);
    }
    if (log_loss_.zero_bytes.raw() != 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the damaged log of the Cipher store ends with {} zero bytes, which no limit counts: "
                       "each commit whose record turned into zeros is lost too\n",
                       log_loss_.zero_bytes.raw());
    }
    for (const ContentHash lost : log_loss_.unlogged_head) {
        const ::fixy::FixedText<16> hash_digits = hex_digits_(lost.raw());
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the Cipher store lost a commit: HEAD names {}, and no record of the log has that "
                       "hash\n",
                       hash_digits.view());
    }
}

::fixy::Result<::fixy::Unit, Cipher::OpenRefusal> Cipher::load_log(FileCtx const& file_ctx,
                                                                   ::foundation::effects::Alloc allocation) {
    // The read takes a log of at most MAX_LOG_BYTES.  A missing log is the
    // empty log of a new store.  Each other error of the read refuses the
    // open: a read that stops gives a part of the log, and an open on a part
    // of the log takes an older head.  The read goes on past a damage only to
    // tell a damaged log from a file of another kind, and a damage refuses the
    // open.  A torn last frame is no error of the read: the read stops before
    // it.  The load replays the lines only after the read gave each frame.
    //
    // A log that a failed sync of this process poisoned refuses the open,
    // also for a store other than the one that saw the failure.  Linux marks
    // the pages of a failed writeback clean, so the read below would give a
    // record whose bytes are not on the disk.
    const bool is_poisoned = with_file_ctx_(file_ctx, [&](auto ctx) {
        return ::fixy::fs::check_durable_log_at(ctx, root_directory_.ref(), "log").is_err_and(is_poisoned_);
    });
    if (is_poisoned) {
        return ::fixy::err(OpenRefusal{OpenError::log_poisoned});
    }
    // The parse of each line of the log, in the order of the file: the line,
    // or no value for a line that does not parse.
    ::fixy::SegmentList<::fixy::Option<LogLine>> parsed_lines{};
    bool has_each_line = true;
    const auto take_line = [&parsed_lines, &has_each_line, allocation](::fixy::TextView text) noexcept {
        has_each_line = parsed_lines.try_append(allocation, parse_log_line_(text)).is_ok();
        return has_each_line ? ::foundation::os::Visit::proceed : ::foundation::os::Visit::stop;
    };
    const auto take_record = [&take_line](::fixy::View<std::byte const> payload) noexcept {
        return for_each_log_line_(payload, take_line);
    };
    const ::fixy::Result<::fixy::fs::FramesPastDamage, ::fixy::fs::DurableFault> read =
        with_file_ctx_(file_ctx, [&](auto const& ctx) {
            return ::fixy::fs::read_frames_past_damage_at(ctx, root_directory_.ref(), "log",
                                                          ::fixy::ByteCount{MAX_LOG_BYTES}, take_record);
        });
    if (read.is_err_and(is_missing_file_)) {
        return ::fixy::Unit{};
    }
    if (!has_each_line || read.is_err_and(is_out_of_memory_)) {
        return ::fixy::err(OpenRefusal{OpenError::no_memory});
    }
    if (read.is_err_and(is_of_another_version_)) {
        const ::fixy::Option<::fixy::fs::FramedLogVersion> version = with_file_ctx_(file_ctx, [&](auto const& ctx) {
            return ::fixy::fs::framed_log_version_at(ctx, root_directory_.ref(), "log")
                .value_or(::fixy::Option<::fixy::fs::FramedLogVersion>{::fixy::none});
        });
        for (const ::fixy::fs::FramedLogVersion found : version) {
            ::fixy::report(::fixy::Sink::Err,
                           "[crucible] the log of the Cipher store has the version {}, and this build reads the "
                           "version {} alone, so the store does not open: give it a new root\n",
                           std::to_underlying(found), std::to_underlying(::fixy::fs::kFramedLogVersion));
            return ::fixy::err(OpenRefusal{found});
        }
        return ::fixy::err(OpenRefusal{OpenError::log_unreadable});
    }
    if (read.is_err_and(is_damaged_)) {
        return ::fixy::err(OpenRefusal{OpenError::log_not_framed});
    }
    if (read.is_err()) {
        return ::fixy::err(OpenRefusal{OpenError::log_unreadable});
    }
    const ::fixy::fs::FramesPastDamage found = past_damage_of_(read);
    for (const ::fixy::fs::LogDamage damage : found.first_damage) {
        return ::fixy::err(OpenRefusal{damage});
    }
    log_loss_.cut_bytes = found.torn_bytes;
    // Appends the commit of one line that parsed, or gives the reason that
    // the load skips the line.  An append that the host refuses ends the load.
    bool has_each_commit = true;
    const auto replay_line = [this, allocation,
                              &has_each_commit](LogLine const& line) noexcept -> ::fixy::Option<LogLineSkip> {
        // A step above the ceiling is corrupt: advance_head refuses such a
        // step, and a run that opens the store starts after the last step.
        if (line.step > MAX_COMMIT_STEP) return ::fixy::some(LogLineSkip::step_above_limit);
        // An order above the ceiling is corrupt: advance_head writes no such
        // order.  A line that took the count past the ceiling would make
        // each later line a place that does not grow, and each later commit
        // would find no place.
        if (line.order > MAX_COMMIT_ORDER) return ::fixy::some(LogLineSkip::order_above_limit);
        // The hash zero is the sentinel of no content, and record_event
        // refuses it.  A line that took it would be a commit with no head: the
        // open would take the head from HEAD, which then names no commit of
        // the log, and hash_at_step would give no content at its step.
        if (line.hash == 0) return ::fixy::some(LogLineSkip::zero_hash);
        // The log only grows in step order, and its append checks that
        // order with a contract that aborts.  A line out of order is a
        // corrupt line, so it is skipped like the others.
        if (!log_.empty() && line.step < log_.back().step_id().raw()) return ::fixy::some(LogLineSkip::step_order);
        // Each commit takes a larger place than the commit before it, also
        // after a failed append, so a place that does not grow is a corrupt
        // line.  The test keeps the count from going back.
        if (line.order <= commits_.get()) return ::fixy::some(LogLineSkip::order_not_growing);

        log_loss_.missing_places += line.order - commits_.get() - 1;
        commits_.advance(line.order);
        has_each_commit =
            log_.try_append(allocation, SessionEvent::cipher_event(::fixy::session::SessionOp::StoreCommitted,
                                                                   ::fixy::session::StepId{line.step},
                                                                   ::fixy::session::StateHash{line.hash},
                                                                   ::fixy::session::CipherEventOrder{line.order}))
                .is_ok();
        return ::fixy::none;
    };
    // The number of the line of the loop below, from one.  A report gives
    // the number and the fields that parsed, and no byte of the line, because
    // the bytes come from outside the process.
    std::uint64_t line_number = 0;
    const auto report_line = [this, &line_number](LogLineSkip reason) noexcept {
        ++log_loss_.skipped_records;
        ::fixy::report(::fixy::Sink::Err, "[crucible] the Cipher store skips the line {} of its head log: {}\n",
                       line_number, log_line_skip_text_(reason));
    };
    const auto report_fields = [this, &line_number](LogLine const& line, LogLineSkip reason) noexcept {
        ++log_loss_.skipped_records;
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible] the Cipher store skips the line {} of its head log, with the step {} and the order "
                       "{}: {}\n",
                       line_number, line.step, line.order, log_line_skip_text_(reason));
    };
    for (::fixy::Option<LogLine> const& parsed : parsed_lines) {
        ++line_number;
        parsed.match(
            [&](LogLine const& line) noexcept {
                replay_line(line).match([&](LogLineSkip reason) noexcept { report_fields(line, reason); },
                                        [] noexcept {});
            },
            [&] noexcept { report_line(LogLineSkip::malformed); });
        if (!has_each_commit) return ::fixy::err(OpenRefusal{OpenError::no_memory});
    }
    return ::fixy::Unit{};
}

}  // namespace crucible
