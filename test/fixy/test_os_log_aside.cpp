// The two doors for a damaged framed log: the read past each damage
// (read_frames_past_damage_at of fixy/os/Fs.h), and the door that sets the damaged
// log aside (set_log_aside_at of fixy/os/DirectoryLock.h).
//
// The read gives each whole frame before and behind a damage, in order, and
// the count of the damaged bytes.  The cases damage the payload and the length
// word of a frame, two frames, the header, and a run of large frames that is
// longer than one window of the search.  A file of another kind stays another
// kind.
//
// The door that sets a log aside exchanges the damaged file with a new log of
// each whole frame, and the damaged file keeps each byte at the second name.  It
// takes the lock of the directory, and another lock gives nothing.  The faults of the
// test refuse each of its steps.  A fault before the exchange, or in it, leaves the
// damaged log at its name and no second file, and the next call passes.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
using ::foundation::os::Errno;
using Bytes = ::fixy::HeapArray<std::byte>;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// A size that holds each file of the test.
constexpr std::size_t kFileBytes = 32768;

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

// Appends payload, a TextView or a View of bytes, as one frame to the log "log"
// under owner.
template <class Payload>
[[nodiscard]] fixy::Result<fixy::Unit, fs::DurableFault> append(fs::TemporaryDirectory const& owner, Payload payload) {
    return fs::mint_framed_log_at(kCtx, owner.ref(), "log")
        .and_then([payload](fs::FramedLog log) noexcept { return fs::append_frame(kCtx, std::move(log), payload); })
        .map([](fs::FramedLog log) noexcept {
            fs::close_framed_log(kCtx, std::move(log));
            return fixy::Unit{};
        });
}

// The bytes of the file name under owner.
[[nodiscard]] Bytes read_bytes(fs::TemporaryDirectory const& owner, fixy::CText name) {
    fs::FileOf<fs::read_only> const file =
        fs::mint_file_at<fs::read_only>(kCtx, owner.ref(), name).expect("the test opens its file").consume();
    auto const [count, buffer] = fixy::with_mut(
        fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<kFileBytes>(), std::byte{0}),
        [&file](auto run) noexcept { return fs::read_full(kCtx, file.ref(), std::move(run)).value_or(0); });
    CRUCIBLE_TEST_ASSERT(kCtx, count < kFileBytes && "a file of the test fits its buffer");
    return fixy::mint_heap_array_copy<std::byte>(kCtx.cap().alloc,
                                                 buffer.view().window(0, count).expect("the read fills its buffer"));
}

// Puts bytes in place of the file name under owner.
void put_bytes(fs::TemporaryDirectory const& owner, fixy::CText name, fixy::View<std::byte const> bytes) {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(
        kCtx, fs::replace_file_at<fs::atomicity::Rename>(kCtx, proc.ref(), owner.ref(), name, bytes).is_ok());
}

// Writes value at the offset place of the log "log" under owner.
void damage_byte(fs::TemporaryDirectory const& owner, std::size_t place, std::byte value) {
    Bytes bytes = read_bytes(owner, "log");
    bytes.set(place, value);
    put_bytes(owner, "log", bytes.view());
}

// A read past damage: the payloads, each followed by '|', and what it found.
// The text holds no payload of more than 16 bytes.
struct PastDamage {
    fixy::FixedText<256> texts{};
    fs::FramesPastDamage found{};
};

[[nodiscard]] fixy::Result<PastDamage, fs::DurableFault> read_past(fs::TemporaryDirectory const& owner,
                                                                   fixy::ByteCount most = fixy::ByteCount{kFileBytes}) {
    PastDamage read{};
    auto const take_payload = [&read](fixy::View<std::byte const> payload) noexcept {
        if (payload.size() <= 16) {
            for (std::byte const byte : payload) {
                read.texts.append(fixy::bit_cast<char>(byte)).expect("the texts fit");
            }
        }
        read.texts.append('|').expect("the texts fit");
        return ::foundation::os::Visit::proceed;
    };
    return fs::read_frames_past_damage_at(kCtx, owner.ref(), "log", most, take_payload)
        .map([&read](fs::FramesPastDamage found) noexcept {
            read.found = found;
            return read;
        });
}

