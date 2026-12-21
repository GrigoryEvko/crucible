// The framed log of fixy/os/Fs.h (the framed log): a durable log whose
// records are frames with a length on each side and a checksum.
//
// The cases append and read frames, and recover each form of a torn tail: a
// frame that the file ends in, a torn length word, zeros from a frame
// boundary and zeros from the inside of a frame.  A damaged frame with data
// after it refuses the mint and the read and keeps each byte.  A payload of
// no byte or of more than the limit gives frame_size with no write.  A file
// that a second writer grew refuses the append.  A file of another form gives
// format, and a torn header is cut.  A writer that ends
// in the middle of a frame leaves a tail that the next mint cuts.  The
// checksum of one frame is pinned, so each host and each ISA level gives its
// bits.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
using ::foundation::os::Errno;

using ReadFile = fs::FileOf<fs::read_only>;
using AppendMode = ::fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
using AppendFile = fs::FileOf<AppendMode>;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The bytes of one file of the test, and of one payload.
using Contents = ::fixy::FixedList<std::byte, 512>;

// The offset after the header, and the bytes of a frame other than its
// payload.
constexpr std::int64_t kHeaderEnd = 16;
constexpr std::int64_t kOverhead = 16;

// The payloads of the cases.
constexpr ::fixy::TextView kOne{"one"};
constexpr ::fixy::TextView kTwo{"two"};
constexpr ::fixy::TextView kThree{"three"};
constexpr ::fixy::TextView kFour{"four"};
constexpr ::fixy::TextView kLongTwo{"the second payload"};
constexpr ::fixy::TextView kVictim{"the record of the writer that ends"};
constexpr ::fixy::TextView kAfter{"after"};
constexpr ::fixy::TextView kPin{"pin"};

// The checksum of the frame of "pin" at the offset of the header.  A plain
// BLAKE3 in its keyed mode over the u64 16, the u32 3 and "pin", under the key
// "fixy::fs framed log checksum v01", gives the same word.
constexpr std::uint64_t kPinnedChecksum = 15092277663773806165ULL;

// The text of the end of a writer that ends in the middle of a frame.
constexpr ::fixy::TextView kEndText{"the writer ends in the middle of a frame"};

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

[[nodiscard]] Contents bytes_of(::fixy::TextView text) {
    Contents bytes{};
    for (char const character : text) {
        static_cast<void>(bytes.append(::fixy::bit_cast<std::byte>(character)).expect("a payload fits its list"));
    }
    return bytes;
}

// The size in bytes of a frame of the payload text.
[[nodiscard]] std::int64_t frame_bytes(::fixy::TextView text) {
    return ::fixy::saturating_narrow<std::int64_t>(text.size()) + kOverhead;
}

// The log after an append of each payload of texts, in order.
[[nodiscard]] fixy::Result<fs::FramedLog, fs::DurableFault> append_each(fs::FramedLog&& log) {
    fs::FramedLog held{std::move(log)};
    return held;
}

template <class... Rest>
[[nodiscard]] fixy::Result<fs::FramedLog, fs::DurableFault> append_each(fs::FramedLog&& log, ::fixy::TextView first,
                                                                        Rest... rest) {
    return fs::append_frame(kCtx, std::move(log), first).and_then([rest...](fs::FramedLog next) noexcept {
        return append_each(std::move(next), rest...);
    });
}

// Appends each payload of texts to the framed log name under owner, in one
// log from its mint to its close.
template <class... Texts>
[[nodiscard]] fixy::Result<fixy::Unit, fs::DurableFault> append_texts(fs::TemporaryDirectory const& owner,
                                                                      fixy::CText name, Texts... texts) {
    return fs::mint_framed_log_at(kCtx, owner.ref(), name)
        .and_then([texts...](fs::FramedLog log) noexcept { return append_each(std::move(log), texts...); })
        .map([](fs::FramedLog open) noexcept {
            fs::close_framed_log(kCtx, std::move(open));
            return fixy::Unit{};
        });
}

