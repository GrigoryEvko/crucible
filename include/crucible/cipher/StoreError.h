#pragma once

// The reasons that the store gives no object for a payload, and that it refuses a commit
// (Cipher::store and Cipher::record_event of crucible/Cipher.h).  The header stands
// apart from crucible/Cipher.h, so a caller such as the Vigil names a reason with no
// include of the store.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

// The reason that a store of an object failed.
enum class StoreError : std::uint8_t {
    // The payload holds no region, or a region with the none hash.
    no_payload,
    // The calling process is a child after a fork, and its parent owns the store.  The
    // store writes nothing.
    forked_child,
    // The content hash of the region is not the hash that a load folds, as for a region of
    // a numerical recipe, whose image does not carry the recipe.  Each load would refuse
    // the object, so the store writes no object.
    unloadable_hash,
    // The image of the region is larger than a load takes, or the region has more ops.
    // The store writes no object.
    unloadable_size,
    // The directory of the object does not open, or its sync fails.
    directory_failed,
    // An earlier sync of the directory that holds the directories of the objects, or of the
    // root, failed in this process.  An entry of it can be only in memory, and no later sync
    // tells it.  So the store writes no object there, and no later try passes.
    directory_poisoned,
    // The write, the flush or the commit of the object fails.
    write_failed,
    // The file system of the store has neither RENAME_NOREPLACE nor hard links, so it has
    // no call that keeps an object.  The store writes nothing, and no later try passes.
    no_keep_commit,
    // The store does not have the tier, so it writes nothing.
    tier_not_built,
};

// The text of a reason, for a report to a person.
[[nodiscard]] constexpr ::fixy::TextView store_error_text(StoreError reason) noexcept {
    switch (reason) {
        case StoreError::no_payload:
            return ::fixy::TextView{"the payload holds no region with a content hash"};
        case StoreError::forked_child:
            return ::fixy::TextView{"the process is a child after a fork, and its parent owns the store"};
        case StoreError::unloadable_hash:
            return ::fixy::TextView{"the content hash of the region is not the hash that a load folds, as for a region "
                                    "of a numerical recipe"};
        case StoreError::unloadable_size:
            return ::fixy::TextView{"the region is larger than a load takes"};
        case StoreError::directory_failed:
            return ::fixy::TextView{"the directory of the object does not open or does not sync"};
        case StoreError::directory_poisoned:
            return ::fixy::TextView{"an earlier sync of a directory of the store failed in this process, so its "
                                    "entries are not sure to be on the disk: start the host again, or give the store "
                                    "a new root"};
        case StoreError::write_failed:
            return ::fixy::TextView{"the object does not reach the disk"};
        case StoreError::no_keep_commit:
            return ::fixy::TextView{"the file system of the store has neither RENAME_NOREPLACE nor hard links, so the "
                                    "store writes no object there: put the store on another file system"};
        case StoreError::tier_not_built:
            return ::fixy::TextView{"the store does not have the tier"};
        default:
            ::fixy::unreachable();
    }
}

// The step of a commit that failed, or the reason that refused it.
enum class StoreCommitError : std::uint8_t {
    // The place of the last commit is MAX_COMMIT_ORDER, so the next commit has no place.
    // A store gets there only after that many commits, or from a log line at the ceiling.
    order_exhausted,
    log_append,
    head_write,
    // A failed sync of the log in this process poisoned its file, so no append to it
    // reports a durable record.  The commit takes its place, as a failed append does.
    log_poisoned,
    // The step is below the step of the last commit of the store.  The commit writes
    // nothing and takes no place.
    step_order,
    // The step is above MAX_COMMIT_STEP.  The commit writes nothing and takes no place.
    step_above_limit,
    // The calling process is a child after a fork, and its parent owns the store.  The
    // commit writes nothing and takes no place.
    forked_child,
    // Another store or an earlier open of this one made the object.  The commit writes
    // nothing and takes no place.
    object_of_another_store,
    // The log has no room for one more record below Cipher::MAX_LOG_BYTES.  An open reads
    // no longer log, so the commit writes nothing, and the next open has each commit
    // before it.  The commit takes its place, as a failed append does.
    log_full,
};

// The text of a reason, for a report to a person.
[[nodiscard]] constexpr ::fixy::TextView store_commit_error_text(StoreCommitError reason) noexcept {
    switch (reason) {
        case StoreCommitError::order_exhausted:
            return ::fixy::TextView{"the store has no place for one more commit"};
        case StoreCommitError::log_append:
            return ::fixy::TextView{"the append of the commit to the log fails"};
        case StoreCommitError::head_write:
            return ::fixy::TextView{"the log holds the commit, and the write of HEAD fails"};
        case StoreCommitError::log_poisoned:
            return ::fixy::TextView{"an earlier sync of the log failed in this process"};
        case StoreCommitError::step_order:
            return ::fixy::TextView{"the step is below the step of the last commit"};
        case StoreCommitError::step_above_limit:
            return ::fixy::TextView{"the step is above the largest step of a commit"};
        case StoreCommitError::forked_child:
            return ::fixy::TextView{"the process is a child after a fork, and its parent owns the store"};
        case StoreCommitError::object_of_another_store:
            return ::fixy::TextView{"another store, or an earlier open of this one, made the object"};
        case StoreCommitError::log_full:
            return ::fixy::TextView{"the log of the store holds the most bytes that an open reads"};
        default:
            ::fixy::unreachable();
    }
}

// The place where a commit of many regions stopped (Cipher::commit_regions), and its reason.
struct [[nodiscard]] StoreRegionsStop {
    // The count of the regions of the call that have their commit: the first ones, in the
    // order of the call.  So it is the place of the region that failed.  For head_write, each
    // region has its commit, and the count is the count of the call.
    std::size_t committed = 0;
    // A StoreError tells that the object of the region has no place on the disk.  A
    // StoreCommitError tells that the log or HEAD did not take the commit.
    ::fixy::OneOf<StoreError, StoreCommitError> reason;
    ::fixy::FixedArray<std::uint8_t, 6> pad{};

    [[nodiscard]] constexpr ::fixy::TextView text() const noexcept {
        return reason.match([](StoreError error) noexcept { return store_error_text(error); },
                            [](StoreCommitError error) noexcept { return store_commit_error_text(error); });
    }
};

}  // namespace crucible