// True when a read past the damage of the log "log" gives texts, damaged_bytes
// and torn_bytes, and the first damage at damaged_at.
[[nodiscard]] bool reads_past(fs::TemporaryDirectory const& owner, fixy::TextView texts, std::size_t damaged_at,
                              std::size_t damaged_bytes, std::size_t torn_bytes = 0) {
    return read_past(owner).is_ok_and([texts, damaged_at, damaged_bytes, torn_bytes](PastDamage const& read) noexcept {
        bool const is_placed = read.found.first_damage.is_some_and([damaged_at](fs::LogDamage const& first) noexcept {
            return first.offset == fs::FileOffset{fixy::saturating_narrow<std::int64_t>(damaged_at)};
        });
        return read.texts.view() == texts && is_placed && read.found.damaged_bytes.raw() == damaged_bytes
            && read.found.torn_bytes.raw() == torn_bytes;
    });
}

// True when read_frames_at gives the payloads of expected for the log "log"
// under owner, each followed by '|'.  A read that refuses the log gives the text
// "refused".
[[nodiscard]] bool reads_whole(fs::TemporaryDirectory const& owner, fixy::TextView expected) {
    fixy::FixedText<256> texts{};
    auto const take_payload = [&texts](fixy::View<std::byte const> payload) noexcept {
        for (std::byte const byte : payload) {
            texts.append(fixy::bit_cast<char>(byte)).expect("the texts fit");
        }
        texts.append('|').expect("the texts fit");
        return ::foundation::os::Visit::proceed;
    };
    bool const is_read = fs::read_frames_at(kCtx, owner.ref(), "log", take_payload).is_ok();
    return is_read ? texts.view() == expected : expected == "refused";
}

// The log of five payloads of three characters.  Each frame has kFrame bytes,
// and frame n starts at frame_at(n).
constexpr std::size_t kFrame = 3 + fs::kFrameOverheadBytes;

[[nodiscard]] constexpr std::size_t frame_at(std::size_t index) { return fs::kFramedLogHeaderBytes + index * kFrame; }

void make_five(fs::TemporaryDirectory const& owner) {
    static_cast<void>(fs::unlink_at(kCtx, owner.ref(), "log").is_ok());
    for (fixy::TextView const text : fixy::FixedArray<fixy::TextView, 5>{"aaa", "bbb", "ccc", "ddd", "eee"}) {
        CRUCIBLE_TEST_ASSERT(kCtx, append(owner, text).is_ok());
    }
}

// Each kind of damage of a frame in the middle hides that frame alone.  Two
// damaged frames hide the two, and a torn last frame behind a damage and a whole
// frame stays a torn tail.  Bytes at the end that no append leaves are damage
// too.
void check_reads_behind_each_damage() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir).is_ok_and([](PastDamage const& read) noexcept {
        return read.texts.view() == "aaa|bbb|ccc|ddd|eee|" && read.found.first_damage.is_none()
            && read.found.damaged_bytes.raw() == 0 && read.found.torn_bytes.raw() == 0;
    }) && "a log with no damage reads as read_frames_at reads it");

    // The places of the frame "bbb": the length word, the payload, the second
    // length word and the checksum.  The length 0x7F passes the end of the
    // frames after it, and the length zero stands for a lost word.
    struct Change {
        std::size_t place = 0;
        std::byte value{};
    };
    for (Change const change :
         fixy::FixedArray<Change, 5>{Change{0, std::byte{0x7F}}, Change{0, std::byte{0}}, Change{4, std::byte{'x'}},
                                     Change{7, std::byte{0x55}}, Change{1, std::byte{0x55}}}) {
        make_five(dir);
        damage_byte(dir, frame_at(1) + change.place, change.value);
        CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|ccc|ddd|eee|", frame_at(1), kFrame));
    }

    Bytes const one_damage = read_bytes(dir, "log");
    put_bytes(dir, "log", one_damage.view().window(0, one_damage.size() - 3).expect("the log holds its start"));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|ccc|ddd|", frame_at(1), kFrame, kFrame - 3));

    put_bytes(dir, "log", one_damage.view());
    damage_byte(dir, frame_at(3) + 4, std::byte{'x'});
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|ccc|eee|", frame_at(1), 2 * kFrame));

    // No whole frame is between the second damage and the torn frame, so the
    // read counts the torn frame as a part of the damage.
    Bytes const two_damages = read_bytes(dir, "log");
    put_bytes(dir, "log", two_damages.view().window(0, two_damages.size() - 3).expect("the log holds its start"));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|ccc|", frame_at(1), 3 * kFrame - 3));

    make_five(dir);
    Bytes const five = read_bytes(dir, "log");
    Bytes longer = fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<frame_at(5) + 40>(),
                                         std::byte{0x5A});
    std::size_t place = 0;
    for (std::byte const byte : five) {
        longer.set(place, byte);
        ++place;
    }
    put_bytes(dir, "log", longer.view());
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|bbb|ccc|ddd|eee|", frame_at(5), 40));
}