// The payloads of the framed log name under owner, each followed by '|', or
// the fault of the read.
[[nodiscard]] fixy::Result<fixy::FixedText<512>, fs::DurableFault> read_texts(fs::TemporaryDirectory const& owner,
                                                                              fixy::CText name) {
    fixy::FixedText<512> joined{};
    return fs::read_frames_at(kCtx, owner.ref(), name,
                              [&joined](fixy::View<std::byte const> payload) noexcept {
                                  for (std::byte const byte : payload) {
                                      joined.append(::fixy::bit_cast<char>(byte)).expect("the texts fit");
                                  }
                                  joined.append('|').expect("the texts fit");
                                  return ::foundation::os::Visit::proceed;
                              })
        .map([&joined](fs::FileOffset) noexcept { return joined; });
}

// True when the framed log name under owner holds the payloads of expected,
// each followed by '|'.
[[nodiscard]] bool holds_texts(fs::TemporaryDirectory const& owner, fixy::CText name, ::fixy::TextView expected) {
    return read_texts(owner, name).is_ok_and([expected](fixy::FixedText<512> const& joined) noexcept {
        return joined.view() == expected;
    });
}

// The bytes of the file name under owner.
[[nodiscard]] Contents file_bytes(fs::TemporaryDirectory const& owner, fixy::CText name) {
    return fs::mint_file_at<fs::read_only>(kCtx, owner.ref(), name)
        .match(
            [](fixy::Linear<ReadFile> opened) -> Contents {
                ReadFile const file = std::move(opened).consume();
                auto const [count, buffer] = fixy::build_fixed_array<std::byte, 512>(
                    [&file](auto run) noexcept { return fs::read_full(kCtx, file.ref(), std::move(run)).value_or(0); });
                Contents read{};
                for (std::byte const byte : buffer.view().window(0, count).expect("the read fills its buffer")) {
                    static_cast<void>(read.append(byte).expect("the read fits its list"));
                }
                return read;
            },
            [](Errno) -> Contents { return Contents{}; });
}

// The size in bytes of the file name under owner.
[[nodiscard]] std::int64_t file_size_of(fs::TemporaryDirectory const& owner, fixy::CText name) {
    return ::fixy::saturating_narrow<std::int64_t>(file_bytes(owner, name).size());
}

// Sets the size of the file name under owner to size bytes: a cut, or zero
// bytes at the end.
void set_size(fs::TemporaryDirectory const& owner, fixy::CText name, std::int64_t size) {
    AppendFile const file =
        fs::mint_file_at<AppendMode>(kCtx, owner.ref(), name).expect("the test opens its file").consume();
    CRUCIBLE_TEST_ASSERT(kCtx, fs::set_file_size(kCtx, file.ref(), fs::FileOffset{size}).is_ok());
}

// Puts bytes in place of the file name under owner.
void put_bytes(fs::TemporaryDirectory const& owner, fixy::CText name, fixy::View<std::byte const> bytes) {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(
        kCtx, fs::replace_file_at<fs::atomicity::Rename>(kCtx, proc.ref(), owner.ref(), name, bytes).is_ok());
}

// True when the mint of the framed log name under owner gives a fault of step.
[[nodiscard]] bool is_refused_at_open(fs::TemporaryDirectory const& owner, fixy::CText name, fs::DurableStep step) {
    return fs::mint_framed_log_at(kCtx, owner.ref(), name)
        .match(
            [](fs::FramedLog log) {
                fs::close_framed_log(kCtx, std::move(log));
                return false;
            },
            [step](fs::DurableFault fault) { return fault.step == step; });
}

// Frames go in and come back in order, and a mint after a close appends after
// the last frame.
[[nodiscard]] int check_appends_and_reads() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne, kTwo, kThree).is_err()) return 11;
    if (!holds_texts(dir, "log", "one|two|three|")) return 12;
    if (append_texts(dir, "log", kFour).is_err()) return 13;
    if (!holds_texts(dir, "log", "one|two|three|four|")) return 14;
    return 0;
}

