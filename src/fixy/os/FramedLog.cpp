// The parts of the walk of a framed log that call no visit of a caller (the
// framed log of fixy/os/Fs.h): the checks of a frame, the rule of a torn tail,
// the read of the header, the search for a frame behind a damage, the scan of
// the mint, and the exchange of a damaged log with its new log.  They stand here
// and not in the header, so a unit that reads a framed log compiles none of them.

#include <fixy/os/Fs.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::fs::detail {

namespace {

namespace core = ::foundation::core;
using ::foundation::os::Errno;

// True when a payload can hold length bytes.
[[nodiscard]] constexpr bool is_payload_length(std::uint64_t length) noexcept {
    return length != 0 && length <= kMaxFramePayload;
}

// The place in held of the first whole frame that starts at first or after it
// and before end, or no value.  held holds bytes of the file from the offset
// at.  Complexity: two length words for each place.  A checksum runs only where
// the two words agree, so at most one runs for each place.  The checksum has 64
// bits and holds the offset, so bytes that are no frame pass it with a chance
// of 2^-64 for each place.
[[nodiscard]] core::Option<std::size_t> first_whole_frame(core::View<std::byte const> held, FileOffset at,
                                                          std::size_t first, std::size_t end) noexcept {
    for (std::size_t start = first; start < end && start + kFrameOverheadBytes < held.size(); ++start) {
        core::View<std::byte const> const rest =
            held.window(start, held.size() - start).expect("the start is inside the bytes");
        FileOffset const offset{at.raw() + core::saturating_narrow<std::int64_t>(start)};
        if (whole_frame_length_(rest, offset).is_some()) return core::Option<std::size_t>::some(start);
    }
    return core::none;
}

// True when a whole frame starts in rest after its first byte.  rest holds at
// most kMaxFrameBytes bytes of the file from the offset at, so the chance of a
// false frame is less than 2^-51.  Complexity: that of first_whole_frame.
[[nodiscard]] bool holds_whole_frame(core::View<std::byte const> rest, FileOffset at) noexcept {
    return first_whole_frame(rest, at, 1, rest.size()).is_some();
}

// The count of the bytes of held up to its last byte that is not zero, with that
// byte, or zero when each byte is zero.  held holds at most kMaxFrameBytes bytes.
// The compare with a block of zeros comes first, because most calls get zeros.
[[nodiscard]] std::size_t count_to_last_used(core::View<std::byte const> held) noexcept {
    static constexpr core::FixedArray<std::byte, kMaxFrameBytes> kZeros{};
    if (core::equal(held, kZeros.view().window(0, held.size()).expect("held is not longer than a frame"))) return 0;
    std::size_t used = 0;
    for (std::size_t count = 0; std::byte const byte : held) {
        ++count;
        if (byte != std::byte{0}) used = count;
    }
    return used;
}

// True when word can be what a stop left of the length word length: each of its
// four bytes is the byte of length, or zero for a lost byte.
[[nodiscard]] constexpr bool is_rest_of_length(std::uint64_t word, std::uint64_t length) noexcept {
    bool is_rest = true;
    for (std::uint64_t shift = 0; shift < 32; shift += 8) {
        std::uint64_t const byte = (word >> shift) & 0xFFU;
        is_rest = is_rest && (byte == 0 || byte == ((length >> shift) & 0xFFU));
    }
    return is_rest;
}

// The page of a file: a size of a file that a stop left inside a frame is a
// multiple of it.
constexpr std::size_t kFilePageBytes = 4096;

// The unit of the bytes that a disk writes or loses.
constexpr std::size_t kSectorBytes = 512;

// True when word, the first four bytes of a rest at the offset at, can be the length word
// of a frame of more than count bytes after the loss of one sector.  Only a word that
// crosses the end of a sector can lose a part.  Its other bytes are the ones of the length,
// so the largest length with these bytes decides.
[[nodiscard]] constexpr bool is_split_length_past(std::uint64_t word, FileOffset at, std::size_t count) noexcept {
    std::size_t const in_first_sector = kSectorBytes - core::saturating_narrow<std::size_t>(at.raw()) % kSectorBytes;
    if (in_first_sector >= 4 || word > kMaxFramePayload) return false;
    std::uint64_t const bits = 8 * std::uint64_t{in_first_sector};
    std::uint64_t const first_part = word & ((std::uint64_t{1} << bits) - 1);
    std::uint64_t const second_part = word >> bits;
    if ((first_part == 0) == (second_part == 0)) return false;
    std::uint64_t const largest_rest = (kMaxFramePayload - first_part) >> bits;
    std::uint64_t const largest =
        first_part == 0 ? core::min(word | ((std::uint64_t{1} << bits) - 1), std::uint64_t{kMaxFramePayload})
                        : first_part | (largest_rest << bits);
    return largest + kFrameOverheadBytes > count;
}

// True when one append that a stop of the host cut can leave rest, the bytes of
// the file from the offset at to its end, at most kMaxFrameBytes of them.  No
// whole frame starts in such a rest, and one of these holds:
// 1. The file ends inside the length word of the frame.
// 2. The length word names a frame that ends at the end of the file or past it.
// 3. The frame ends at the end of the file, and each of its two length words is
//    whole or lost.
// 4. The length word is lost, and the file ends at a page boundary inside the
//    frame.  A word that crosses the end of a sector can lose one of its two parts.
// Complexity: that of holds_whole_frame.
[[nodiscard]] bool is_cut_append(core::View<std::byte const> rest, FileOffset at) noexcept {
    std::size_t const count = rest.size();
    if (count < 4) return true;
    if (holds_whole_frame(rest, at)) return false;
    std::uint64_t const word = load_le_(rest, 0, 4);
    if (is_payload_length(word) && word + kFrameOverheadBytes >= count) return true;
    std::size_t const file_bytes = core::saturating_narrow<std::size_t>(at.raw()) + count;
    if (file_bytes % kFilePageBytes == 0 && (word == 0 || is_split_length_past(word, at, count))) return true;
    if (count <= kFrameOverheadBytes) return false;
    std::size_t const length = count - kFrameOverheadBytes;
    return is_rest_of_length(word, length) && is_rest_of_length(load_le_(rest, 4 + length, 4), length);
}

}  // namespace

