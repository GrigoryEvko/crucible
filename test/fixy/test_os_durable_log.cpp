// The durable log of fixy/os/Fs.h (the durable log): a file that grows only
// by whole records, each on the disk when its append gives the log back.
//
// The cases append records, cut a torn record, cut the file after a failed
// write with no poison, and poison a file after a failed sync.  The poison
// refuses the mint at the same name, the mint through a second handle of the
// directory, and the check of a reader.  A second file of the same directory
// stays free of the poison.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
using ::foundation::os::Errno;

using ReadFile = fs::FileOf<fs::read_only>;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The bytes of one file of the test.
using Contents = ::fixy::FixedList<std::byte, 128>;

constexpr ::fixy::TextView kFirst{"the first record\n"};
constexpr ::fixy::TextView kSecond{"the second record\n"};
constexpr ::fixy::TextView kTorn{"a torn rec"};

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

// The bytes of the file name under the directory of owner, or no value when
// it does not open.
[[nodiscard]] fixy::Option<Contents> read_entry(fs::TemporaryDirectory const& owner, fixy::CText name) {
    return fs::mint_file_at<fs::read_only>(kCtx, owner.ref(), name)
        .match(
            [](fixy::Linear<ReadFile> opened) -> fixy::Option<Contents> {
                ReadFile const file = std::move(opened).consume();
                auto const [count, buffer] = fixy::build_fixed_array<std::byte, 128>(
                    [&file](auto run) noexcept { return fs::read_full(kCtx, file.ref(), std::move(run)).value_or(0); });
                fixy::FixedArray<std::byte, 128> const& filled = buffer;
                Contents read{};
                for (std::byte const byte : filled.view().window(0, count).expect("the read fills its buffer")) {
                    static_cast<void>(read.append(byte).expect("the read fits its list"));
                }
                return fixy::some(read);
            },
            [](Errno) -> fixy::Option<Contents> { return fixy::none; });
}

// True when the file name under the directory of owner holds the characters
// of text.
[[nodiscard]] bool holds_text(fs::TemporaryDirectory const& owner, fixy::CText name, fixy::TextView text) {
    return read_entry(owner, name).is_some_and([text](Contents const& read) {
        if (read.size() != text.size()) return false;
        std::size_t at = 0;
        for (char const character : text) {
            if (*read.view().get(at).expect("the read holds each byte") != fixy::bit_cast<std::byte>(character)) {
                return false;
            }
            ++at;
        }
        return true;
    });
}

// Appends each text to the log name under the directory of owner, each in a
// new log of its own, as the store appends.
[[nodiscard]] fixy::Result<fixy::Unit, fs::DurableFault> append_text(fs::TemporaryDirectory const& owner,
                                                                     fixy::CText name, fixy::TextView text) {
    return fs::mint_durable_log_at(kCtx, owner.ref(), name)
        .and_then([text](fs::DurableLog log) noexcept { return fs::append(kCtx, std::move(log), text); })
        .map([](fs::DurableLog log) noexcept {
            fs::close_log(kCtx, std::move(log));
            return fixy::Unit{};
        });
}

// True when result is a fault of step.
[[nodiscard]] bool is_fault_of(fixy::Result<fixy::Unit, fs::DurableFault> const& result, fs::DurableStep step) {
    return result.is_err_and([step](fs::DurableFault const& fault) { return fault.step == step; });
}

// Two appends make the file with the two records, and the size of the log is
// the size of the two.
[[nodiscard]] int check_appends_grow_the_file() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_text(dir, "log", kFirst).is_err()) return 11;
    if (append_text(dir, "log", kSecond).is_err()) return 12;
    bool const is_sized = fs::mint_durable_log_at(kCtx, dir.ref(), "log")
                              .match(
                                  [](fs::DurableLog log) {
                                      std::int64_t const size =
                                          fs::log_size(kCtx, log).value_or(fs::FileOffset{0}).raw();
                                      fs::close_log(kCtx, std::move(log));
                                      return size == static_cast<std::int64_t>(kFirst.size() + kSecond.size());
                                  },
                                  [](fs::DurableFault) { return false; });
    if (!is_sized) return 13;
    return 0;
}