// A frame that the file ends in is a torn tail.  A read skips it with no cut,
// and the mint cuts it, so the next frame follows the last whole frame.
[[nodiscard]] int check_cuts_a_torn_frame() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne, kTwo).is_err()) return 21;
    set_size(dir, "log", file_size_of(dir, "log") - 5);
    if (!holds_texts(dir, "log", "one|")) return 22;
    if (append_texts(dir, "log", kThree).is_err()) return 23;
    if (!holds_texts(dir, "log", "one|three|")) return 24;
    if (file_size_of(dir, "log") != kHeaderEnd + frame_bytes("one") + frame_bytes("three")) return 25;
    return 0;
}

// A torn length word is a torn tail too.
[[nodiscard]] int check_cuts_a_torn_length() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne, kTwo).is_err()) return 31;
    set_size(dir, "log", kHeaderEnd + frame_bytes("one") + 2);
    if (append_texts(dir, "log", kThree).is_err()) return 32;
    if (!holds_texts(dir, "log", "one|three|")) return 33;
    return 0;
}

// Zeros from a frame boundary to the end of the file are a torn tail.
[[nodiscard]] int check_cuts_zeros_from_a_boundary() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne).is_err()) return 41;
    set_size(dir, "log", file_size_of(dir, "log") + 64);
    if (!holds_texts(dir, "log", "one|")) return 42;
    if (append_texts(dir, "log", kTwo).is_err()) return 43;
    if (!holds_texts(dir, "log", "one|two|")) return 44;
    return 0;
}

// Zeros from the end of the length word of a frame past the end of the frame
// are a torn tail.  A frame whose payload starts before such zeros is damage
// with data after it.
[[nodiscard]] int check_cuts_zeros_from_inside_a_frame() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne, kLongTwo).is_err()) return 51;
    std::int64_t const second_at = kHeaderEnd + frame_bytes("one");
    set_size(dir, "log", second_at + 4);
    set_size(dir, "log", second_at + frame_bytes(kLongTwo) + 40);
    if (!holds_texts(dir, "log", "one|")) return 52;
    if (append_texts(dir, "log", kThree).is_err()) return 53;
    if (!holds_texts(dir, "log", "one|three|")) return 54;
    if (append_texts(dir, "damaged", kOne, kLongTwo).is_err()) return 55;
    set_size(dir, "damaged", second_at + 4 + 5);
    set_size(dir, "damaged", second_at + frame_bytes(kLongTwo) + 40);
    if (!is_refused_at_open(dir, "damaged", fs::DurableStep::corrupt)) return 56;
    return 0;
}

// A damaged frame with data after it refuses the read, and the mint that reads
// it, with the step corrupt and the offset of the frame.  No byte of the file
// changes.
[[nodiscard]] int check_refuses_damage_in_the_middle() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne, kTwo, kThree).is_err()) return 61;
    Contents const whole = file_bytes(dir, "log");
    std::int64_t const damaged_at = kHeaderEnd + frame_bytes("one");
    std::size_t const flipped = ::fixy::saturating_narrow<std::size_t>(damaged_at) + 4;
    Contents bytes{};
    std::size_t index = 0;
    for (std::byte const byte : whole) {
        // The flipped byte is the first character of "two", so 'T' differs.
        std::byte const kept = index == flipped ? std::byte{'T'} : byte;
        static_cast<void>(bytes.append(kept).expect("the copy fits its list"));
        ++index;
    }
    put_bytes(dir, "log", bytes.view());
    // The last frame is whole, so the mint reads no other frame, and the read
    // of the load finds the damage.
    bool const is_read_refused =
        read_texts(dir, "log").is_err_and([damaged_at](fs::DurableFault const& fault) noexcept {
            return fault.step == fs::DurableStep::corrupt && fault.offset == fs::FileOffset{damaged_at};
        });
    if (!is_read_refused) return 62;
    // A torn tail after the damage makes the mint read each frame, and the mint
    // refuses the damage and cuts no byte.
    set_size(dir, "log", file_size_of(dir, "log") - 3);
    Contents const torn = file_bytes(dir, "log");
    bool const is_refused =
        fs::mint_framed_log_at(kCtx, dir.ref(), "log")
            .match(
                [](fs::FramedLog log) {
                    fs::close_framed_log(kCtx, std::move(log));
                    return false;
                },
                [damaged_at](fs::DurableFault fault) {
                    return fault.step == fs::DurableStep::corrupt && fault.offset == fs::FileOffset{damaged_at};
                });
    if (!is_refused) return 63;
    Contents const after = file_bytes(dir, "log");
    if (after.size() != torn.size() || !fixy::equal(after.view(), torn.view())) return 64;
    return 0;
}