// A damaged header is a damage at the offset zero when a whole frame follows it.
// A file with another header and no whole frame gives format.
void check_reads_behind_a_damaged_header() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, 3, std::byte{'x'});
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|bbb|ccc|ddd|eee|", 0, fs::kFramedLogHeaderBytes));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "refused"));

    Bytes const other =
        fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<9000>(), std::byte{'x'});
    put_bytes(dir, "log", other.view());
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir).is_err_and([](fs::DurableFault const& fault) noexcept {
        return fault.step == fs::DurableStep::format && fault.error == Errno::ebadmsg;
    }) && "a file with no whole frame is no framed log");
}

// The version that the header of the log under dir gives, or no value.
[[nodiscard]] fixy::Option<fs::FramedLogVersion> version_of(fs::TemporaryDirectory const& dir) {
    return fs::framed_log_version_at(kCtx, dir.ref(), "log").expect("the log reads");
}

// A header with the magic and another version is no damage, also before whole
// frames, and no door writes to such a log.  The version zero is a damaged header.
void check_refuses_another_version() {
    constexpr std::size_t kVersionPlace = 8;
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, version_of(dir) == fixy::some(fs::kFramedLogVersion));
    auto const is_other_version = [](fs::DurableFault fault) noexcept {
        return fault.step == fs::DurableStep::format && fault.error == Errno::eopnotsupp;
    };
    for (std::uint8_t const version :
         fixy::FixedArray<std::uint8_t, 3>{std::uint8_t{1}, std::uint8_t{3}, std::uint8_t{0xFF}}) {
        make_five(dir);
        damage_byte(dir, kVersionPlace, std::byte{version});
        CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir).is_err_and(is_other_version) && reads_whole(dir, "refused"));
        CRUCIBLE_TEST_ASSERT(kCtx, version_of(dir) == fixy::some(fs::FramedLogVersion{version}));
        Bytes const before = read_bytes(dir, "log");
        CRUCIBLE_TEST_ASSERT(kCtx, fs::mint_framed_log_at(kCtx, dir.ref(), "log")
                                       .match(
                                           [](fs::FramedLog log) noexcept {
                                               fs::close_framed_log(kCtx, std::move(log));
                                               return false;
                                           },
                                           is_other_version));
        Bytes const after = read_bytes(dir, "log");
        CRUCIBLE_TEST_ASSERT(kCtx, fixy::equal(before.view(), after.view()));
    }
    make_five(dir);
    damage_byte(dir, kVersionPlace, std::byte{0});
    CRUCIBLE_TEST_ASSERT(kCtx, version_of(dir).is_none());
    CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, "aaa|bbb|ccc|ddd|eee|", 0, fs::kFramedLogHeaderBytes));
}

// The bound of a read counts the bytes of the frames.  The header and the zeros
// at the end do not count, and a read above the bound gives no frame.
void check_bounds_the_read() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    auto const is_above = [](fs::DurableFault const& fault) noexcept {
        return fault.step == fs::DurableStep::log_size && fault.error == Errno::efbig;
    };
    constexpr fixy::ByteCount kAllFrames{5 * kFrame};
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir, kAllFrames).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir, fixy::ByteCount{kAllFrames.raw() - 8}).is_err_and(is_above));

    Bytes const five = read_bytes(dir, "log");
    Bytes longer = fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<frame_at(5) + 9000>(),
                                         std::byte{0});
    std::size_t place = 0;
    for (std::byte const byte : five) {
        longer.set(place, byte);
        ++place;
    }
    put_bytes(dir, "log", longer.view());
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir, kAllFrames).is_ok_and([](PastDamage const& read) noexcept {
        return read.texts.view() == "aaa|bbb|ccc|ddd|eee|" && read.found.torn_bytes.raw() == 9000;
    }));
    longer.set(longer.size() - 1, std::byte{1});
    put_bytes(dir, "log", longer.view());
    CRUCIBLE_TEST_ASSERT(kCtx, read_past(dir, kAllFrames).is_err_and(is_above));
}