// cut_log cuts a torn record, and the next append goes after the whole
// records.
[[nodiscard]] int check_cut_removes_a_torn_record() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_text(dir, "log", kFirst).is_err()) return 21;
    if (append_text(dir, "log", kTorn).is_err()) return 22;
    fixy::Result<fixy::Unit, fs::DurableFault> const cut =
        fs::mint_durable_log_at(kCtx, dir.ref(), "log")
            .and_then([](fs::DurableLog log) noexcept {
                return fs::cut_log(kCtx, std::move(log), fs::FileOffset{static_cast<std::int64_t>(kFirst.size())});
            })
            .and_then([](fs::DurableLog log) noexcept { return fs::append(kCtx, std::move(log), kSecond); })
            .map([](fs::DurableLog log) noexcept {
                fs::close_log(kCtx, std::move(log));
                return fixy::Unit{};
            });
    if (cut.is_err()) return 23;
    Contents expected{};
    auto const append_text_of = [&expected](fixy::TextView text) {
        for (char const character : text) {
            static_cast<void>(expected.append(fixy::bit_cast<std::byte>(character)).expect("the records fit"));
        }
    };
    append_text_of(kFirst);
    append_text_of(kSecond);
    if (!read_entry(dir, "log").is_some_and([&expected](Contents const& read) {
            return read.size() == expected.size() && fixy::equal(read.view(), expected.view());
        })) {
        return 24;
    }
    return 0;
}

// A write that fails after a part of the record cuts the file back to the
// whole records.  The sync of the cut succeeds, so the file is not poisoned,
// and the next append writes its record.
[[nodiscard]] int check_failed_write_cuts_and_does_not_poison() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_text(dir, "log", kFirst).is_err()) return 31;
    {
        fs::WriteFaultScope const fault =
            fs::WriteFaultScope::arm(kCtx, ::foundation::core::ByteCount{5}, fs::WriteFailure::no_space);
        fixy::Result<fixy::Unit, fs::DurableFault> const appended = append_text(dir, "log", kSecond);
        if (!appended.is_err_and([](fs::DurableFault const& ended) {
                return ended.step == fs::DurableStep::write && ended.error == Errno::enospc;
            })) {
            return 32;
        }
    }
    if (!holds_text(dir, "log", kFirst)) return 33;
    if (append_text(dir, "log", kFirst).is_err()) return 34;
    return 0;
}

// A failed sync poisons the file for the process.  The mint at the same name,
// the mint through a second handle of the directory and the check of a
// reader each give the step poisoned.  A second file of the directory takes
// appends.
[[nodiscard]] int check_failed_sync_poisons_the_file() {
    fs::TemporaryDirectory const dir = make_owner();
    if (append_text(dir, "log", kFirst).is_err()) return 41;
    {
        fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx);
        fixy::Result<fixy::Unit, fs::DurableFault> const appended = append_text(dir, "log", kSecond);
        if (!appended.is_err_and([](fs::DurableFault const& ended) {
                return ended.step == fs::DurableStep::sync && ended.error == Errno::eio;
            })) {
            return 42;
        }
    }
    if (!is_fault_of(append_text(dir, "log", kSecond), fs::DurableStep::poisoned)) return 43;
    bool const is_refused_by_second_handle =
        fs::open_directory_at(kCtx, dir.ref(), ".")
            .match(
                [](fs::DirectoryHandle second) {
                    return fs::mint_durable_log_at(kCtx, second.ref(), "log")
                        .match(
                            [](fs::DurableLog log) {
                                fs::close_log(kCtx, std::move(log));
                                return false;
                            },
                            [](fs::DurableFault fault) { return fault.step == fs::DurableStep::poisoned; });
                },
                [](Errno) { return false; });
    if (!is_refused_by_second_handle) return 44;
    if (!is_fault_of(fs::check_durable_log_at(kCtx, dir.ref(), "log"), fs::DurableStep::poisoned)) return 45;
    if (append_text(dir, "other", kFirst).is_err()) return 46;
    if (fs::check_durable_log_at(kCtx, dir.ref(), "other").is_err()) return 47;
    return 0;
}

}  // namespace

int main() {
    int failed = check_appends_grow_the_file();
    if (failed == 0) failed = check_cut_removes_a_torn_record();
    if (failed == 0) failed = check_failed_write_cuts_and_does_not_poison();
    if (failed == 0) failed = check_failed_sync_poisons_the_file();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_durable_log: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_durable_log: passed\n");
    return 0;
}