// A payload of no byte or of more than the limit gives frame_size with no
// write.
[[nodiscard]] int check_refuses_a_payload_out_of_size() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne).is_err()) return 71;
    std::int64_t const size = file_size_of(dir, "log");
    fixy::HeapArray<std::byte> const large = fixy::mint_heap_array(
        kCtx.cap().alloc, fixy::HeapCount<std::byte>::constant<fs::kMaxFramePayload + 1>(), std::byte{0x41});
    bool const is_large_refused =
        fs::mint_framed_log_at(kCtx, dir.ref(), "log")
            .and_then(
                [&large](fs::FramedLog log) noexcept { return fs::append_frame(kCtx, std::move(log), large.view()); })
            .match(
                [](fs::FramedLog log) {
                    fs::close_framed_log(kCtx, std::move(log));
                    return false;
                },
                [](fs::DurableFault fault) {
                    return fault.step == fs::DurableStep::frame_size && fault.error == Errno::efbig;
                });
    if (!is_large_refused) return 72;
    bool const is_empty_refused =
        fs::mint_framed_log_at(kCtx, dir.ref(), "log")
            .and_then([](fs::FramedLog log) noexcept {
                return fs::append_frame(kCtx, std::move(log), fixy::View<std::byte const>{});
            })
            .match(
                [](fs::FramedLog log) {
                    fs::close_framed_log(kCtx, std::move(log));
                    return false;
                },
                [](fs::DurableFault fault) {
                    return fault.step == fs::DurableStep::frame_size && fault.error == Errno::einval;
                });
    if (!is_empty_refused) return 73;
    if (file_size_of(dir, "log") != size) return 74;
    if (!holds_texts(dir, "log", "one|")) return 75;
    return 0;
}

// A second writer that grows the file of an open log moves the next frame
// from the offset of its checksum.  The append refuses the file with the step
// corrupt, and writes nothing.
[[nodiscard]] int check_refuses_a_second_writer() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kOne).is_err()) return 111;
    std::int64_t size = 0;
    bool const is_refused =
        fs::mint_framed_log_at(kCtx, dir.ref(), "log")
            .and_then([&dir, &size](fs::FramedLog open) noexcept {
                AppendFile const other = fs::mint_file_at<AppendMode>(kCtx, dir.ref(), "log")
                                             .expect("the second writer opens the log")
                                             .consume();
                CRUCIBLE_TEST_ASSERT(kCtx, fs::write_full(kCtx, other.ref(), ::fixy::TextView{"xyz"}).is_ok());
                size = file_size_of(dir, "log");
                return fs::append_frame(kCtx, std::move(open), kTwo);
            })
            .match(
                [](fs::FramedLog open) {
                    fs::close_framed_log(kCtx, std::move(open));
                    return false;
                },
                [](fs::DurableFault fault) {
                    return fault.step == fs::DurableStep::corrupt && fault.error == Errno::ebadmsg;
                });
    if (!is_refused) return 112;
    if (size == 0 || file_size_of(dir, "log") != size) return 113;
    return 0;
}