core::Option<std::size_t> whole_frame_length_(core::View<std::byte const> held, FileOffset at) noexcept {
    if (held.size() <= kFrameOverheadBytes) return core::none;
    std::uint64_t const word = load_le_(held, 0, 4);
    if (!is_payload_length(word)) return core::none;
    std::size_t const length = core::saturating_narrow<std::size_t>(word);
    if (held.size() < length + kFrameOverheadBytes) return core::none;
    if (load_le_(held, 4 + length, 4) != word) return core::none;
    core::View<std::byte const> const payload = held.window(4, length).expect("the frame holds its payload");
    if (load_le_(held, 8 + length, 8) != frame_checksum_(core::bit_cast<std::uint64_t>(at.raw()), payload)) {
        return core::none;
    }
    return core::Option<std::size_t>::some(length);
}

core::Result<bool, Errno> FramedLogDoor::is_torn_tail_(FrameSource source, FileOffset at, FileOffset size) noexcept {
    // What the first bytes of the rest tell.
    struct FirstLook {
        bool is_cut = false;
        bool has_length = false;
    };
    std::size_t const rest_bytes = core::saturating_narrow<std::size_t>(size.raw() - at.raw());
    auto const look_at = [at, rest_bytes](core::View<std::byte const> held) noexcept {
        bool const is_all = held.size() == rest_bytes;
        return FirstLook{
            .is_cut = is_all && is_cut_append(held, at),
            .has_length = held.size() >= 4 && is_payload_length(load_le_(held, 0, 4)),
        };
    };
    CRUCIBLE_TRY(look, read_with_<kMaxFrameBytes>(source, at, core::min(rest_bytes, kMaxFrameBytes), look_at));
    if (look.is_cut) return true;
    return is_zero_from_(source, FileOffset{at.raw() + (look.has_length ? 4 : 0)}, size);
}

