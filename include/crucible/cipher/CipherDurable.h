#pragma once

// The three durable writers the Cipher uses: a warm snapshot writer, a
// cold archive writer, and the writer that advances HEAD.  Each is a
// stance — one open mode, one flag, one sync, one commit, pinned as
// types — and a handle over a descriptor that was opened with exactly
// that stance's flags.
//
// Design notes:
//
//  1. cold_writer_stance commits with atomicity::Rename, so a cold
//     commit replaces an existing target.  The warm stance and the HEAD
//     stance commit with atomicity::RenameAt2NoReplace, which refuses an
//     existing target with EEXIST.
//
//  2. One concept, CtxFitsDurableMint<Ctx, Stance, Extras...>, gates
//     the three mints.  It folds the stance's own atoms into
//     fs::CtxFitsFileMint and does not name the row by hand, so the
//     known-tag checks and the derived row apply to a stance the same
//     way they apply to a bare pack.
//
//  3. A DurableStance concept constrains the handle and the mints.  A
//     stance names all four types, and each is a tag the file surface
//     knows.  The warm stance and the HEAD stance name
//     flag::CloseOnExec, which mint_file_at folds in unconditionally, so
//     naming it changes no bit.
//
//  4. The handle wraps the file handle of fixy/os/Fs.h with the rights of
//     the open mode of the stance.  Its constructor is private, and the
//     three mints are its sole friends: a file handle is evidence of a
//     descriptor the caller owns, not of the flags it was opened with, and
//     the stance is a claim about those flags.  Only the mint that chose
//     them can make it.

#include <fixy/Core.h>
#include <fixy/os/Path.h>
#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <fixy/os/AtomPack.h>
#include <fixy/os/Fs.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>
#include <utility>

