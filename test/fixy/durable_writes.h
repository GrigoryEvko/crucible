#pragma once

// The writes of the tests of the durable file (fixy/os/Fs.h): a scratch directory, the
// texts of two files, one whole write with each commit, and what the directory holds
// after it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

#include <cstddef>
#include <utility>

namespace durable_writes {

namespace fs = ::fixy::fs;
namespace state = ::fixy::fs::durable_state;
using ::foundation::os::Errno;

using ReadFile = fs::FileOf<fs::read_only>;

// The two commits of a durable file.
using Rename = fs::atomicity::Rename;
using Keep = fs::atomicity::RenameAt2NoReplace;

// The context of each door of the test.
inline constexpr ::fixy::TestRunnerCtx kCtx{::foundation::effects::testing::test()};

// The bytes of one file of the test.
using Contents = ::fixy::FixedList<std::byte, 128>;

inline constexpr ::fixy::TextView kOldText{"the whole old file\n"};
inline constexpr ::fixy::TextView kNewText{"the whole new file, which is longer than the old one\n"};

[[nodiscard]] inline fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

[[nodiscard]] inline Contents contents_of(::fixy::TextView text) {
    Contents bytes{};
    for (char const character : text) {
        static_cast<void>(
            bytes.append(::fixy::bit_cast<std::byte>(character)).expect("the text of a case fits its list"));
    }
    return bytes;
}

// The bytes of the file name under dir, or no value when it does not open.
template <::fixy::os::RightSet Rights>
[[nodiscard]] ::fixy::Option<Contents> read_entry(fs::DirectoryRef<Rights> dir, ::fixy::CText name) {
    return fs::mint_file_at<fs::read_only>(kCtx, dir, name)
        .match(
            [](::fixy::Linear<ReadFile> opened) -> ::fixy::Option<Contents> {
                ReadFile const file = std::move(opened).consume();
                auto const [count, buffer] = ::fixy::build_fixed_array<std::byte, 128>(
                    [&file](auto run) noexcept { return fs::read_full(kCtx, file.ref(), std::move(run)).value_or(0); });
                ::fixy::FixedArray<std::byte, 128> const& filled = buffer;
                Contents read{};
                for (std::byte const byte : filled.view().window(0, count).expect("the read fills its buffer")) {
                    static_cast<void>(read.append(byte).expect("the read fits its list"));
                }
                return ::fixy::some(read);
            },
            [](Errno) -> ::fixy::Option<Contents> { return ::fixy::none; });
}

// True when the file name under dir holds the bytes.
template <::fixy::os::RightSet Rights>
[[nodiscard]] bool holds_bytes(fs::DirectoryRef<Rights> dir, ::fixy::CText name, ::fixy::View<std::byte const> bytes) {
    return read_entry(dir, name).is_some_and(
        [bytes](Contents const& read) { return read.size() == bytes.size() && ::fixy::equal(read.view(), bytes); });
}

// The count of the entries of the directory of owner.
[[nodiscard]] inline std::size_t entry_count(fs::TemporaryDirectory const& owner) {
    std::size_t count = 0;
    static_cast<void>(fs::for_each_entry(kCtx, owner.ref(), [&count](::foundation::os::DirectoryEntry const&) noexcept {
                          ++count;
                          return ::foundation::os::Visit::proceed;
                      }).is_ok());
    return count;
}

// The proc root that the mint and the commit of a durable file take.
[[nodiscard]] inline fs::ProcRoot open_proc() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
}

// Writes bytes into file, syncs it and commits it at name.
template <class Commit>
[[nodiscard]] ::fixy::Result<fs::DurableCommitted<Commit>, fs::DurableFault>
commit_whole(fs::ProcRootRef proc, fs::DurableFile<state::Open, Commit> file, ::fixy::CText name,
             ::fixy::View<std::byte const> bytes) {
    return fs::write_full(kCtx, std::move(file), bytes)
        .and_then(
            [](fs::DurableFile<state::Written, Commit> written) noexcept { return fs::sync(kCtx, std::move(written)); })
        .and_then([proc, name](fs::DurableFile<state::Synced, Commit> synced) noexcept {
            return fs::commit_at(kCtx, proc, std::move(synced), name);
        });
}

// Writes bytes into a durable file of the commit Commit under the directory
// of owner, syncs it and commits it at name.
template <class Commit>
[[nodiscard]] ::fixy::Result<fs::DurableCommitted<Commit>, fs::DurableFault>
write_whole(fs::TemporaryDirectory const& owner, ::fixy::CText name, ::fixy::View<std::byte const> bytes) {
    fs::ProcRoot const proc = open_proc();
    return fs::mint_durable_file_at<Commit>(kCtx, proc.ref(), owner.ref())
        .and_then([&proc, name, bytes](fs::DurableFile<state::Open, Commit> opened) noexcept {
            return commit_whole(proc.ref(), std::move(opened), name, bytes);
        });
}

// True when a keep commit gave outcome.
[[nodiscard]] inline bool has_outcome(::fixy::Result<fs::ReplaceOutcome, fs::DurableFault> const& placed,
                                      fs::ReplaceOutcome outcome) {
    return placed.is_ok_and([outcome](fs::ReplaceOutcome const& given) { return given == outcome; });
}

}  // namespace durable_writes