// A run of damaged frames of the largest size is longer than one window of the
// search.  The frame behind the run is found at each place of the case.
void check_searches_past_one_window() {
    fs::TemporaryDirectory const dir = make_owner();
    Bytes const large = fixy::mint_heap_array(
        kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<fs::kMaxFramePayload>(), std::byte{0x41});
    for (std::size_t const extra : fixy::FixedArray<std::size_t, 4>{1, 2, 100, fs::kMaxFramePayload}) {
        static_cast<void>(fs::unlink_at(kCtx, dir.ref(), "log").is_ok());
        CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"aaa"}).is_ok());
        CRUCIBLE_TEST_ASSERT(kCtx, append(dir, large.view()).is_ok() && append(dir, large.view()).is_ok());
        CRUCIBLE_TEST_ASSERT(
            kCtx, append(dir, large.view().window(0, extra).expect("the payload holds its first bytes")).is_ok());
        CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"end"}).is_ok());
        std::size_t const first = frame_at(1);
        std::size_t const second = first + fs::kMaxFrameBytes;
        std::size_t const third = second + fs::kMaxFrameBytes;
        damage_byte(dir, first + 4, std::byte{0x42});
        damage_byte(dir, second + 4, std::byte{0x42});
        damage_byte(dir, third + 4, std::byte{0x42});
        CRUCIBLE_TEST_ASSERT(
            kCtx, reads_past(dir, "aaa|end|", first, 2 * fs::kMaxFrameBytes + extra + fs::kFrameOverheadBytes));
    }
}

// The first damage of the log "log" under owner.
[[nodiscard]] fs::LogDamage damage_of(fs::TemporaryDirectory const& owner) {
    return read_past(owner)
        .expect("the test reads past the damage")
        .found.first_damage.expect("the log of the test holds a damage");
}

// The lock of the directory of owner.
[[nodiscard]] fs::DirectoryLock lock_of(fs::TemporaryDirectory const& owner) {
    return fs::mint_directory_lock(kCtx, owner.ref(), fs::LockReach::local_file_system)
        .expect("the directory of the test has no other owner");
}

[[nodiscard]] fixy::Result<fs::SetAsideLog, fs::LogAsideFault>
set_aside_with(fs::DirectoryLock const& lock, fs::TemporaryDirectory const& owner, fs::LogDamage damage) {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    return fs::set_log_aside_at(kCtx, kCtx.cap().alloc, lock, proc.ref(), owner.ref(), "log", damage);
}

[[nodiscard]] fixy::Result<fs::SetAsideLog, fs::LogAsideFault> set_aside(fs::TemporaryDirectory const& owner,
                                                                         fs::LogDamage damage) {
    return set_aside_with(lock_of(owner), owner, damage);
}

// True when the door refuses the log "log" under owner with damage for reason.
[[nodiscard]] bool is_refused(fs::TemporaryDirectory const& owner, fs::LogDamage damage, fs::LogAsideRefusal reason) {
    return set_aside(owner, damage).is_err_and([reason](fs::LogAsideFault const& fault) noexcept {
        return fault.reason == reason;
    });
}

// The names of a set-aside log whose damage is at the frame "bbb", at 0x23.
constexpr fixy::CText kFirstName{"log.damaged-0000000000000023-00"};
constexpr fixy::CText kSecondName{"log.damaged-0000000000000023-01"};

[[nodiscard]] bool has_entry(fs::TemporaryDirectory const& owner, fixy::CText name) {
    return fs::has_entry_at(kCtx, owner.ref(), name).value_or(false);
}

// True when the file name under owner holds bytes.
[[nodiscard]] bool holds_bytes(fs::TemporaryDirectory const& owner, fixy::CText name, Bytes const& bytes) {
    Bytes const held = read_bytes(owner, name);
    return fixy::equal(held.view(), bytes.view());
}

// The door keeps each byte of the damaged log under the second name, and the new
// log holds each whole frame, also one that an append put behind the damage.  The
// next append and read take the new log.
void check_sets_a_log_aside() {
    static_assert(frame_at(1) == 0x23);
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    fs::LogDamage const damage = damage_of(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"fff"}).is_ok());
    Bytes const damaged = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.name.c_text().view() == kFirstName.view() && aside.damaged_bytes.raw() == kFrame
            && aside.torn_bytes.raw() == 0 && aside.tail_bytes.raw() == 0;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, kFirstName, damaged) && "the door keeps each byte of the damaged log");
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|ddd|eee|fff|"));
    CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"ggg"}).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|ddd|eee|fff|ggg|"));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, kFirstName, damaged) && "an append does not reach the damaged log");

    make_five(dir);
    damage_byte(dir, 3, std::byte{'x'});
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|bbb|ccc|ddd|eee|"));
}

// The count of the bytes that the new log does not hold includes a last frame
// that rotted.  The read takes that frame for a torn one, because its length
// words are whole and it ends at the end of the file.
void check_counts_a_rotten_last_frame() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    damage_byte(dir, frame_at(4) + 4, std::byte{'x'});
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.damaged_bytes.raw() == kFrame && aside.torn_bytes.raw() == kFrame
            && aside.tail_bytes.raw() == kFrame;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|ddd|"));
}

