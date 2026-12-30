#pragma once

// Three durable writers for the files of a Cipher: a warm snapshot writer, a
// cold archive writer, and the writer that advances HEAD.  Each is a stance:
// the commit of its durable file of fixy/os/Fs.h.  Each mint gives an open
// durable file, so the order of the steps (write, sync, commit) holds by
// type, and a failed sync ends the file.
//
// Design notes:
//
//  1. cold_writer_stance and head_advance_stance commit with
//     atomicity::Rename, so their commit replaces an existing target: HEAD
//     moves to the new commit.  The warm stance commits with
//     atomicity::RenameAt2NoReplace, which keeps an existing target and gives
//     ReplaceOutcome::kept_entry.  The store of crucible/Cipher.h writes its HEAD
//     with the commit of head_advance_stance, so a wrong commit there fails the
//     tests of the store.
//
//  2. One concept, CtxFitsDurableWriterAt<Ctx, Held, Stance>, gates the three
//     mints.  It is the gate of the durable file with the commit of the
//     stance, so a stance takes the same context and the same rights of the
//     directory as a durable file.
//
//  3. The durable file syncs its data with fdatasync before its commit, and
//     syncs the directory after it.  No stance opens with O_SYNC: the sync of
//     the file before the commit makes each byte durable once.
//
//  4. Each mint takes the proc root of its caller, because the durable file of a file
//     system with no O_TMPFILE reads its exclusive name beneath it.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace crucible::cipher::durable {

namespace eff = ::foundation::effects;
namespace atomicity = ::fixy::fs::atomicity;

struct warm_writer_stance final {
    using commit_type = atomicity::RenameAt2NoReplace;
};

struct cold_writer_stance final {
    using commit_type = atomicity::Rename;
};

struct head_advance_stance final {
    using commit_type = atomicity::Rename;
};

// A stance names the commit of its durable file, and carries nothing per
// instance.
template <typename S>
concept DurableStance =
    std::is_empty_v<S> && requires { typename S::commit_type; } && ::fixy::fs::ReplaceCommit<typename S::commit_type>;

// The open durable file of the stance Stance.
template <DurableStance Stance>
using StanceFile = ::fixy::fs::DurableFile<::fixy::fs::durable_state::Open, typename Stance::commit_type>;

// The result of the mint of a writer of the stance Stance.
template <DurableStance Stance>
using StanceMinted = ::fixy::Result<StanceFile<Stance>, ::fixy::fs::DurableFault>;

// The gate of a mint of the stance Stance under a directory with the rights
// Held: the gate of the durable file with the commit of the stance.
template <typename Ctx, ::fixy::os::RightSet Held, typename Stance>
concept CtxFitsDurableWriterAt =
    DurableStance<Stance> && ::fixy::fs::CtxFitsDurableFileAt<Ctx, typename Stance::commit_type, Held>;

// Opens a warm writer under dir: a durable file whose commit keeps an entry.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableWriterAt<Ctx, Rights, warm_writer_stance>
[[nodiscard]] inline StanceMinted<warm_writer_stance>
mint_warm_writer(Ctx const& ctx, ::fixy::fs::ProcRootRef proc, ::fixy::fs::DirectoryRef<Rights> dir,
                 ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept {
    return ::fixy::fs::mint_durable_file_at<warm_writer_stance::commit_type>(ctx, proc, dir, perms);
}

// Opens a cold writer under dir: a durable file whose commit replaces an
// entry.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableWriterAt<Ctx, Rights, cold_writer_stance>
[[nodiscard]] inline StanceMinted<cold_writer_stance>
mint_cold_writer(Ctx const& ctx, ::fixy::fs::ProcRootRef proc, ::fixy::fs::DirectoryRef<Rights> dir,
                 ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept {
    return ::fixy::fs::mint_durable_file_at<cold_writer_stance::commit_type>(ctx, proc, dir, perms);
}

// Opens the writer of a new HEAD under dir: a durable file whose commit replaces
// the old HEAD.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableWriterAt<Ctx, Rights, head_advance_stance>
[[nodiscard]] inline StanceMinted<head_advance_stance>
mint_head_advancer(Ctx const& ctx, ::fixy::fs::ProcRootRef proc, ::fixy::fs::DirectoryRef<Rights> dir,
                   ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept {
    return ::fixy::fs::mint_durable_file_at<head_advance_stance::commit_type>(ctx, proc, dir, perms);
}

}  // namespace crucible::cipher::durable