core::Result<bool, Errno> FramedLogDoor::is_zero_from_(FrameSource source, FileOffset at, FileOffset size) noexcept {
    std::int64_t next = at.raw();
    while (next < size.raw()) {
        std::size_t const wanted = core::min(core::saturating_narrow<std::size_t>(size.raw() - next), kMaxFrameBytes);
        CRUCIBLE_TRY(used, read_with_<kMaxFrameBytes>(source, FileOffset{next}, wanted, count_to_last_used));
        if (used != 0) return false;
        next += core::saturating_narrow<std::int64_t>(wanted);
    }
    return true;
}

core::Result<FileOffset, Errno> FramedLogDoor::used_end_(FrameSource source, FileOffset from,
                                                         FileOffset size) noexcept {
    std::int64_t end = size.raw();
    while (end > from.raw()) {
        std::size_t const wanted = core::min(core::saturating_narrow<std::size_t>(end - from.raw()), kMaxFrameBytes);
        std::int64_t const start = end - core::saturating_narrow<std::int64_t>(wanted);
        CRUCIBLE_TRY(used, read_with_<kMaxFrameBytes>(source, FileOffset{start}, wanted, count_to_last_used));
        if (used != 0) return FileOffset{start + core::saturating_narrow<std::int64_t>(used)};
        end = start;
    }
    return from;
}

core::Result<bool, Errno> FramedLogDoor::is_above_(FrameSource source, core::ByteCount most) noexcept {
    CRUCIBLE_TRY(size, source.size());
    std::int64_t const bound =
        core::saturating_narrow<std::int64_t>(core::saturating_add(most.raw(), kFramedLogHeaderBytes));
    if (size.raw() <= bound) return false;
    return is_zero_from_(source, FileOffset{bound}, size).map([](bool is_zero) noexcept { return !is_zero; });
}

core::Result<core::Option<FramedLogVersion>, Errno> FramedLogDoor::read_version_(FrameSource source) noexcept {
    constexpr std::size_t kMagicBytes = kFramedLogMagic.size();
    constexpr std::size_t kVersionEnd = kMagicBytes + 4;
    CRUCIBLE_TRY(size, source.size());
    if (size.raw() < std::int64_t{kVersionEnd}) return core::Option<FramedLogVersion>{core::none};
    auto const look_at = [](core::View<std::byte const> held) noexcept -> core::Option<FramedLogVersion> {
        auto const header = framed_log_header_();
        bool const has_magic = core::equal(held.window(0, kMagicBytes).expect("the header holds its magic"),
                                           header.view().window(0, kMagicBytes).expect("the header holds its magic"));
        std::uint32_t const version = core::wrapping_narrow<std::uint32_t>(load_le_(held, kMagicBytes, 4));
        if (!has_magic || version == 0) return core::none;
        return core::some(FramedLogVersion{version});
    };
    return read_with_<kVersionEnd>(source, FileOffset{0}, kVersionEnd, look_at);
}

core::Result<FrameScan, DurableFault> FramedLogDoor::read_header_(FrameSource source, FileOffset size) noexcept {
    std::size_t const wanted = core::min(core::saturating_narrow<std::size_t>(size.raw()), kFramedLogHeaderBytes);
    auto const is_prefix_of_header = [wanted](core::View<std::byte const> held) noexcept {
        auto const header = framed_log_header_();
        return core::equal(held, header.view().window(0, wanted).expect("the header holds the prefix"));
    };
    CRUCIBLE_TRY(
        is_prefix,
        read_with_<kFramedLogHeaderBytes>(source, FileOffset{0}, wanted, is_prefix_of_header).map_err(open_fault_));
    if (is_prefix && wanted == kFramedLogHeaderBytes) return FrameScan{.whole_end = kHeaderEnd};
    if (!is_prefix) {
        CRUCIBLE_TRY(version, read_version_(source).map_err(open_fault_));
        if (version.is_some_and([](FramedLogVersion found) noexcept { return found != kFramedLogVersion; })) {
            return core::err(DurableFault{DurableStep::format, Errno::eopnotsupp, FileOffset{0}});
        }
        // A stop in the append of the header can leave a file of zeros.
        CRUCIBLE_TRY(is_zero, is_zero_from_(source, FileOffset{0}, size).map_err(open_fault_));
        if (!is_zero) return core::err(DurableFault{DurableStep::format, Errno::ebadmsg, FileOffset{0}});
    }
    return FrameScan{
        .needs_header = true,
        .torn_bytes = core::ByteCount{core::saturating_narrow<std::size_t>(size.raw())},
    };
}