// The bytes of the log "log" under owner with zeros behind them.
[[nodiscard]] Bytes with_zeros(fs::TemporaryDirectory const& owner) {
    Bytes const log = read_bytes(owner, "log");
    Bytes longer = fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<20000>(), std::byte{0});
    std::size_t place = 0;
    for (std::byte const byte : log) {
        longer.set(place, byte);
        ++place;
    }
    return longer;
}

// Zeros at the end of a damaged log are in none of the counts, behind a whole frame
// and behind a damage.  The door keeps them in the damaged log, and the new log holds
// each whole frame.
void check_counts_no_zeros_at_the_end() {
    fs::TemporaryDirectory const dir = make_owner();
    for (std::size_t const damaged : fixy::FixedArray<std::size_t, 2>{1, 4}) {
        make_five(dir);
        static_cast<void>(fs::unlink_at(kCtx, dir.ref(), kFirstName).is_ok());
        damage_byte(dir, frame_at(damaged) + 4, std::byte{'x'});
        Bytes const longer = with_zeros(dir);
        put_bytes(dir, "log", longer.view());
        fixy::TextView const texts =
            damaged == 1 ? fixy::TextView{"aaa|ccc|ddd|eee|"} : fixy::TextView{"aaa|bbb|ccc|ddd|"};
        CRUCIBLE_TEST_ASSERT(kCtx, reads_past(dir, texts, frame_at(damaged), kFrame));
        std::size_t const tail = damaged == 1 ? 0 : kFrame;
        CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok_and([tail](fs::SetAsideLog const& aside) {
            return aside.damaged_bytes.raw() == kFrame && aside.torn_bytes.raw() == 0 && aside.tail_bytes.raw() == tail
                && aside.zero_bytes.raw() == 20000 - frame_at(5);
        }));
        CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, texts) && read_bytes(dir, "log").size() == frame_at(4));
    }
}

// The checksum of the frame "494" at the first place ends with a zero byte.  With
// a damaged header, the new log is as long as the damaged one, so the door must count
// that zero to the frame.
void check_keeps_a_frame_that_ends_with_a_zero() {
    fs::TemporaryDirectory const dir = make_owner();
    CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"494"}).is_ok());
    Bytes const log = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kCtx,
                         log.view().window(log.size() - 1, 1).expect("the log holds a byte").contains(std::byte{0}));
    damage_byte(dir, 3, std::byte{'x'});
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.zero_bytes.raw() == 0;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", log));
}

// The bytes behind the last whole frame are the damage when it reaches the end of the
// log, and not the damage before that frame.
void check_counts_the_bytes_behind_the_last_frame() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    damage_byte(dir, frame_at(3) + 4, std::byte{'x'});
    damage_byte(dir, frame_at(4), std::byte{0x42});
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.damaged_bytes.raw() + aside.torn_bytes.raw() == 3 * kFrame && aside.tail_bytes.raw() == 2 * kFrame;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|"));
}

// A fault of the write, of the link, of the two syncs of the new log and of the
// exchange each refuse the call with the errno of the fault.  The damaged log
// stays at its name with each byte, no file stands at a second name, the fault says
// so, and the next call passes.
void check_refuses_before_the_exchange() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    auto const is_kept_with = [&dir, &damaged, damage](Errno error) {
        bool const is_told = set_aside(dir, damage).is_err_and([error](fs::LogAsideFault const& fault) noexcept {
            return fault.reason == fs::LogAsideRefusal::not_exchanged && fault.error == error
                && !fault.keeps_second_file;
        });
        return is_told && holds_bytes(dir, "log", damaged) && !has_entry(dir, kFirstName)
            && !has_entry(dir, kSecondName);
    };
    {
        fs::WriteFaultScope const fault =
            fs::WriteFaultScope::arm(kCtx, fixy::ByteCount{5}, fs::WriteFailure::no_space);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::enospc));
    }
    {
        fs::RenameFaultScope const fault = fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::device_error);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::eio));
    }
    {
        fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::eio));
    }
    {
        // The new log has its entry already, so the door removes it.
        fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx, fs::SyncCall::entry);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::eio));
    }
    {
        // The file system has no exchange, and no plain rename takes its place.
        fs::RenameFaultScope const fault =
            fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::not_supported, fs::RenameCall::exchange);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::einval));
    }
    {
        // An error of the device does not tell which file has which name.  The door
        // looks, and the log is still the file that it read.
        fs::RenameFaultScope const fault =
            fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::device_error, fs::RenameCall::exchange);
        CRUCIBLE_TEST_ASSERT(kCtx, is_kept_with(Errno::eio));
    }
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|ddd|eee|") && holds_bytes(dir, kFirstName, damaged));
}

