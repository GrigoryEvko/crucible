// The durable writers of the Cipher, run against a real directory.
//
// The negative-compile fixtures of crucible/cipher/CipherDurable.h say what
// the gates refuse and nothing about what the mints do.  This file runs the
// mints: each writer writes, syncs and commits its durable file.  The cold
// writer and the writer of HEAD replace an entry, and the warm writer keeps one.
//
// Everything runs in a scratch directory of the base (scratch_dir.h), whose
// owner removes it at the end.  When the kernel refuses the scratch
// directory, the test reports a skip and does not fail.

#include <crucible/cipher/CipherDurable.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include "scratch_dir.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace durable = ::crucible::cipher::durable;
namespace state = ::fixy::fs::durable_state;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

inline constexpr std::size_t kPayloadBytes = 4096;

using Payload = ::fixy::FixedArray<std::byte, kPayloadBytes>;

[[nodiscard]] Payload pattern_of(std::uint8_t salt) {
    Payload pattern{};
    for (::fixy::Index<kPayloadBytes> const index : pattern.indices()) {
        std::byte const value{static_cast<std::uint8_t>((index.raw() * 7u + salt) & 0xFFu)};
        pattern.set(index, value);
    }
    return pattern;
}

// Reads a file back through the file door of fixy/os/Fs.h, and compares
// each byte with the bytes that a writer put.
[[nodiscard]] bool file_holds(fs::TemporaryDirectory const& scratch, ::fixy::CText name, Payload const& expected) {
    IoBlockCtx ctx{eff::testing::test()};
    return fs::mint_file_at<fs::read_only>(ctx, scratch.ref(), name)
        .match(
            [&ctx, &expected](::fixy::Linear<fs::FileOf<fs::read_only>> opened) {
                fs::FileOf<fs::read_only> const file = std::move(opened).consume();
                // A failed read gives the count zero, so it returns false too.
                auto const [read_count, readback] =
                    ::fixy::build_fixed_array<std::byte, kPayloadBytes>([&ctx, &file](auto run) noexcept {
                        return fs::read_full(ctx, file.ref(), std::move(run)).value_or(0);
                    });
                return read_count == kPayloadBytes && readback == expected;
            },
            [](::foundation::os::Errno) { return false; });
}

// The proc root that each writer takes for its mint and its commit.
[[nodiscard]] fs::ProcRoot open_proc() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kTest, fs::RootPlan{});
    return fs::open_proc_root(kTest, roots.ref()).expect("the set of the test holds the proc root");
}

// Writes pattern into the open writer, syncs it and commits it at name.
template <class Commit>
[[nodiscard]] ::fixy::Result<fs::DurableCommitted<Commit>, fs::DurableFault>
write_and_commit(fs::ProcRoot const& proc,
                 ::fixy::Result<fs::DurableFile<state::Open, Commit>, fs::DurableFault> minted, Payload const& pattern,
                 ::fixy::CText name) {
    IoBlockCtx ctx{eff::testing::test()};
    return std::move(minted)
        .and_then([&ctx, &pattern](fs::DurableFile<state::Open, Commit> opened) noexcept {
            return fs::write_full(ctx, std::move(opened), pattern.view());
        })
        .and_then([&ctx](fs::DurableFile<state::Written, Commit> written) noexcept {
            return fs::sync(ctx, std::move(written));
        })
        .and_then([&ctx, &proc, name](fs::DurableFile<state::Synced, Commit> synced) noexcept {
            return fs::commit_at(ctx, proc.ref(), std::move(synced), name);
        });
}

// The cold writer replaces an entry at its name with the whole new file.
[[nodiscard]] int cold_writer_replaces_an_entry(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};
    Payload const first = pattern_of(1);
    Payload const second = pattern_of(2);
    fs::ProcRoot const proc = open_proc();
    if (write_and_commit(proc, durable::mint_cold_writer(ctx, proc.ref(), scratch.ref()), first, "cold").is_err()) {
        ::fixy::report(::fixy::Sink::Err, "the first commit of the cold writer failed\n");
        return 1;
    }
    if (write_and_commit(proc, durable::mint_cold_writer(ctx, proc.ref(), scratch.ref()), second, "cold").is_err()) {
        ::fixy::report(::fixy::Sink::Err, "the second commit of the cold writer failed\n");
        return 1;
    }
    if (!file_holds(scratch, "cold", second)) {
        ::fixy::report(::fixy::Sink::Err, "the cold-committed file does not hold the bytes of the second writer\n");
        return 1;
    }
    return 0;
}

// The writer of HEAD moves HEAD: its second commit replaces the first one.
[[nodiscard]] int head_writer_replaces_the_old_head(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};
    Payload const first = pattern_of(5);
    Payload const second = pattern_of(6);
    fs::ProcRoot const proc = open_proc();
    if (write_and_commit(proc, durable::mint_head_advancer(ctx, proc.ref(), scratch.ref()), first, "HEAD").is_err()
        || write_and_commit(proc, durable::mint_head_advancer(ctx, proc.ref(), scratch.ref()), second, "HEAD")
               .is_err()) {
        ::fixy::report(::fixy::Sink::Err, "a commit of the writer of HEAD failed\n");
        return 1;
    }
    if (!file_holds(scratch, "HEAD", second)) {
        ::fixy::report(::fixy::Sink::Err, "HEAD does not hold the bytes of the second writer\n");
        return 1;
    }
    return 0;
}

// The warm writer keeps an entry at its name: the commit gives kept_entry, and the
// entry holds the bytes of the first writer.
[[nodiscard]] int warm_writer_keeps_an_entry(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};
    Payload const first = pattern_of(3);
    Payload const second = pattern_of(4);
    auto const is_written = [](fs::ReplaceOutcome outcome) noexcept { return outcome == fs::ReplaceOutcome::written; };
    auto const is_kept = [](fs::ReplaceOutcome outcome) noexcept { return outcome == fs::ReplaceOutcome::kept_entry; };
    fs::ProcRoot const proc = open_proc();
    if (!write_and_commit(proc, durable::mint_warm_writer(ctx, proc.ref(), scratch.ref()), first, "warm")
             .is_ok_and(is_written)
        || !write_and_commit(proc, durable::mint_warm_writer(ctx, proc.ref(), scratch.ref()), second, "warm")
                .is_ok_and(is_kept)) {
        ::fixy::report(::fixy::Sink::Err, "the warm writer did not keep the entry at its name\n");
        return 1;
    }
    if (!file_holds(scratch, "warm", first)) {
        ::fixy::report(::fixy::Sink::Err, "a kept entry does not hold the bytes of the first writer\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    ::fixy::Result<fs::TemporaryDirectory, ::foundation::os::Errno> made =
        crucible::test::make_scratch_directory(kTest);
    if (made.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
        return 0;
    }
    fs::TemporaryDirectory const scratch = std::move(made).expect("the scratch directory is made");
    if (int const failed = cold_writer_replaces_an_entry(scratch); failed != 0) return failed;
    if (int const failed = head_writer_replaces_the_old_head(scratch); failed != 0) return failed;
    if (int const failed = warm_writer_keeps_an_entry(scratch); failed != 0) return failed;
    ::fixy::check::pass(kTest, "test_cipher_durable: passed\n");
    return 0;
}