core::Result<core::Option<FileOffset>, Errno>
FramedLogDoor::find_whole_frame_(FrameSource source, FileOffset from, FileOffset end, FileOffset size) noexcept {
    // Each window gives kMaxFrameBytes places, and it holds the whole of the
    // largest frame at the last of them.
    constexpr std::size_t kWindowBytes = 2 * kMaxFrameBytes;
    FileOffset at = from;
    while (at < end) {
        std::size_t const wanted = core::min(core::saturating_narrow<std::size_t>(size.raw() - at.raw()), kWindowBytes);
        std::size_t const places =
            core::min(core::saturating_narrow<std::size_t>(end.raw() - at.raw()), kMaxFrameBytes);
        auto const find_in = [at, places](core::View<std::byte const> held) noexcept {
            return first_whole_frame(held, at, 0, places);
        };
        CRUCIBLE_TRY(place, read_with_<kWindowBytes>(source, at, wanted, find_in));
        for (std::size_t const start : place) {
            return core::Option<FileOffset>::some(FileOffset{at.raw() + core::saturating_narrow<std::int64_t>(start)});
        }
        at = FileOffset{at.raw() + core::saturating_narrow<std::int64_t>(kMaxFrameBytes)};
    }
    return core::Option<FileOffset>{core::none};
}

core::Result<FrameScan, DurableFault> FramedLogDoor::scan_(FrameSource source) noexcept {
    CRUCIBLE_TRY(size, source.size().map_err(open_fault_));
    std::int64_t const smallest_log = kHeaderEnd.raw() + core::saturating_narrow<std::int64_t>(kFrameOverheadBytes) + 1;
    if (size.raw() >= smallest_log && is_last_frame_whole_(source, size)) {
        // The last frame holds no zero length, so a file of zeros does not come
        // here, and the header is whole or the fault of its read.
        return read_header_(source, size).map([size](FrameScan) noexcept { return FrameScan{.whole_end = size}; });
    }
    auto visit_nothing = [](core::View<std::byte const>) noexcept { return ::foundation::os::Visit::proceed; };
    return walk_(source, visit_nothing);
}

