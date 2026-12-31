#pragma once

// The parts that the two units of the Cipher store share: src/Cipher.cpp, and
// src/CipherGroup.cpp with the commit of many regions.  They are the names of an
// object, its image, the commit of its file, and the context of a file call.

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/cipher/StoreError.h>
#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

namespace detail_store {

// The name of the shard directory of the object of hash under objects: the
// first two hexadecimal digits of the hash.
using ShardName = ::foundation::os::PathText<2>;

// The name of the object of hash in its shard directory: the last fourteen
// hexadecimal digits of the hash.
using LeafName = ::foundation::os::PathText<14>;

[[nodiscard]] inline ShardName object_shard_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<ShardName::capacity>(::fixy::HexText<2>{hash >> 56U});
}

[[nodiscard]] inline LeafName object_leaf_(std::uint64_t hash) noexcept {
    return ::foundation::os::join_path<LeafName::capacity>(::fixy::HexText<14>{hash});
}

// The commit of an object and of a session-event batch.  Their content names them, so
// a sound entry at the name does not change: the commit keeps it and gives
// ReplaceOutcome::kept_entry, and the caller checks the entry.
using EntryCommit = ::fixy::fs::atomicity::RenameAt2NoReplace;

// True for the one fault of an EntryCommit that no later try repairs: the file system of
// the store has no call that keeps an entry (DurableStep::keep of fixy/os/Fs.h).  Another
// step can give the same errno, and then the reason is another one.
[[nodiscard]] inline bool has_no_keep_(::fixy::fs::DurableFault const& fault) noexcept {
    return fault.step == ::fixy::fs::DurableStep::keep;
}

// The reason of a store whose EntryCommit gave fault.
[[nodiscard]] inline StoreError store_error_of_(::fixy::fs::DurableFault fault) noexcept {
    return has_no_keep_(fault) ? StoreError::no_keep_commit : StoreError::write_failed;
}

// The image of the object of region, or the reason that no load would take it.  A commit
// of a StoredObject must give a head that loads.  So the store writes no region that no load
// takes: an image past the bound of a load, more ops than a load takes, or a hash that is
// not the fold of the load.  The build of a region in the background pipeline holds the
// other claims that a load checks, and the store does not check them for a region that a
// caller made by hand.  Complexity: linear in the ops of the region and in the image.
[[nodiscard]] ::fixy::Result<::fixy::HeapArray<std::byte>, StoreError>
loadable_image_(::foundation::effects::Alloc allocation, RegionNode const& region) noexcept;

// Gives the result of call for the context of the caller.  The context is
// one of three types, so the call compiles one time for each capability.  It
// does not throw when no form of call throws.
template <class Call>
[[nodiscard]] auto with_file_ctx_(Cipher::FileCtx const& file_ctx,
                                  Call const& call) noexcept(noexcept(file_ctx.match(call, call, call))) {
    return file_ctx.match(call, call, call);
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

}  // namespace detail_store

template <class Ctx>
::fixy::Result<EntryOnDisk, StoreError> Cipher::sync_entries_(Ctx const& ctx,
                                                              ::fixy::fs::DirectoryHandle const& dir) noexcept {
    if (!dir.is_open()) return ::fixy::err(StoreError::directory_failed);
    if (::fixy::fs::has_failed_sync(ctx, dir.ref())) return ::fixy::err(StoreError::directory_poisoned);
    return ::fixy::fs::sync<::fixy::fs::sync_op::FsyncParentDir>(ctx, dir.ref())
        .map([](::fixy::Unit) noexcept { return EntryOnDisk{}; })
        .map_err([](::foundation::os::Errno) noexcept { return StoreError::directory_failed; });
}

template <class Ctx>
void Cipher::remove_left_names_once_(Ctx const& ctx, bool has_exclusive_name) noexcept {
    if (!has_exclusive_name || has_removed_left_names_) return;
    has_removed_left_names_ = true;
    static_cast<void>(::fixy::fs::remove_left_names(ctx, root_lock_, root_directory_.ref()).is_ok());
}

}  // namespace crucible