namespace crucible::cipher::durable {

namespace eff = ::foundation::effects;
namespace open_mode = ::fixy::fs::open_mode;
namespace flag = ::fixy::fs::flag;
namespace sync_op = ::fixy::fs::sync_op;
namespace atomicity = ::fixy::fs::atomicity;
namespace atom_fs = ::fixy::atom::fs;

struct warm_writer_stance final {
    using mode_type = open_mode::WriteTruncate;
    using flag_type = flag::CloseOnExec;
    using sync_op_type = sync_op::Fdatasync;
    using atomicity_type = atomicity::RenameAt2NoReplace;
};

struct cold_writer_stance final {
    using mode_type = open_mode::WriteCreate;
    using flag_type = flag::FullSync;  // O_SYNC writes
    using sync_op_type = sync_op::Fsync;
    using atomicity_type = atomicity::Rename;
};

struct head_advance_stance final {
    using mode_type = open_mode::WriteCreate;
    using flag_type = flag::CloseOnExec;
    using sync_op_type = sync_op::FsyncParentDir;
    using atomicity_type = atomicity::RenameAt2NoReplace;
};

// A stance names all four axes, each with a tag the file surface knows,
// and carries nothing per instance.
template <typename S>
concept DurableStance = std::is_empty_v<S> && requires {
    typename S::mode_type;
    typename S::flag_type;
    typename S::sync_op_type;
    typename S::atomicity_type;
} && ::fixy::fs::MappedOpenMode<typename S::mode_type> && ::fixy::fs::MappedFlag<typename S::flag_type> && ::fixy::fs::KnownSyncOp<typename S::sync_op_type> && ::fixy::fs::KnownAtomicity<typename S::atomicity_type>;

// A stance pins the mode, durability and atomicity axes, so
// caller-supplied extras must not engage them.  Composing a shadowing
// extra would still fail, one layer deeper on the duplicate-mode
// clause; refusing here points the diagnostic at the rule the caller
// actually violated.  Each fold reads the public concept IsAtomOf, which
// no unit can specialize.
template <typename Ctx, typename Stance, typename... Extras>
concept CtxFitsDurableMint = DurableStance<Stance>
                          && ::fixy::fs::CtxFitsFileMint<Ctx, atom_fs::mode<typename Stance::mode_type>,
                                                         atom_fs::with_flag<typename Stance::flag_type>, Extras...>
                          && !(::fixy::atom_pack::IsAtomOf<Extras, ^^::fixy::atom::fs::mode> || ...)
                          && !(::fixy::atom_pack::IsAtomOf<Extras, ^^::fixy::atom::fs::durable> || ...)
                          && !(::fixy::atom_pack::IsAtomOf<Extras, ^^::fixy::atom::fs::atomic_write> || ...);

// The gate of a mint of the stance Stance under a directory with the rights
// Held: the gate of the stance, and the rights of the open on the directory.
template <typename Ctx, ::fixy::os::RightSet Held, typename Stance, typename... Extras>
concept CtxFitsDurableMintAt = CtxFitsDurableMint<Ctx, Stance, Extras...>
                            && ::fixy::fs::CtxFitsFileMintAt<Ctx, Held, atom_fs::mode<typename Stance::mode_type>,
                                                             atom_fs::with_flag<typename Stance::flag_type>, Extras...>;

template <DurableStance Stance>
class CipherDurableHandle;

// Declared before the handle so it can name them as the sole friends of
// its only constructor; defined after it.  Each mint opens the file name
// under the directory dir, so it reads no current directory.  The default
// argument belongs to these declarations and is absent from the friend
// declarations and the definitions.  Each mint gives a ::fixy::Result of the
// Linear handle or the error of the open.  The return type is deduced,
// because a Result of the handle needs the complete class.
template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, warm_writer_stance, Extras...>
[[nodiscard]] auto
mint_warm_writer(Ctx const&, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                 ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept;

template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, cold_writer_stance, Extras...>
[[nodiscard]] auto
mint_cold_writer(Ctx const&, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                 ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept;

template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, head_advance_stance, Extras...>
[[nodiscard]] auto
mint_head_advancer(Ctx const&, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                   ::fixy::fs::FileMode perms = ::fixy::fs::FileMode::owner_read_write_others_read) noexcept;

// The file handle that an open with the stance Stance gives: the rights of
// its open mode.
template <DurableStance Stance>
using StanceFile = ::fixy::fs::FileOf<atom_fs::mode<typename Stance::mode_type>>;

template <DurableStance Stance>
class [[nodiscard]] CipherDurableHandle final {
    StanceFile<Stance> handle_{};

    explicit CipherDurableHandle(StanceFile<Stance>&& file) noexcept : handle_{std::move(file)} {}

    // Each mint is a friend of every stance's handle, and each builds only
    // the one its return type names.
    template <typename... FriendExtras, ::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires ::crucible::cipher::durable::CtxFitsDurableMintAt<FriendCtx, FriendRights, warm_writer_stance,
                                                                   FriendExtras...>
    friend auto mint_warm_writer(FriendCtx const&, ::fixy::fs::DirectoryRef<FriendRights>, ::fixy::CText,
                                 ::fixy::fs::FileMode) noexcept;

    template <typename... FriendExtras, ::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires ::crucible::cipher::durable::CtxFitsDurableMintAt<FriendCtx, FriendRights, cold_writer_stance,
                                                                   FriendExtras...>
    friend auto mint_cold_writer(FriendCtx const&, ::fixy::fs::DirectoryRef<FriendRights>, ::fixy::CText,
                                 ::fixy::fs::FileMode) noexcept;

    template <typename... FriendExtras, ::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires ::crucible::cipher::durable::CtxFitsDurableMintAt<FriendCtx, FriendRights, head_advance_stance,
                                                                   FriendExtras...>
    friend auto mint_head_advancer(FriendCtx const&, ::fixy::fs::DirectoryRef<FriendRights>, ::fixy::CText,
                                   ::fixy::fs::FileMode) noexcept;

public:
    using stance_type = Stance;
    using row_discipline = CipherDurableHandle;
    using row_payload = ::foundation::diag::row_payloads<>;

    // A default-constructed handle is closed.  Only a mint opens one.
    CipherDurableHandle() noexcept = default;

    CipherDurableHandle(const CipherDurableHandle&) = delete("a descriptor is unique; copy would double-close");
    CipherDurableHandle&
    operator=(const CipherDurableHandle&) = delete("a descriptor is unique; copy would double-close");
    CipherDurableHandle(CipherDurableHandle&&) noexcept = default;
    CipherDurableHandle& operator=(CipherDurableHandle&&) noexcept = default;

    // The inner handle closes the descriptor when it drops.
    ~CipherDurableHandle() noexcept = default;

    [[nodiscard]] bool is_open() const noexcept { return handle_.is_open(); }

    // The borrow of the file, for the writes of the caller.  The borrow names
    // the file of this handle, so it must not outlive it.
    [[nodiscard]] ::fixy::fs::FileRef<StanceFile<Stance>::rights> file() const& noexcept { return handle_.ref(); }
    void file() const&& = delete("the borrow of a temporary handle dangles at the end of the full expression");

    // The handle holds the descriptor of a file.  The flush of the entries of
    // a directory takes the handle of that directory, so a stance whose sync
    // op is FsyncParentDir has no sync here.  Its caller gives the directory
    // to fixy::fs::sync.
    template <eff::IsExecCtx Ctx>
        requires ::fixy::fs::CtxFitsDescriptorSync<Ctx, typename Stance::sync_op_type, StanceFile<Stance>::rights>
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> sync(Ctx const& ctx) const noexcept {
        return ::fixy::fs::sync<typename Stance::sync_op_type>(ctx, handle_.ref());
    }

    // Renames the entry from to the entry to, the two under dir, with the
    // atomicity of the stance.
    template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
        requires ::fixy::fs::CtxFitsCommitAtomicAt<Ctx, typename Stance::atomicity_type, Rights>
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>
    commit_atomic(Ctx const& ctx, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText from,
                  ::fixy::CText to) const noexcept {
        return ::fixy::fs::commit_atomic_at<typename Stance::atomicity_type>(ctx, dir, from, to);
    }
};

namespace detail {

// One body for the three mints.  It is not a friend of anything: it
// receives the handle the calling mint built, which is the only place
// the private constructor is reachable, and wraps it.  The transform
// takes the result of mint_file_at as an rvalue, so the linear descriptor
// reaches its consumer on the value path and no local holds it.
template <DurableStance Stance, typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
[[nodiscard]] inline ::fixy::Result<StanceFile<Stance>, ::foundation::os::Errno>
open_with_stance_(Ctx const& ctx, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                  ::fixy::fs::FileMode perms) noexcept {
    return ::fixy::fs::mint_file_at<atom_fs::mode<typename Stance::mode_type>,
                                    atom_fs::with_flag<typename Stance::flag_type>, Extras...>(ctx, dir, name, perms)
        .map([](::fixy::Linear<StanceFile<Stance>> opened) noexcept { return std::move(opened).consume(); });
}

}  // namespace detail

template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, warm_writer_stance, Extras...>
[[nodiscard]] auto mint_warm_writer(Ctx const& ctx, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                                    ::fixy::fs::FileMode perms) noexcept {
    return detail::open_with_stance_<warm_writer_stance, Extras...>(ctx, dir, name, perms)
        .map([](StanceFile<warm_writer_stance> file) noexcept {
            return ::fixy::mint_linear<CipherDurableHandle<warm_writer_stance>>(
                CipherDurableHandle<warm_writer_stance>{std::move(file)});
        });
}

template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, cold_writer_stance, Extras...>
[[nodiscard]] auto mint_cold_writer(Ctx const& ctx, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                                    ::fixy::fs::FileMode perms) noexcept {
    return detail::open_with_stance_<cold_writer_stance, Extras...>(ctx, dir, name, perms)
        .map([](StanceFile<cold_writer_stance> file) noexcept {
            return ::fixy::mint_linear<CipherDurableHandle<cold_writer_stance>>(
                CipherDurableHandle<cold_writer_stance>{std::move(file)});
        });
}

// This mint opens only the temporary file that becomes the new HEAD.  The
// caller calls sync on the directory dir, which is what flushes the directory
// entry after the rename.
template <typename... Extras, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::crucible::cipher::durable::CtxFitsDurableMintAt<Ctx, Rights, head_advance_stance, Extras...>
[[nodiscard]] auto mint_head_advancer(Ctx const& ctx, ::fixy::fs::DirectoryRef<Rights> dir, ::fixy::CText name,
                                      ::fixy::fs::FileMode perms) noexcept {
    return detail::open_with_stance_<head_advance_stance, Extras...>(ctx, dir, name, perms)
        .map([](StanceFile<head_advance_stance> file) noexcept {
            return ::fixy::mint_linear<CipherDurableHandle<head_advance_stance>>(
                CipherDurableHandle<head_advance_stance>{std::move(file)});
        });
}

}  // namespace crucible::cipher::durable