core::Result<core::Unit, LogAsideFault>
FramedLogDoor::exchange_log_(LogExchangeKeys const& keys, ::foundation::os::OpenNumber directory, core::CText name,
                             core::CText aside, FileStatus const& read_log, Errno put_failure) noexcept {
    int const at = directory.raw();
    auto const status_of = [&keys, at](core::CText entry) noexcept {
        return file_status_beneath_(keys.status, at, entry);
    };
    // The new log has the rights of the log that the door read, so a change of them
    // counts as a change of the log.
    auto const is_read_log = [&read_log](FileStatus const& now) noexcept {
        return now.identity == read_log.identity && now.size == read_log.size && has_same_rights(now, read_log);
    };
    // Removes the new log when the file now at name holds each frame of it, and
    // gives true when the new log is gone.  The log that the door read holds each
    // of them, also after it grew.  Beside another file, or beside no file, the new
    // log can be the last file of its frames, so it stays.
    auto const remove_new_log_beside = [&](core::Result<FileStatus, Errno> const& now) noexcept {
        bool const holds_each_frame = now.is_ok_and([&read_log](FileStatus const& status) noexcept {
            return status.identity == read_log.identity && status.size >= read_log.size;
        });
        return holds_each_frame && unlink_beneath_(keys.removal, at, aside).is_ok();
    };
    // The refusal of a call whose names did not change, or whose failed exchange does
    // not tell which file has which name.  So it looks at name again.
    auto const refuse_unexchanged = [&](Errno failure) noexcept {
        LogAsideFault fault = refuse_as_<LogAsideRefusal::not_exchanged>(failure);
        fault.keeps_second_file = !remove_new_log_beside(status_of(name));
        return fault;
    };
    if (put_failure != kStepPassed) return core::err(refuse_unexchanged(put_failure));

    core::Result<core::Unit, Errno> look_fault{core::Unit{}};
    if (keys.reads_test_faults) look_fault = take_rename_fault_(RenameCall::last_look);
    core::Result<FileStatus, Errno> const before =
        std::move(look_fault).and_then([&status_of, name](core::Unit) noexcept { return status_of(name); });
    if (!before.is_ok_and(is_read_log)) {
        Errno const failure = failure_of_(before);
        bool const is_changed = failure == kStepPassed || failure == Errno::enoent;
        LogAsideFault fault = is_changed ? refuse_as_<LogAsideRefusal::changed>(Errno::estale)
                                         : refuse_as_<LogAsideRefusal::not_exchanged>(failure);
        fault.keeps_second_file = !remove_new_log_beside(before);
        return core::err(fault);
    }

    core::Result<core::Unit, Errno> exchanged{core::Unit{}};
    if (keys.reads_test_faults) exchanged = take_rename_fault_(RenameCall::exchange);
    if (exchanged.is_ok()) exchanged = exchange_names_beneath_(keys.rename, at, name, aside);
    Errno const exchange_failure = failure_of_(exchanged);
    if (exchange_failure != kStepPassed) return core::err(refuse_unexchanged(exchange_failure));

    core::Result<FileStatus, Errno> const after = status_of(aside);
    if (!after.is_ok_and(is_read_log)) {
        // A process that does not take the lock wrote the log after the look before
        // the exchange.  It can have appended to the new log too.  An exchange back
        // opens the same window again, so both files stay, and the refusal names them.
        Errno const failure = failure_of_(after);
        LogAsideFault fault =
            refuse_as_<LogAsideRefusal::changed_in_exchange>(failure == kStepPassed ? Errno::estale : failure);
        fault.keeps_second_file = true;
        return core::err(fault);
    }

    core::Result<core::Unit, Errno> synced{core::Unit{}};
    if (keys.reads_test_faults) synced = take_sync_fault_(SyncCall::exchange);
    if (synced.is_err()) remember_failed_sync_(keys.sync.key<::fixy::atom::syscall::SyscallId::fstat>(), directory);
    if (synced.is_ok()) synced = sync_written_entries_(keys.sync, directory);
    return std::move(synced).map_err([](Errno error) noexcept {
        LogAsideFault fault = refuse_as_<LogAsideRefusal::exchange_not_synced>(error);
        fault.keeps_second_file = true;
        return fault;
    });
}

bool FramedLogDoor::is_last_frame_whole_(FrameSource source, FileOffset size) noexcept {
    // The trailing length of the file: the u32 before the checksum.
    auto const load_length = [](core::View<std::byte const> trailer) noexcept { return load_le_(trailer, 0, 4); };
    std::uint64_t const length =
        read_with_<12>(source, FileOffset{size.raw() - 12}, 12, load_length)
            .match([](std::uint64_t read) noexcept { return read; }, [](Errno) noexcept { return std::uint64_t{0}; });
    if (!is_payload_length(length)) return false;
    std::int64_t const start = size.raw() - core::saturating_narrow<std::int64_t>(length + kFrameOverheadBytes);
    if (start < kHeaderEnd.raw()) return false;
    auto take_nothing = [](core::View<std::byte const>) noexcept {};
    return read_frame_(source, FileOffset{start}, size, take_nothing)
        .is_ok_and([length](core::Option<std::size_t> const& found) noexcept {
            return found.is_some_and([length](std::size_t count) noexcept { return count == length; });
        });
}

}  // namespace fixy::fs::detail