// The status of the file name under owner.
[[nodiscard]] fs::FileStatus status_of(fs::TemporaryDirectory const& owner, fixy::CText name) {
    return fs::file_status_at(kCtx, owner.ref(), name).expect("the test reads the status of its file");
}

// A log of another user, whose owner the kernel does not let this process give, gets
// the refusal other_owner with the owner of the log.  An error of the device is no
// other user, so it gives not_exchanged.  In both cases the door makes no entry.
void check_refuses_another_owner() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    fs::FileStatus const status = status_of(dir, "log");
    auto const refusal_with = [&dir, damage](fs::RightsFailure failure) {
        fs::RightsFaultScope const fault = fs::RightsFaultScope::arm(kCtx, failure);
        return set_aside(dir, damage).err();
    };
    fixy::Option<fs::LogAsideFault> const failed = refusal_with(fs::RightsFailure::device_error);
    CRUCIBLE_TEST_ASSERT(kCtx, failed.is_some_and([](fs::LogAsideFault const& refusal) noexcept {
        return refusal.reason == fs::LogAsideRefusal::not_exchanged && refusal.error == Errno::eio
            && !refusal.keeps_second_file;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged) && !has_entry(dir, kFirstName));

    fixy::Option<fs::LogAsideFault> const refused = refusal_with(fs::RightsFailure::other_user);
    if (refused.is_none()) {
        // A process of root may give each owner, so the door passes.
        CRUCIBLE_TEST_ASSERT(kCtx, status_of(dir, "log").owner != status.owner);
        return;
    }
    CRUCIBLE_TEST_ASSERT(kCtx, refused.is_some_and([&status](fs::LogAsideFault const& refusal) noexcept {
        return refusal.reason == fs::LogAsideRefusal::other_owner && refusal.owner == status.owner
            && !refusal.keeps_second_file;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged) && !has_entry(dir, kFirstName));
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.lost_group.is_none();
    }));
}

// A process that may not give the group of the damaged log gives the new log no
// permission for its group, and the result names the lost group.
void check_names_a_lost_group() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    {
        using AppendMode = fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
        fs::FileStatus wanted = status_of(dir, "log");
        wanted.permissions = fs::FilePermissions{0664U};
        fs::FileOf<AppendMode> const log =
            fs::mint_file_at<AppendMode>(kCtx, dir.ref(), "log").expect("the test opens the log").consume();
        CRUCIBLE_TEST_ASSERT(kCtx, fs::set_file_rights(kCtx, log.ref(), wanted).is_ok());
    }
    fs::FileStatus const before = status_of(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    fs::RightsFaultScope const fault = fs::RightsFaultScope::arm(kCtx, fs::RightsFailure::other_group);
    fixy::Option<fs::GroupId> const lost = set_aside(dir, damage).expect("the door passes").lost_group;
    fs::FileStatus const after = status_of(dir, "log");
    // A process of root may give each group, and then none is lost.
    bool const is_lost = after.group == before.group;
    CRUCIBLE_TEST_ASSERT(kCtx, lost.is_some() == is_lost);
    CRUCIBLE_TEST_ASSERT(kCtx, after.permissions == fs::FilePermissions{is_lost ? 0604U : 0664U});
    CRUCIBLE_TEST_ASSERT(
        kCtx, !is_lost || lost.is_some_and([&before](fs::GroupId group) noexcept { return group == before.group; }));
}

// The last look at the log fails with an error of the device.  That is no change of the
// log, so the refusal is not_exchanged with the errno.  The door cannot tell if the log
// still holds each frame, so the new log stays, and the fault names it.
void check_tells_a_failed_look_from_a_change() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    fs::RenameFaultScope const fault =
        fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::device_error, fs::RenameCall::last_look);
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_err_and([](fs::LogAsideFault const& refusal) noexcept {
        return refusal.reason == fs::LogAsideRefusal::not_exchanged && refusal.error == Errno::eio
            && refusal.keeps_second_file;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged) && has_entry(dir, kFirstName));
}