// A file of another form gives format and keeps its bytes.  A file that holds
// only a prefix of the header is torn, and the mint cuts it and writes the
// header.
[[nodiscard]] int check_reads_the_header() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const text = bytes_of("a line of a text log\n");
    put_bytes(dir, "text", text.view());
    if (!is_refused_at_open(dir, "text", fs::DurableStep::format)) return 81;
    Contents const after = file_bytes(dir, "text");
    if (after.size() != text.size() || !fixy::equal(after.view(), text.view())) return 82;
    Contents const prefix = bytes_of("FIXY");
    put_bytes(dir, "torn", prefix.view());
    if (append_texts(dir, "torn", kOne).is_err()) return 83;
    if (!holds_texts(dir, "torn", "one|")) return 84;
    return 0;
}

// A writer that ends in the middle of a frame leaves a torn tail.  The child
// writes the first half of a frame with the plain file door and ends.  The
// read skips the half frame, and the next mint cuts it.
[[nodiscard]] int check_recovers_a_writer_that_ends() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "source", kVictim).is_err()) return 91;
    Contents const source = file_bytes(dir, "source");
    // The frame of the source is at the offset of the header, so it is in its
    // place only in a log that holds the header alone.
    bool const is_made = fs::mint_framed_log_at(kCtx, dir.ref(), "empty")
                             .match(
                                 [](fs::FramedLog log) {
                                     fs::close_framed_log(kCtx, std::move(log));
                                     return true;
                                 },
                                 [](fs::DurableFault) { return false; });
    if (!is_made) return 93;
    std::size_t const start = ::fixy::saturating_narrow<std::size_t>(kHeaderEnd);
    std::size_t const half = (source.size() - start) / 2;
    fixy::check::expect_dies(
        kCtx,
        [&dir, &source, start, half] noexcept {
            AppendFile const file =
                fs::mint_file_at<AppendMode>(kCtx, dir.ref(), "empty").expect("the writer opens its log").consume();
            static_cast<void>(
                fs::write_full(kCtx, file.ref(), source.view().window(start, half).expect("the frame holds its half"))
                    .is_ok());
            fixy::fatal("the writer ends in the middle of a frame");
        },
        kEndText);
    if (!holds_texts(dir, "empty", "")) return 94;
    if (append_texts(dir, "empty", kAfter).is_err()) return 95;
    if (!holds_texts(dir, "empty", "after|")) return 96;
    return 0;
}

// The checksum of the frame of "pin" at the offset of the header has fixed
// bits on each host and each ISA level.
[[nodiscard]] int check_pins_the_checksum() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_texts(dir, "log", kPin).is_err()) return 101;
    Contents const bytes = file_bytes(dir, "log");
    std::size_t const sum_at = ::fixy::saturating_narrow<std::size_t>(kHeaderEnd) + 4 + 3 + 4;
    std::uint64_t sum = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        std::byte const byte = *bytes.view().get(sum_at + index).expect("the frame holds its checksum");
        sum |= std::uint64_t{::fixy::bit_cast<std::uint8_t>(byte)} << (8U * index);
    }
    if (sum != kPinnedChecksum) return 102;
    return 0;
}

}  // namespace

int main() {
    int failed = check_appends_and_reads();
    if (failed == 0) failed = check_cuts_a_torn_frame();
    if (failed == 0) failed = check_cuts_a_torn_length();
    if (failed == 0) failed = check_cuts_zeros_from_a_boundary();
    if (failed == 0) failed = check_cuts_zeros_from_inside_a_frame();
    if (failed == 0) failed = check_refuses_damage_in_the_middle();
    if (failed == 0) failed = check_refuses_a_payload_out_of_size();
    if (failed == 0) failed = check_refuses_a_second_writer();
    if (failed == 0) failed = check_reads_the_header();
    if (failed == 0) failed = check_recovers_a_writer_that_ends();
    if (failed == 0) failed = check_pins_the_checksum();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_framed_log: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_framed_log: passed\n");
    return 0;
}