// The door tries each of the 64 second names.  When a file stands at each of them, the
// refusal is names_taken.  When a person moves one of them away, the next call takes
// that name.
void check_refuses_when_each_name_is_taken() {
    constexpr std::uint8_t kNames = 64;
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    auto const name_of = [damage](std::uint8_t number) {
        return fs::log_aside_name("log", damage.offset, number).expect("the second name fits");
    };
    for (std::uint8_t number = 0; number < kNames; ++number) {
        fs::LogAsideName const name = name_of(number);
        put_bytes(dir, name.c_text(), damaged.view());
    }
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_err_and([](fs::LogAsideFault const& refusal) noexcept {
        return refusal.reason == fs::LogAsideRefusal::names_taken && refusal.error == Errno::eexist
            && !refusal.keeps_second_file;
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged));
    fs::LogAsideName const last = name_of(kNames - 1);
    CRUCIBLE_TEST_ASSERT(kCtx, fs::unlink_at(kCtx, dir.ref(), last.c_text()).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_ok_and([&last](fs::SetAsideLog const& aside) noexcept {
        return aside.name.c_text().view() == last.c_text().view();
    }));
}

// The lock of another directory, and a lock in a child after a fork, prove no owner of
// the log.  The door refuses each of them, and it touches nothing.
void check_refuses_another_lock() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::TemporaryDirectory const other_dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    auto const is_not_locked = [&dir, damage](fs::DirectoryLock const& lock) {
        return set_aside_with(lock, dir, damage).is_err_and([](fs::LogAsideFault const& fault) noexcept {
            return fault.reason == fs::LogAsideRefusal::not_locked && fault.error == Errno::estale
                && !fault.keeps_second_file;
        });
    };
    CRUCIBLE_TEST_ASSERT(kCtx, is_not_locked(lock_of(other_dir)));
    fs::DirectoryLock const lock = lock_of(dir);
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(::fixy::process::spawn_child(
                                  kCtx, [&is_not_locked, &lock] { CRUCIBLE_TEST_ASSERT(kCtx, is_not_locked(lock)); })
                                  .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kCtx, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged) && !has_entry(dir, kFirstName));
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside_with(lock, dir, damage).is_ok());
}

// A failed sync after the exchange is its own refusal: the new log is at the name
// of the log already, and the damaged log is at the second name of the fault.  Another
// file holds the first number, so the fault must hold the number of the door.
void check_names_a_failed_sync_after_the_exchange() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"fff"}).is_ok());
    Bytes const other = read_bytes(dir, "log");
    put_bytes(dir, kFirstName, other.view());
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx, fs::SyncCall::exchange);
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage).is_err_and([damage](fs::LogAsideFault const& refusal) noexcept {
        return refusal.reason == fs::LogAsideRefusal::exchange_not_synced && refusal.error == Errno::eio
            && refusal.keeps_second_file
            && fs::log_aside_name("log", damage.offset, refusal.name_number)
                   .is_ok_and([](fs::LogAsideName const& name) noexcept {
                       return name.c_text().view() == kSecondName.view();
                   });
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|ccc|ddd|eee|") && holds_bytes(dir, kSecondName, damaged)
                                   && holds_bytes(dir, kFirstName, other));
}

// A log that only its owner reads gives a new log that only its owner reads.
void check_keeps_the_rights_of_the_log() {
    using AppendMode = fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
    for (fs::FileMode const mode : fixy::FixedArray<fs::FileMode, 2>{fs::FileMode::owner_read_write,
                                                                     fs::FileMode::owner_read_write_others_read}) {
        fs::TemporaryDirectory const dir = make_owner();
        CRUCIBLE_TEST_ASSERT(kCtx, fs::mint_framed_log_at(kCtx, dir.ref(), "log", mode)
                                       .map([](fs::FramedLog log) noexcept {
                                           fs::close_framed_log(kCtx, std::move(log));
                                           return fixy::Unit{};
                                       })
                                       .is_ok());
        CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"aaa"}).is_ok());
        {
            // Bytes that no append leaves, in the same file, so its rights stay.
            Bytes const rot =
                fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<40>(), std::byte{0x5A});
            fs::FileOf<AppendMode> const log =
                fs::mint_file_at<AppendMode>(kCtx, dir.ref(), "log").expect("the test opens the log").consume();
            CRUCIBLE_TEST_ASSERT(kCtx, fs::write_full(kCtx, log.ref(), rot.view()).is_ok());
        }
        fs::FileStatus const before = status_of(dir, "log");
        CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok());
        fs::FileStatus const after = status_of(dir, "log");
        CRUCIBLE_TEST_ASSERT(kCtx, after.identity != before.identity && after.permissions == before.permissions
                                       && after.owner == before.owner && after.group == before.group);
    }
}

// A second name that another file holds stays with that file, and the door takes
// the next name.
void check_keeps_the_file_of_a_taken_name() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    Bytes const other = read_bytes(dir, "log");
    put_bytes(dir, kFirstName, other.view());
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kCtx, set_aside(dir, damage_of(dir)).is_ok_and([](fs::SetAsideLog const& aside) noexcept {
        return aside.name.c_text().view() == kSecondName.view();
    }));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, kFirstName, other) && holds_bytes(dir, kSecondName, damaged));
}

// A log with its first damage at another offset, a log with no damage, a file of
// another kind, and the log of another directory with a damage at the same offset
// refuse the call, and the door touches nothing.
void check_refuses_another_log() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    Bytes const damaged = read_bytes(dir, "log");
    fs::LogDamage const damage = damage_of(dir);
    fs::LogDamage const elsewhere{.log = damage.log, .offset = fs::FileOffset{std::int64_t{frame_at(2)}}};
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(dir, elsewhere, fs::LogAsideRefusal::changed));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", damaged) && !has_entry(dir, kFirstName));

    fs::TemporaryDirectory const other_dir = make_owner();
    put_bytes(other_dir, "log", damaged.view());
    CRUCIBLE_TEST_ASSERT(kCtx, damage_of(other_dir).offset == damage.offset);
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(other_dir, damage, fs::LogAsideRefusal::changed));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(other_dir, "log", damaged) && !has_entry(other_dir, kFirstName));

    // The mark of the file that stands at the name, with the old offset.
    auto const mark_now = [&dir]() { return fs::log_mark_of(status_of(dir, "log").identity); };
    make_five(dir);
    CRUCIBLE_TEST_ASSERT(
        kCtx, is_refused(dir, fs::LogDamage{.log = mark_now(), .offset = damage.offset}, fs::LogAsideRefusal::changed));
    CRUCIBLE_TEST_ASSERT(kCtx, reads_whole(dir, "aaa|bbb|ccc|ddd|eee|") && !has_entry(dir, kFirstName));

    Bytes const other =
        fixy::mint_heap_array(kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<200>(), std::byte{'x'});
    put_bytes(dir, "log", other.view());
    CRUCIBLE_TEST_ASSERT(
        kCtx, is_refused(dir, fs::LogDamage{.log = mark_now(), .offset = damage.offset}, fs::LogAsideRefusal::changed));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir, "log", other) && !has_entry(dir, kFirstName));
}

// Two files have two marks when their inode numbers are below 2^32, also when
// the inode number of one is the number of the device of the other.
void check_marks_each_file() {
    using ::foundation::os::InodeNumber;
    fs::FileIdentity const first{.device = 1, .inode = InodeNumber{std::uint64_t{2}}};
    fs::FileIdentity const swapped{.device = 2, .inode = InodeNumber{std::uint64_t{1}}};
    fs::FileIdentity const same_inode{.device = 2, .inode = InodeNumber{std::uint64_t{2}}};
    CRUCIBLE_TEST_ASSERT(kCtx, fs::log_mark_of(first) != fs::log_mark_of(swapped)
                                   && fs::log_mark_of(first) != fs::log_mark_of(same_inode)
                                   && fs::log_mark_of(swapped) != fs::log_mark_of(same_inode));
}

// A log that a failed sync of this process poisoned refuses the call: a read of
// it can give a frame that is not on the disk.
void check_refuses_a_poisoned_log() {
    fs::TemporaryDirectory const dir = make_owner();
    make_five(dir);
    damage_byte(dir, frame_at(1) + 4, std::byte{'x'});
    {
        fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx);
        CRUCIBLE_TEST_ASSERT(kCtx, append(dir, fixy::TextView{"fff"}).is_err());
    }
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(dir, damage_of(dir), fs::LogAsideRefusal::poisoned));
}

}  // namespace

int main() {
    check_reads_behind_each_damage();
    check_reads_behind_a_damaged_header();
    check_refuses_another_version();
    check_bounds_the_read();
    check_searches_past_one_window();
    check_sets_a_log_aside();
    check_counts_a_rotten_last_frame();
    check_counts_the_bytes_behind_the_last_frame();
    check_counts_no_zeros_at_the_end();
    check_keeps_a_frame_that_ends_with_a_zero();
    check_refuses_another_owner();
    check_names_a_lost_group();
    check_tells_a_failed_look_from_a_change();
    check_refuses_when_each_name_is_taken();
    check_refuses_before_the_exchange();
    check_refuses_another_lock();
    check_names_a_failed_sync_after_the_exchange();
    check_keeps_the_rights_of_the_log();
    check_keeps_the_file_of_a_taken_name();
    check_marks_each_file();
    check_refuses_another_log();
    check_refuses_a_poisoned_log();
    fixy::report(fixy::Sink::Out, "test_os_log_aside: passed\n");
    return 0;
}
