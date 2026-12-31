#pragma once

// Content-addressed object store for Merkle DAG nodes.
//
// On-disk layout:
//   $root/objects/<first2hex>/<remaining14hex>  — one file per node
//   $root/HEAD                                  — hex string: current active hash + "\n"
//   $root/log                                   — append-only: "step_id,hash_hex,order"
//
// The log is a framed log of fixy/os/Fs.h.  One frame holds the line of one commit, or
// the lines of a group of at most 64 commits of one call (commit_regions), with a newline
// between two lines.  A stop of the host in an append leaves each line of its frame or none.
//
// order is the place of the commit in the order of the commits of the store:
// one for the first commit, and one more for each commit after it.  The store
// keeps the count and reads no clock, so two runs of one computation write the
// same bytes.  A time for a person goes to the sink of fixy/os/TimingSink.h.
//
// The log is the record of the commits, and HEAD is a copy of its last
// commit.  A commit reaches the log before HEAD, so HEAD never names a
// commit that the log does not hold.  A failed or interrupted HEAD write
// leaves HEAD behind the log, so the open takes the head from the log, and
// it takes the head from HEAD only when the log holds no commit.  A hash in
// HEAD that no commit of the log has is a commit that the log lost, and the
// open states it (Cipher::LogLoss).
//
// A Cipher is not thread-safe.  One thread owns it.
//
// One root holds one open store.  The open takes the lock of the root
// directory (fixy/os/DirectoryLock.h) before it reads a file, and the store
// keeps the lock for its life.  Two owners would each append commits to the
// log that the other one does not know.  So the open of a second store gives
// OpenError::store_in_use at once, also for a process that only reads, and in
// the process of the owner too.  Each stop of the owner frees the lock.
//
// Put the root of a store in a container on a volume, and not into the layer of the
// container.  The lock of an overlay does not reach a second overlay on the same
// upper directory, as a container has when it starts again.
//
// On a file system with no O_TMPFILE, such as NFS, a stop of the owner in a write can
// leave the file of that write under a name that starts with ".durable-".  The file
// costs its bytes and hides no commit.  An open does not look for such files, and an owner
// that only reads keeps them.  The first object, batch or commit that a later owner writes
// removes each of them below the root, because its lock proves that the earlier owner
// ended.  On a file system with neither RENAME_NOREPLACE nor hard links, the store writes
// no object and no batch, and each of them gives no_keep_commit.
//
// A commit is an answer about the disk, and only a sync that passed gives it
// (EntryOnDisk of crucible/cipher/StoredObject.h).  Linux tells a failed sync one time,
// and a later one passes with the lost entry still in memory.  So after a failed sync of
// a shard, the store writes each object that it finds there again.  After a failed sync
// of the root or of objects, each later store of an object gives directory_poisoned, also
// in a later store on the root in this process.  The next process cannot see that the sync
// failed.  So after such a failure, start the host again before a new process opens the
// root, or give the store a new root.
//
// A child after a fork shares the store of its parent and does not own it.  A
// commit, a persist and a store of a region in the child give forked_child, and
// the end of the store in the child leaves the lock to the parent.  A child that
// lives on after its parent does not keep the root in use, and a daemon opens the
// store again after its parent ended.  A child of _Fork looks like its parent
// (foundation/os/Fork.h), so it must not touch the store.
//
// The members that read or write files, and the members that encode a
// region or a session-event batch, are in src/Cipher.cpp, and the ones of
// the commit of many regions are in src/CipherGroup.cpp.  This header
// keeps the members that a context parameterizes, and the small members.

#include <crucible/LoadError.h>
#include <crucible/MerkleDag.h>
#include <crucible/Types.h>
#include <crucible/cipher/SessionLoad.h>
#include <crucible/cipher/SessionPersistenceSurface.h>
#include <crucible/cipher/StoreError.h>
#include <crucible/cipher/StoreOpenError.h>
#include <crucible/cipher/StoredObject.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/os/Path.h>
#include <fixy/Refined.h>
#include <fixy/ScopedView.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/session/ContentAddressed.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Recording.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/PathText.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <span>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace crucible {

struct RegionNode;
class Cipher;

namespace detail_store {

// The most regions of one group of a commit of many regions.  Each of them has an entry in
// the ring of the group, and a line in the record of the group in the log.
inline constexpr std::size_t kGroupRegions = 64;

}  // namespace detail_store

namespace cipher {

namespace federation {
class FederationKey;
}  // namespace federation

template <typename T, ::foundation::brand::IsBrand Brand>
class ContentAddressedPayload;

template <typename T, ::foundation::brand::IsBrand Brand>
[[nodiscard]] constexpr ContentAddressedPayload<T, Brand>
content_addressed_payload(::fixy::Option<::fixy::Ref<const T, Brand>> value) noexcept;

// A Ref of a value that the store names by its content, or no value.  The
// brand is the brand of the store of the value, such as the DagArena of a
// region.  The one door is content_addressed_payload, so every site that
// claims a value is content-addressed is a call of that name.
template <typename T, ::foundation::brand::IsBrand Brand>
class [[nodiscard]] ContentAddressedPayload {
public:
    using value_type = T;
    using payload_type = ::fixy::session::ContentAddressed<T>;
    using Value = ::fixy::Option<::fixy::Ref<const T, Brand>>;

    [[nodiscard]] constexpr Value get() const noexcept { return value_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return value_.is_some(); }

private:
    constexpr explicit ContentAddressedPayload(Value value) noexcept : value_(value) {}

    template <typename U, ::foundation::brand::IsBrand UBrand>
    friend constexpr ContentAddressedPayload<U, UBrand>
    content_addressed_payload(::fixy::Option<::fixy::Ref<const U, UBrand>> value) noexcept;

    Value value_{};
};

// A loaded value: a Ref of the value with the brand of its store, and where
// its bytes came from.  Only the store builds one, because the cache flag is
// a claim about where the bytes came from.  A load that refuses its bytes
// gives a LoadError in place of this value.
template <typename T, ::foundation::brand::IsBrand Brand>
class [[nodiscard]] LoadedContentAddressedPayload {
public:
    using value_type = T;
    using payload_type = ::fixy::session::ContentAddressed<T>;
    using Value = ::fixy::Ref<T, Brand>;

    [[nodiscard]] constexpr Value get() const noexcept { return value_; }
    [[nodiscard]] constexpr bool cache_hit() const noexcept { return cache_hit_; }

private:
    constexpr LoadedContentAddressedPayload(Value value, bool cache_hit) noexcept
        : value_(value), cache_hit_(cache_hit) {}

    friend class ::crucible::Cipher;

    // No initializer: a Ref has no default value, and the one constructor
    // sets it.
    Value value_;
    bool cache_hit_ = false;
};

template <typename T, ::foundation::brand::IsBrand Brand>
[[nodiscard]] constexpr ContentAddressedPayload<T, Brand>
content_addressed_payload(::fixy::Option<::fixy::Ref<const T, Brand>> value) noexcept {
    return ContentAddressedPayload<T, Brand>{value};
}

// The damage of the log of a store that an open refused.  Only the refusal of
// an open makes one, and Cipher::open_past_damage takes one, so no caller goes
// on past a damage that it did not see.  It holds the mark of the file of the
// log, so it does not open another store with a damage at the same offset.
class [[nodiscard]] DamagedLog {
public:
    // The offset in the log of the first damaged byte.
    [[nodiscard]] constexpr ::fixy::fs::FileOffset offset() const noexcept { return damage_.offset; }

private:
    constexpr explicit DamagedLog(::fixy::fs::LogDamage damage) noexcept : damage_{damage} {}

    friend class ::crucible::Cipher;

    // No initializer: the one constructor sets it from the read of the log.
    ::fixy::fs::LogDamage damage_;
};

// A region whose lifetime band is at least Scope.  A commit entry point
// persists into a tier that lives as long as its scope, so a narrower
// band would leak its region into storage that outlives it.  The band
// holds a Ref of the region, so a band holds a region in each case.
template <typename W, ::fixy::Lifetime_v Scope>
concept LifetimePinnedRegion = ::fixy::is_band_of_v<::fixy::DurabilityLattice, W> && ::fixy::satisfies_v<W, Scope>
                            && std::convertible_to<::fixy::band_value_t<W>, ::fixy::Ref<const RegionNode, DagArena>>;

// The gate of each operation of the store, the commit to the head log too,
// is CtxFitsCipherPersistence of crucible/cipher/SessionPersistenceSurface.h,
// so that a header that names the gate and no member of the store does not
// include this header.

}  // namespace cipher

class CRUCIBLE_OWNER Cipher {
public:
    // The bound of the root is the bound of a sanitized path, so a root
    // that the sanitizer passes fits RootPath.
    static constexpr std::size_t MAX_ROOT_PATH_BYTES = ::fixy::kPathBytes;

    // The absolute path of the root, with a zero after its last character.
    using RootPath = ::foundation::os::AbsolutePathText<MAX_ROOT_PATH_BYTES>;

    // HEAD holds sixteen hexadecimal digits and a newline.  A longer HEAD is
    // corrupt, so the open reads at most this many bytes of it.
    static constexpr std::size_t MAX_HEAD_BYTES = 32;

    // The largest log of the commits that the open reads: 256 MiB of frames.
    // The header of the log and the zeros at its end do not count.  A commit
    // takes at most 74 bytes of the log, so the log holds more than three million
    // commits.  A longer log and a read error each refuse the open with
    // OpenError::log_unreadable, and a host with no memory for the log refuses it
    // with OpenError::no_memory, so the store never opens on a part of its log.  A
    // commit that would make the log longer gives CommitError::log_full, so no
    // commit closes the store.
    static constexpr std::size_t MAX_LOG_BYTES = std::size_t{256} << 20;

    // The largest index of the batches of one session that a load of its
    // events reads: 256 MiB of frames, counted as the log counts them.  A frame
    // of the index is at most 95 bytes, so the index holds more than two million
    // batches.  A longer index, whose bytes the load does not read, a read
    // error, and a host with no memory for the index each refuse the load
    // with IndexRead::refused and no event, so the load never gives the
    // events of a part of the index.  A persist that would make the index longer
    // gives PersistRefusal::index_full.
    static constexpr std::size_t MAX_INDEX_BYTES = std::size_t{256} << 20;

    // The count of the bytes of the header of the payload of a session-event
    // batch (encode_session_event_batch).
    static constexpr std::size_t SESSION_EVENT_BATCH_HEADER_BYTES = 24;

    using ContentAddressedRegionPayload = cipher::ContentAddressedPayload<RegionNode, DagArena>;
    using LoadedContentAddressedRegionPayload = cipher::LoadedContentAddressedPayload<RegionNode, DagArena>;
    using SessionEvent = ::fixy::session::SessionEvent;

    using persist_session_events_required_row = ::crucible::CipherSessionEventPersistenceRow;

    static_assert(sizeof(SessionEvent) == ::fixy::session::session_event_size && sizeof(SessionEvent) == 72,
                  "Cipher session-event persistence is pinned to the SessionEvent cold-tier wire size.");

    // The payload of a region.  A Ref is never null, so the payload holds the
    // region.  The empty payload comes from cipher::content_addressed_payload
    // with no value.
    [[nodiscard]] static ContentAddressedRegionPayload
    content_addressed(::fixy::Ref<const RegionNode, DagArena> region) noexcept {
        return cipher::content_addressed_payload<RegionNode, DagArena>(
            ContentAddressedRegionPayload::Value::some(region));
    }

    // The key of the root of a store in a root set: a root with each right of
    // a directory, because the store makes, lists, renames, removes and syncs
    // the entries beneath it.
    using RootKey = ::fixy::fs::RootKey<::fixy::fs::directory_rights>;

    // The context of the file calls of the store: the context of the
    // caller, narrowed to the row of the calls.  A context that fits the
    // store has the capability Bg, Init or Test, so the context is one of
    // three types.  The members of src/Cipher.cpp take it, and each file
    // call there reads the context that the caller gave.
    using FileCtx =
        ::fixy::OneOf<::foundation::effects::Ctx<::foundation::effects::Bg, persist_session_events_required_row>,
                      ::foundation::effects::Ctx<::foundation::effects::Init, persist_session_events_required_row>,
                      ::foundation::effects::Ctx<::foundation::effects::Test, persist_session_events_required_row>>;

    // The reason that open gives no store.
    using OpenError = StoreOpenError;

    // The text of a reason, for a report to a person.
    [[nodiscard]] static ::fixy::TextView open_error_text(OpenError reason) noexcept;

    // The refusal of an open: its reason, for log_damaged the damage of the log, and
    // for log_of_another_version its version.  Only the store makes one, and only with
    // a damage it makes log_damaged.  An error of a Result holds at most 16 bytes, so
    // the class keeps the parts of the damage and not an Option of it.
    class [[nodiscard]] OpenRefusal {
    public:
        [[nodiscard]] constexpr OpenError reason() const noexcept { return reason_; }

        // The damage of the log, which opens open_past_damage, or no value for
        // each reason other than log_damaged.
        [[nodiscard]] constexpr ::fixy::Option<cipher::DamagedLog> damaged_log() const noexcept {
            if (reason_ != OpenError::log_damaged) return ::fixy::none;
            return ::fixy::some(cipher::DamagedLog{::fixy::fs::LogDamage{
                .log = log_, .offset = ::fixy::fs::FileOffset{::fixy::widen<std::int64_t>(detail_)}}});
        }

        // The version of the log for log_of_another_version, or no value for each
        // other reason.  This build reads the version kFramedLogVersion of
        // fixy/os/Fs.h alone.
        [[nodiscard]] constexpr ::fixy::Option<::fixy::fs::FramedLogVersion> log_version() const noexcept {
            if (reason_ != OpenError::log_of_another_version) return ::fixy::none;
            return ::fixy::some(::fixy::fs::FramedLogVersion{detail_});
        }

    private:
        friend class Cipher;

        constexpr explicit OpenRefusal(OpenError reason) noexcept : reason_{reason} {}

        // The refusal log_damaged of a log with the first damage damage.  The
        // open reads no log above MAX_LOG_BYTES, so 32 bits hold the offset of
        // each damage.
        constexpr explicit OpenRefusal(::fixy::fs::LogDamage damage) noexcept
            : log_{damage.log},
              detail_{::fixy::saturating_narrow<std::uint32_t>(damage.offset.raw())},
              reason_{OpenError::log_damaged} {}

        // The refusal log_of_another_version of a log with the version version.
        constexpr explicit OpenRefusal(::fixy::fs::FramedLogVersion version) noexcept
            : detail_{std::to_underlying(version)}, reason_{OpenError::log_of_another_version} {}

        ::fixy::fs::LogMark log_{};
        // The offset of the damage for log_damaged, or the version of the log for
        // log_of_another_version.
        std::uint32_t detail_ = 0;
        OpenError reason_ = OpenError::open_failed;
        std::uint8_t pad_after_reason_ = 0;
        std::uint16_t pad_to_end_ = 0;
    };

    // What the log of the commits lost, as the open found it.  The open
    // reports each part one time on the standard error, and this value tells
    // it to the caller.
    struct [[nodiscard]] LogLoss {
        // The bytes of a record at the end of the log that a stop of the host
        // cut in its append.  The next commit removes them.
        ::fixy::ByteCount cut_bytes{0};
        // The records of the log that the open skips, because they do not
        // parse or break the order of the commits.
        std::size_t skipped_records = 0;
        // The hash in HEAD, when no commit of the log has it.  HEAD gets a
        // hash only after the record of its commit is durable, so that commit
        // was on the disk, and the log lost it.
        ::fixy::Option<ContentHash> unlogged_head{};
        // The bytes of the damaged log that are in no whole record, so the new
        // log does not hold them.  They include the bytes of a cut last record,
        // because a last record that rotted can look like a cut one.  Only
        // open_past_damage gives them, and each other open gives zero.
        ::fixy::ByteCount damaged_bytes{0};
        // The places of the order of the commits before the last record that no
        // record of the log has: the upper limit of the count of the lost
        // commits before it.  A commit whose append failed takes a place too,
        // so a healthy store can have such a place, and only open_past_damage
        // reports the count.
        std::uint64_t missing_places = 0;
        // The upper limit of the count of the lost commits behind the last record
        // of the log: the most commits that the bytes there can hold, and at least
        // one for the bytes of a part of a record.  It holds for a log that kept its
        // size, and it does not count the zero_bytes.  Only open_past_damage gives it.
        std::uint64_t lost_behind_last = 0;
        // The zeros at the end of the damaged log.  A stop of the host leaves such
        // zeros behind the last record, and records that turned into zeros look the
        // same.  So a commit there is in no count.  Only open_past_damage gives it.
        ::fixy::ByteCount zero_bytes{0};
        // The records of the files log.damaged-* of the root whose commit this store
        // does not have.  A writer that takes no lock can add a commit to the damaged
        // log after the new log took its whole records.  Each open counts and names
        // them, until a person moves the file out of the root.
        std::size_t set_aside_commits = 0;
        // The files log.damaged-* that the open could not read, or one for a root that
        // it could not list.  A commit there is in no count.
        std::size_t unread_set_aside_logs = 0;
    };

    // What the open of this store found lost.  A commit does not change it.
    [[nodiscard]] LogLoss log_loss() const noexcept { return log_loss_; }

    // The reason that persist_session_events stores no batch.  Each value
    // is a condition that the store tests.
    enum class PersistRefusal : std::uint8_t {
        // The batch holds no event.
        empty_batch,
        // The batch holds more than MAX_SESSION_EVENT_BATCH_EVENTS events.
        batch_above_limit,
        // The federation entry of the batch does not encode.
        entry_encode_failed,
        // The directory of the session does not open, or its sync fails, or an earlier
        // sync of it failed in this process.
        session_directory_failed,
        // The store holds a batch file of the hash with different bytes.
        stored_batch_differs,
        // The write or the flush of the batch file fails.
        batch_write_failed,
        // The file system of the store has neither RENAME_NOREPLACE nor hard links,
        // so it has no call that keeps a batch file, and the persist writes nothing.
        no_keep_commit,
        // The append or the flush of the index line fails.
        index_append_failed,
        // A failed sync of the index of the session in this process poisoned
        // its file, so no append to it reports a durable line.
        index_poisoned,
        // The calling process is a child after a fork, and its parent owns the
        // store.  The persist writes nothing.
        forked_child,
        // The index of the session holds a damage and does not end with a
        // whole line, or its header is damaged.  The append cannot tell where
        // the next line starts, so it writes nothing.  The batch file is in
        // the store, and no line names it.
        index_damaged,
        // The index of the session has no room for one more line below
        // MAX_INDEX_BYTES.  A load reads no longer index, so the persist writes no
        // line.  The batch file is in the store, and no line names it.
        index_full,
    };

    // The text of a refusal, for a report to a person.
    [[nodiscard]] static ::fixy::TextView persist_refusal_text(PersistRefusal reason) noexcept;

    // The reason that persist_session_events gives no hash: a refusal of
    // the store, or the LoadError of a batch file that the store holds
    // under the hash and that does not read.
    using PersistError = ::fixy::OneOf<PersistRefusal, LoadError>;
    using PersistResult = ::fixy::Result<ContentHash, PersistError>;

    // The open call opens the root of the key key of the set roots, makes
    // its object directory, and reads HEAD and the log.  Its context must
    // admit IO and Block, and the read of the log takes the allocation
    // capability.  A root that the set holds no number of gives the reason
    // of the error of its slot.
    //
    // The owner of the store plans its root in the plan of the set, with
    // add_made of fixy/os/Fs.h.  So the mint of the set makes each missing
    // part of the root from /, and opens each part with O_NOFOLLOW: no part
    // of the path of the root is a link, and a link gives not_a_directory.
    // The open takes a duplicate of the number of the root, and a duplicate
    // of the proc root of the set (ProcRoot of fixy/os/Fs.h), beneath which
    // the commit of each durable file of the store links a file with no name
    // when the kernel refuses its descriptor.  So the store holds no borrow
    // of the set, and a proc root that did not open gives no_proc_root.
    // Each door under the root, which src/Cipher.cpp calls, resolves its path
    // beneath the root, and each open of a leaf folds in O_NOFOLLOW.
    //
    // The open refuses a root on a file system whose lock does not keep other
    // machines out (root_not_local).  With LockReach::stated_one_machine_and_mount,
    // the caller states that one machine opens the root, and that it does so
    // through one mount.  When that is false, two stores own the root at one time,
    // and each one can lose the commits of the other with no error.
    //
    // The return type is CipherOpenResult, below the class.  A Result checks
    // its payload type when a declaration names it, and the class is not
    // complete here, so the body gives the type.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[gnu::cold]] static auto open(CtxT const& ctx, ::foundation::effects::Alloc allocation,
                                   ::foundation::os::RootSetRef const& roots, RootKey key,
                                   ::fixy::fs::LockReach reach = ::fixy::fs::LockReach::local_file_system) {
        return open_after_(ctx, allocation, roots, key, reach,
                           [](Cipher&) noexcept -> ::fixy::Result<::fixy::Unit, OpenError> { return ::fixy::Unit{}; });
    }

    // Opens a store whose open gave log_damaged with the damage damaged_log.
    // Only the owner of the store calls it, and no open of the store does.  The
    // door keeps the damaged log whole under a second name, "log.damaged-", the
    // offset of the damage and a number, and it puts a new log with each whole
    // record before and behind the damage at the name of the log
    // (set_log_aside_at of fixy/os/DirectoryLock.h).  Then it opens the store as
    // open does, and log_loss() gives the damaged bytes, the missing places, and the
    // limit of the loss behind the last record.  It reports the second name and the
    // three counts one time on the standard error.  The commits of the damaged
    // records are gone from the new log, and their objects stay in the store.
    //
    // The door takes the lock of the root as open does, so beside an open store it
    // gives store_in_use and changes nothing.  Another log, and a log with another
    // first damage, give log_changed.  After log_changed_in_exchange, log is the new
    // log, and the next open passes.  Read the second file, which the door reports,
    // before you open the store again.
    //
    // Only the owner of the log or root can run the door, also when a shared group
    // may write the log.  Another user gets log_of_another_user, because a new log of
    // that user would lock the owner out.  An owner that is not in the group of the
    // log cannot give that group.  The new log then has no right for a group, and the
    // report names the group that lost it.
    //
    // A stop in the door leaves the damaged log or the whole new log at the name of
    // the log.  With the damaged log there, the next open gives log_damaged again, and
    // a file at a second name holds the whole records that the door read.  With the
    // new log there, the next open passes and reports no damage: its damaged_bytes is
    // zero, and only its missing_places and the file at the second name show the
    // damage.
    //
    // A commit of a writer that does not take the lock can stand in the file at the
    // second name alone.  Each open of the store reads the files log.damaged-* and
    // names each commit there that the store does not have (set_aside_commits of
    // log_loss()).  No open takes such a commit into the log.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[gnu::cold]] static auto open_past_damage(CtxT const& ctx, ::foundation::effects::Alloc allocation,
                                               ::foundation::os::RootSetRef const& roots, RootKey key,
                                               cipher::DamagedLog const& damaged_log,
                                               ::fixy::fs::LockReach reach = ::fixy::fs::LockReach::local_file_system) {
        return open_after_(ctx, allocation, roots, key, reach, [&](Cipher& cipher) noexcept {
            return cipher.set_log_aside_(file_ctx_(ctx), allocation, damaged_log);
        });
    }

    Cipher(const Cipher&) = delete("Cipher holds mutable log state; move instead");
    Cipher& operator=(const Cipher&) = delete("Cipher holds mutable log state; move instead");
    Cipher(Cipher&&) = default;
    Cipher& operator=(Cipher&&) = delete(
        "Cipher holds a write-once root and an append-only log.  An assignment would drop both; move-construct "
        "a new Cipher instead");

    using OpenView = ::crucible::CipherOpenView;

    // Every write through an open view writes object files and flushes them
    // to storage, so the view needs a context whose row admits IO and Block.
    // A hot foreground context holds neither and gets no view.
    using open_view_required_row = ::crucible::CipherSessionEventPersistenceRow;

    // The door gives the view on the erased identity through erase_brand.
    // The brand of mint_view names the door and not the caller.  The call of
    // mint_view names no template argument of the door, so each context and
    // each Cipher get the same brand (foundation/Brand.h, fact 2).  The rule
    // brand-escape refuses a fresh brand that leaves the door, and the
    // receivers of the view have their bodies in src/Cipher.cpp, so they take
    // the one view type.  A brand for each Cipher waits for the brand of an
    // arena or a store.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] OpenView mint_open_view(CtxT const&) const noexcept {
        return ::fixy::erase_brand(::fixy::mint_view<cipher_state::Open>(*this).expect("each Cipher is open"));
    }

    // Each Cipher is open: open gives a store only when its root opens, and
    // the constructor that takes the root is private.
    [[nodiscard]] friend constexpr bool view_ok(Cipher const&, std::type_identity<cipher_state::Open>) noexcept {
        return true;
    }

    // Writes the region to its object file, flushes it, and gives the stored
    // object, which record_event commits.  An object that the store holds
    // already gives it too, with no write.  A failure gives its reason.  A
    // region whose object no load would take, for its hash or for its size,
    // is such a failure, and the store writes no object for it.  The store
    // checks these two before a write alone, so an object that is there
    // costs no walk over the region.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] StoreResult store(CtxT const& ctx, OpenView const& view, ContentAddressedRegionPayload payload) {
        return store_(file_ctx_(ctx), view, payload);
    }

    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] ::fixy::wait::Block<StoreResult> store_pinned(CtxT const& ctx, OpenView const& view,
                                                                ContentAddressedRegionPayload payload) {
        return ::fixy::mint_band<::fixy::wait::Block<StoreResult>>(store(ctx, view, payload));
    }

    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] ::fixy::cipher_tier::Warm<StoreResult> publish_warm(CtxT const& ctx, OpenView const& view,
                                                                      ContentAddressedRegionPayload payload) {
        return ::fixy::mint_band<::fixy::cipher_tier::Warm<StoreResult>>(store(ctx, view, payload));
    }

    // The type declares Hot residency, but the store has no Hot tier, so the
    // result is tier_not_built.
    [[nodiscard]] ::fixy::cipher_tier::Hot<StoreResult> publish_hot(OpenView const&,
                                                                    ContentAddressedRegionPayload payload) noexcept;

    // The type declares Cold residency, but the store has no Cold tier, so the
    // result is tier_not_built.
    [[nodiscard]] ::fixy::cipher_tier::Cold<StoreResult> publish_cold(OpenView const&,
                                                                      ContentAddressedRegionPayload payload) noexcept;

    // A stored object of this store with the hash content_hash, which no store
    // wrote.  A test of the commits and of the log takes it, because it needs
    // many commits and no regions.  Only a context that owns Test gets it.
    template <typename CtxT>
        requires CtxFitsTestStoredObject<CtxT>
    [[nodiscard]] StoredObject mint_test_stored_object(CtxT const&, ContentHash content_hash) const noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(content_hash));
        return StoredObject{content_hash, open_id_, EntryOnDisk{}, EntryOnDisk{}};
    }

    // The commit_per_* family pairs a declared data lifetime with the
    // storage tier that matches it.  The rejection direction is the point:
    // a request-scoped value does not satisfy the fleet-scoped requirement,
    // so commit_per_fleet refuses it and request-scoped state cannot leak
    // into durable fleet-wide storage.

    template <typename W>
        requires cipher::LifetimePinnedRegion<W, ::fixy::Lifetime_v::PER_REQUEST>
    [[nodiscard]] ::fixy::cipher_tier::Hot<StoreResult> commit_per_request(OpenView const& view,
                                                                           W lifetime_pinned_region) noexcept {
        return publish_hot(view, content_addressed(std::move(lifetime_pinned_region).consume()));
    }

    template <typename CtxT, typename W>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
              && cipher::LifetimePinnedRegion<W, ::fixy::Lifetime_v::PER_PROGRAM>
    [[nodiscard]] ::fixy::cipher_tier::Warm<StoreResult> commit_per_program(CtxT const& ctx, OpenView const& view,
                                                                            W lifetime_pinned_region) {
        return publish_warm(ctx, view, content_addressed(std::move(lifetime_pinned_region).consume()));
    }

    template <typename W>
        requires cipher::LifetimePinnedRegion<W, ::fixy::Lifetime_v::PER_FLEET>
    [[nodiscard]] ::fixy::cipher_tier::Cold<StoreResult> commit_per_fleet(OpenView const& view,
                                                                          W lifetime_pinned_region) noexcept {
        return publish_cold(view, content_addressed(std::move(lifetime_pinned_region).consume()));
    }

    // Real regions sit at a megabyte or less.  The ceiling leaves room for
    // mixture-of-experts and long-horizon traces while rejecting a corrupt
    // or adversarial length that would make the loader allocate SIZE_MAX.
    static constexpr size_t MAX_OBJECT_BYTES = size_t{256} << 20;

    using ValidatedObjectSize = ::fixy::Refined<::fixy::bounded_above<MAX_OBJECT_BYTES>, size_t>;

    // True when a load takes a region with this count of ops and an image of this size: at
    // most CDAG_MAX_OPS ops (crucible/Serialize.h) and at most MAX_OBJECT_BYTES bytes.  The
    // store writes no other region, because a commit of it would give a head that no load
    // takes.
    [[nodiscard]] static bool is_loadable_size(::fixy::ElementCount ops, ::fixy::ByteCount image) noexcept;

    // The result of a load: the loaded region, or the reason that the store
    // gives no region of the hash.
    using LoadResult = ::fixy::Result<LoadedContentAddressedRegionPayload, LoadError>;

    // const even though it writes the resident cache: the cache is
    // process-local acceleration for the content-addressed quotient, not
    // durable Cipher state.  A hit materializes from bytes already seen
    // under this hash and touches no filesystem.  A refusal names its
    // reason: the none hash, an object file that does not open or has a
    // size that the load refuses, the first fault of the image, or a region
    // whose content hash is not the hash of its object.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] LoadResult load_content_addressed(CtxT const& ctx, OpenView const& view,
                                                    ::foundation::effects::Alloc a, ContentHash content_hash,
                                                    ::fixy::BumpArena<DagArena>& arena) const {
        return load_content_addressed_(file_ctx_(ctx), view, a, content_hash, arena);
    }

    // The context is what keeps a foreground caller out.  record_event
    // writes HEAD and appends to the log, so it needs IO and Block.  A
    // hot-path context holds neither, and performing file I/O there would
    // break replay determinism.  The row names the effects of the commit.
    using record_event_required_row =
        ::foundation::effects::Row<::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block>;

    // The asserts below pin the exact row contents.  Narrowing the alias to
    // Row<IO> would still compile and still reject an empty row, so it would
    // silently drop the Block half of the fence without these.
    static_assert(
        std::is_same_v<record_event_required_row, ::foundation::effects::Row<::foundation::effects::Effect::IO,
                                                                             ::foundation::effects::Effect::Block>>,
        "Cipher::record_event_required_row must be exactly Row<IO, Block>.  "
        "Adding or removing an atom changes the fence every call site "
        "depends on.");
    static_assert(::foundation::effects::row_size(^^record_event_required_row) == 2u,
                  "record_event_required_row must be exactly 2 atoms (IO + Block).");
    static_assert(::foundation::effects::row_contains(^^record_event_required_row, ::foundation::effects::Effect::IO),
                  "record_event_required_row must contain Effect::IO.  It is the "
                  "fence's reason for existence: HEAD and log file writes.");
    static_assert(::foundation::effects::row_contains(^^record_event_required_row,
                                                      ::foundation::effects::Effect::Block),
                  "record_event_required_row must contain Effect::Block.  File writes "
                  "block on the kernel.");
    static_assert(std::is_same_v<persist_session_events_required_row, record_event_required_row>,
                  "Session-event persistence uses the same IO+Block row fence "
                  "as Cipher::record_event.");

    // The largest step of a commit.  A step counts the regions of a run one
    // at a time, so a real run does not get near it.  The ceiling leaves room
    // for the step after the last commit, where a new run starts.  A log line
    // with a larger step is corrupt.
    static constexpr std::uint64_t MAX_COMMIT_STEP = (std::uint64_t{1} << 62U) - 1U;

    // The largest order of a commit.  Each commit takes one place of the
    // order, also a commit whose append fails, so a real store does not get
    // near it.  A log line with a larger order is corrupt, and the store
    // writes no such line.
    static constexpr std::uint64_t MAX_COMMIT_ORDER = (std::uint64_t{1} << 62U) - 1U;

    // The step of a commit that failed, or the reason that refused it.
    using CommitError = StoreCommitError;

    using CommitResult = ::fixy::Result<::fixy::Unit, CommitError>;

    // Appends the commit of object at step_id to the log, with the
    // next place of the count of the commits, and then writes HEAD.  The
    // steps of the log do not go down: a step below the last commit gives
    // step_order, and a step above MAX_COMMIT_STEP gives step_above_limit.
    // A second process can open a store of an earlier run, so these are
    // errors of the commit and not contracts.  The
    // commit reads no clock, because a clock time in the log makes two runs
    // of one computation write two logs.  So the gate asks only for the row
    // of the store, and the context needs no Nondet.
    //
    // The log append is the commit.  A failed append moves no head, in
    // memory or in HEAD, but it takes its place.  A log write that passed
    // before a failed flush can leave the record in the file, and a reopen
    // then reads that commit, so the next commit needs a place of its own.  A
    // failed HEAD write comes after a durable append, so the commit stands:
    // the head moves, and only HEAD lags the log.  Each failure gives the
    // step that failed.
    //
    // object comes from a store of this Cipher, so the head never names an
    // object that the store did not write.  An object of another store, or of
    // an earlier open of this root, gives object_of_another_store.  Its hash is
    // not zero, because the store refuses such a payload.  Zero is the sentinel
    // for "no content", and it would corrupt the binary search in hash_at_step.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] CommitResult record_event(CtxT const& ctx, OpenView const& view, StoredObject object,
                                            ::fixy::session::StepId step_id) {
        return advance_head(file_ctx_(ctx), view, object, step_id);
    }

    // A region and the step of its commit.
    struct RegionCommit {
        ContentAddressedRegionPayload payload;
        ::fixy::session::StepId step_id{std::uint64_t{0}};
    };

    using CommitRegionsResult = ::fixy::Result<::fixy::Unit, StoreRegionsStop>;

    // Stores each region and commits it at its step, in the order of commits.
    // The store then holds what a store() and a record_event() of each region,
    // one after the other, give it: the same objects, commits and places.  Only
    // the frames of the log differ.
    //
    // The writer sleeps for the disk less often.  The regions go in groups of at
    // most 64, and a group has these steps:
    //   1. The shard directories, and one sync of objects, which holds them.
    //   2. The images of all objects, each with its sync, in one wait
    //      (fixy/os/DurableBatch.h).
    //   3. The names of the objects.
    //   4. One sync for each different shard directory, in one wait.
    //   5. The record of the group in the log, with a line for each commit.
    // HEAD gets its new value one time, after the last group.  One region, and a
    // host that gives no io_uring, take the calls of store() for each object.
    //
    // A group holds two open files for each region while it waits.  It leaves the last
    // quarter of the open files of the process to the other threads, so near that limit the
    // groups are smaller.
    //
    // A failure ends the call at the region that failed.  The regions before it
    // have their commits, and no later region has one.  An object of a later
    // region can be in the store with no commit, as after a store() alone.  A stop
    // of the host leaves the commits of the first groups of the call, and each
    // commit in the log has its whole object.
    //
    // The images of a group hold at most 64 MiB, or one image.  Complexity:
    // linear in the bytes of the images.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] CommitRegionsResult commit_regions(CtxT const& ctx, OpenView const& view,
                                                     ::fixy::View<RegionCommit const> commits) {
        return commit_regions_(file_ctx_(ctx), view, commits);
    }

    // The steps of a log that one batch stores, from first to last, both
    // included.  The preset window holds each step of the log.
    struct SessionEventWindow {
        ::fixy::session::StepId first{std::uint64_t{0}};
        ::fixy::session::StepId last{::fixy::max_of<std::uint64_t>};
    };

    // Stores the events of a persisted log in the window, with the images of
    // their payloads, as one batch and indexes it, and gives the content hash
    // of the batch.  Only a recorder
    // that hashes by number writes a persisted log
    // (fixy/session/EventLog.h), so each stored hash reads numbers and no
    // name.  The Cipher takes no other log and no View of events.  A log has
    // one session and consecutive steps, so each batch does too.  A refused or
    // failed batch gives its reason.  A batch file of the hash that the store
    // holds already and that does not read gives the LoadError of its read.
    // The copy of the window and the encode of the batch take the allocation
    // capability.  Complexity: linear in the events of the log.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] PersistResult
    persist_session_events(CtxT const& ctx, OpenView const& view, ::foundation::effects::Alloc allocation,
                           ::fixy::session::PersistedSessionEventLog const& log, SessionEventWindow window = {}) {
        return persist_window_(file_ctx_(ctx), view, allocation, log, window);
    }
    template <typename CtxT, typename Events>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
                  && (!std::is_same_v<Events, ::fixy::session::PersistedSessionEventLog>)
    void persist_session_events(CtxT const&, OpenView const&, ::foundation::effects::Alloc, Events const&,
                                SessionEventWindow = {}) =
        delete("[Cipher_Takes_Only_A_Persisted_Log] the Cipher stores only a "
               "PersistedSessionEventLog, whose recorder hashes by number.  "
               "Record the session into a persisted log "
               "(mint_persisted_session_event_writer)");

    // Restores the events of one session from the step from_step on, in step
    // order, with the images of their payloads.  The result is a GaplessSession or a
    // PartialSession (crucible/cipher/SessionLoad.h), and each of the two holds the
    // restored log.
    //
    // The load takes the lines of the index in the order of their first steps, and not
    // in the order of the file.  So a batch that a writer stored again behind a later
    // one takes its place.  A step that two batches hold with the same event counts one
    // time.  The steps of a persisted log start at 1 and grow by one, so the load knows
    // each step that lacks before the last one that it found, also when the first batch
    // lacks.  It reports each run of such steps one time on the standard error.
    //
    // The bytes of a batch come from the disk, so a batch file that holds two
    // sessions, a gap in its steps, an image that does not fit its event, an image that
    // does not hash to the digest of its event, or an earlier format is a skip with its
    // LoadError, never an end of the process.  The load restores the events of a batch
    // only after each check of the batch.  A replay over the restored log hashes by
    // number, as the recorder of the log did.  The load takes the allocation capability
    // for the index and for the log.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] cipher::SessionLoad
    load_session_events(CtxT const& ctx, OpenView const& view, ::foundation::effects::Alloc a,
                        ::fixy::session::SessionTagId session,
                        ::fixy::session::StepId from_step = ::fixy::session::StepId{0}) const {
        return load_session_events_(file_ctx_(ctx), view, a, session, from_step);
    }

    [[nodiscard]] ContentHash hash_at_step(OpenView const&, ::fixy::session::StepId step_id) const;

    [[nodiscard]] ContentHash head() const { return head_; }
    [[nodiscard]] bool empty() const { return !head_; }

    // The step of the last commit of the log, or none when the log holds no
    // commit.  A run that opens the store of an earlier run starts its steps
    // after it, so its commits keep the order of the log.  The step is at
    // most MAX_COMMIT_STEP.
    [[nodiscard]] ::fixy::Option<::fixy::session::StepId> last_committed_step() const noexcept {
        if (log_.empty()) return ::fixy::none;
        return ::fixy::some(log_.back().step_id());
    }

    // The text of the root, a member of the store.  The deleted `const&&`
    // twin refuses a read of the root of a temporary store, because the
    // store releases that text at the end of the statement.
    [[nodiscard]] ::fixy::TextView root() const& noexcept { return root_.value().c_text().view(); }
    auto root() const&& = delete("a temporary store releases its root at the end of the statement. Read the root "
                                 "of a store that has a name");

    // The content hash that names a session-event batch and its index
    // line.  Anyone who writes the store can compute it, so it proves
    // only which bytes a batch holds, and the loader checks each record
    // after it.  Complexity: linear in the payload size.
    [[nodiscard]] static ContentHash session_event_batch_hash(::fixy::View<std::byte const> bytes) noexcept;

    // The federation key in the header of a session-event batch: the keyed
    // hash of the payload under the key of the batches.  That key is a
    // constant of the store and names no secret.  It keeps a batch apart
    // from each other kind of entry, so an entry of another kind does not
    // load as a batch.  Complexity: linear in the payload size.
    [[nodiscard]] static cipher::federation::FederationKey
    session_event_batch_key(::fixy::View<std::byte const> bytes) noexcept;

    // The payload of a session-event batch: a header of the magic word, the
    // format version, the count of the images and their count of bytes, then
    // the record of each event, then the images of the events in their order.
    // An event of a send or a receive names its image by its place in the log
    // of the record and by its length, and the images of the batch are the
    // images of those events, each after the one before.  The persist of a
    // window gives the images, and a test gives the bytes of a batch that a
    // writer other than the Cipher stores.  Each event goes through its own
    // encoder, which is the one route from an event to bytes.  Complexity:
    // linear in the events and the bytes of the images.
    [[nodiscard]] static ::fixy::HeapArray<std::byte>
    encode_session_event_batch(::foundation::effects::Alloc allocation, ::fixy::View<SessionEvent const> events,
                               ::fixy::View<std::byte const> images) noexcept;

private:
    using LogEntry = ::fixy::session::SessionEvent;

    static_assert(sizeof(LogEntry) == 72);

    struct CachedObjectBytes {
        ContentHash hash;
        ::fixy::HeapArray<std::byte, ::fixy::WithHolder> bytes{};
    };

    static constexpr size_t MAX_RESIDENT_CACHE_BYTES = size_t{8} << 20;
    static constexpr size_t MAX_RESIDENT_CACHE_ENTRIES = 64;
    static constexpr size_t MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES = size_t{64} << 20;
    static constexpr size_t MAX_SESSION_EVENT_BATCH_EVENTS =
        MAX_SESSION_EVENT_BATCH_PAYLOAD_BYTES / sizeof(SessionEvent);

    // The lock of the root: no other store is open on it while this one lives.
    // The first member ends last, so each other member ends under the lock.
    ::fixy::fs::DirectoryLock root_lock_;
    // The path of the root.  The constructor sets it, after the root
    // directory opened.  The bound of the root is the bound of the path, so
    // the path of the root is a copy of the path.
    ::fixy::Tagged<RootPath, ::fixy::tags::source::Durable> root_;
    // The directory handle of the Cipher root.  Every helper that touches
    // the on-disk tree opens relative to this handle with O_NOFOLLOW, which
    // buys three properties:
    //
    //   (1) The root itself cannot be a symlink.  The dirfd open uses
    //       O_NOFOLLOW and fails with ELOOP.
    //
    //   (2) The root survives a rename underneath us.  The dirfd keeps
    //       referring to the original inode even if the path moves.
    //
    //   (3) The leaf component of any helper-relative open cannot be a
    //       symlink, so a substituted HEAD, log, index or object file
    //       fails with ELOOP instead of redirecting the write.
    //
    // O_NOFOLLOW inspects only the trailing pathname component.  Each door
    // under the dirfd also resolves its path beneath the root, so a
    // symbolic link in an intermediate directory, an absolute path or a
    // ".." part cannot take the path out of the root.  A link that stays
    // inside the root is followed.  Substituting an intermediate directory
    // with such a link needs write access to the Cipher root, which is
    // outside the threat model: whoever owns this dirfd also owns the
    // root's permissions.
    ::fixy::fs::DirectoryHandle root_directory_{};
    // The duplicate of the proc root of the set of the root.  The commit of
    // each durable file of the store links a file with no name through its
    // magic link beneath it when the kernel refuses the descriptor.
    ::fixy::fs::ProcRoot proc_root_;
    // The id of this open, which each StoredObject of this store holds.
    StoreOpenId open_id_{};
    // The proof of the entry of objects in the root (make_objects_directory_).
    ::fixy::Option<EntryOnDisk> objects_entry_{};
    // True after put_file_ removed the files of earlier owners that stopped.
    bool has_removed_left_names_ = false;
    ContentHash head_{};
    // What the open found that the log lost.  Only the open writes it.
    LogLoss log_loss_{};

    ::fixy::OrderedAppendOnly<LogEntry, ::fixy::session::StepIdKeyFn> log_ =
        ::fixy::mint_ordered_append_only<LogEntry, ::fixy::session::StepIdKeyFn>();
    // The place of the last commit that the store wrote or read: zero
    // before the first commit, and at most MAX_COMMIT_ORDER.  Each commit
    // takes the next place, and the open continues from the place of the
    // last line of the log that it takes.
    ::fixy::Monotonic<std::uint64_t> commits_ = ::fixy::mint_monotonic<std::uint64_t>(0);
    // The entries in the order of use, least recent first.  The capacity is
    // the entry limit, so the cache holds its slots in the Cipher and a
    // push never grows a buffer.
    mutable ::fixy::FixedList<CachedObjectBytes, MAX_RESIDENT_CACHE_ENTRIES> resident_cache_{};
    mutable size_t resident_cache_bytes_ = 0;
    // The allocation capability that the constructor received.  The image of
    // a store and the copies of the resident cache allocate only through it.
    // It has no initializer, because an allocation tag has no public default
    // constructor, and the one constructor sets it.
    [[no_unique_address]] ::foundation::effects::Alloc allocation_;

    [[nodiscard]] static constexpr bool commits_head_(const LogEntry& entry) noexcept {
        return ::fixy::session::session_op_commits_cipher_head(entry.op());
    }

    [[nodiscard]] static constexpr ContentHash committed_hash_(const LogEntry& entry) noexcept {
        return ContentHash{entry.cipher_content().raw()};
    }

    [[nodiscard]] ContentHash latest_committed_head() const noexcept;

    // True when a commit of the log has the hash content_hash.  The search
    // starts at the last commit, which HEAD names in a store with no failed
    // write of HEAD.  Complexity: linear in the commits after the one that it
    // finds.
    [[nodiscard]] bool holds_commit_of_(ContentHash content_hash) const noexcept;

    // True when the log has the commit of content_hash at step with the place order.
    // The places of the log grow.  Complexity: logarithmic in the commits.
    [[nodiscard]] bool holds_commit_at_(::fixy::session::StepId step, ContentHash content_hash,
                                        ::fixy::session::CipherEventOrder order) const noexcept;

    // Names each commit of the files log.damaged-* that the log does not have, and
    // puts the two counts of these files into log_loss_.  A host with no memory for the
    // listing or for a file gives OpenError::no_memory.  Complexity: one listing of
    // the root, and one read of each such file.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, OpenRefusal>
    find_set_aside_commits_(FileCtx const& file_ctx, ::foundation::effects::Alloc allocation);

    // Reports each part of log_loss_ one time on the standard error.
    void report_log_loss_() const noexcept;

    // The context of a caller as a FileCtx.  The gate of the caller admits
    // IO and Block, so the narrow keeps the capability of the context.
    template <typename CtxT>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[nodiscard]] static FileCtx file_ctx_(CtxT const& ctx) noexcept {
        return ctx.template in_row<persist_session_events_required_row>();
    }

    [[nodiscard]] StoreResult store_(FileCtx const& file_ctx, OpenView const&, ContentAddressedRegionPayload payload);

    [[nodiscard]] LoadResult load_content_addressed_(FileCtx const& file_ctx, OpenView const&,
                                                     ::foundation::effects::Alloc a, ContentHash content_hash,
                                                     ::fixy::BumpArena<DagArena>& arena) const;

    [[nodiscard]] cipher::SessionLoad load_session_events_(FileCtx const& file_ctx, OpenView const&,
                                                           ::foundation::effects::Alloc allocation,
                                                           ::fixy::session::SessionTagId session,
                                                           ::fixy::session::StepId from_step) const;

    // Restores the events of load_session_events_ into log, puts each run of missing
    // steps into gaps, and gives the account.
    [[nodiscard]] cipher::SessionLoadAccount fill_session_log_(FileCtx const& file_ctx,
                                                               ::foundation::effects::Alloc allocation,
                                                               ::fixy::session::RestoredSessionEventLog& log,
                                                               ::fixy::session::StepId from_step,
                                                               ::fixy::SegmentList<cipher::StepRange>& gaps) const;

    // Puts content at name under dir with the commit Commit, as replace_file_at of
    // fixy/os/Fs.h does.  Each batch and HEAD of the store goes through it, and each
    // object that the store does not write in a group (store_group_).
    template <class Commit, class Ctx, class Content>
    [[nodiscard]] ::fixy::Result<::fixy::fs::DurableCommitted<Commit>, ::fixy::fs::DurableFault>
    put_file_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name, Content content) noexcept;

    // The proof of the entry of a file that the store committed: no value for an entry of
    // another writer, which the commit kept.
    [[nodiscard]] static ::fixy::Option<EntryOnDisk> proof_of_(::fixy::fs::ReplaceOutcome placed) noexcept;

    // put_file_ with the proof of the entry.  No value: the commit kept the entry of
    // another writer.
    template <class Commit, class Ctx, class Content>
    [[nodiscard]] ::fixy::Result<::fixy::Option<EntryOnDisk>, ::fixy::fs::DurableFault>
    put_entry_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name, Content content) noexcept;

    // Syncs dir, and gives the proof of each entry that it has.  directory_poisoned: an
    // earlier sync of dir failed in this process.  directory_failed: this one fails.
    template <class Ctx>
    [[nodiscard]] static ::fixy::Result<EntryOnDisk, StoreError>
    sync_entries_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir) noexcept;

    // A directory of the store with the proof of its own entry.
    struct DurableDirectory {
        ::fixy::fs::DirectoryHandle handle{};
        EntryOnDisk entry;
    };

    // Makes the directory name under dir when it is missing, syncs dir, and opens the
    // directory.  The sync runs also when the directory is there, because the process that
    // made it can have ended before its own sync.
    template <class Ctx>
    [[nodiscard]] static ::fixy::Result<DurableDirectory, StoreError>
    open_durable_directory_(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& dir, ::fixy::CText name) noexcept;

    // Makes the directory objects when it is missing, and syncs the root, one time for this
    // store: the open does it, and after a failure each store of an object tries again.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, StoreError> make_objects_directory_(FileCtx const& file_ctx) noexcept;

    // Removes the files that earlier owners left under exclusive names, one time for
    // this store.  Each write calls it after its files ended, and has_exclusive_name
    // tells that a file had such a name, as on a file system with no O_TMPFILE.
    //
    // The store holds the lock of its root from its open to its end, so each other
    // owner ended.  The remove would take the name of an open file of this store too,
    // so no such file may be open.  A left file hides no commit, so an error of the
    // remove is no error of the write, and the next owner that writes tries it again.
    template <class Ctx>
    void remove_left_names_once_(Ctx const& ctx, bool has_exclusive_name) noexcept;

    // The commit that record_event starts: one record of the log, and HEAD.
    [[nodiscard]] CommitResult advance_head(FileCtx const& file_ctx, OpenView const&, StoredObject object,
                                            ::fixy::session::StepId step_id);

    // The objects of the first regions of a group, in order.  stop is the reason that the
    // next region has none.
    struct StoredGroup {
        ::fixy::FixedList<StoredObject, detail_store::kGroupRegions> objects{};
        ::fixy::Option<StoreError> stop{};
    };

    // The body of commit_regions.
    [[nodiscard]] CommitRegionsResult commit_regions_(FileCtx const& file_ctx, OpenView const& view,
                                                      ::fixy::View<RegionCommit const> commits);

    // Stores the objects of the first regions of commits with one wait for each
    // slow step (commit_regions), at least one of them when nothing fails.
    [[nodiscard]] StoredGroup store_group_(FileCtx const& file_ctx, OpenView const& view,
                                           ::fixy::View<RegionCommit const> commits);

    // Stores the objects of commits one after the other.
    [[nodiscard]] StoredGroup store_in_turn_(FileCtx const& file_ctx, OpenView const& view,
                                             ::fixy::View<RegionCommit const> commits);

    // The commits that a call of append_commits_ put on the disk: the first count
    // ones.  stop is the reason that the next one is not there.
    struct AppendedCommits {
        std::size_t count = 0;
        ::fixy::Option<CommitError> stop{};
    };

    // A commit whose object is on the disk.
    struct StoredCommit {
        StoredObject object;
        ::fixy::session::StepId step_id{std::uint64_t{0}};
    };

    // Appends one record to the log with a line for each commit, in order, and
    // moves the head in memory to the last one.  Each append to the log of the
    // commits goes through it.  A stop of the host leaves the lines of all commits
    // or of none.  A commit takes the next place of commits_, and the event in
    // memory and the line of the log each hold that place.  A commit whose append
    // fails keeps its place.  A commit that the store refuses ends the list, and
    // the ones before it get their record.  commits has at most 64 commits.
    [[nodiscard]] AppendedCommits append_commits_(FileCtx const& file_ctx, ::fixy::View<StoredCommit const> commits);

    // Puts the head of the memory into HEAD.  False for a write that fails.
    [[nodiscard]] bool write_head_(FileCtx const& file_ctx);

    [[nodiscard]] PersistResult persist_session_events_(FileCtx const& file_ctx, OpenView const&,
                                                        ::foundation::effects::Alloc allocation,
                                                        ::fixy::View<SessionEvent const> events,
                                                        ::fixy::View<std::byte const> images);

    // The events of the log in the window and the images of their payloads,
    // copied into two arrays, and the store of the two as one batch.
    [[nodiscard]] PersistResult persist_window_(FileCtx const& file_ctx, OpenView const& view,
                                                ::foundation::effects::Alloc allocation,
                                                ::fixy::session::PersistedSessionEventLog const& log,
                                                SessionEventWindow window);

    // The head hash that the text of a HEAD file names, or none when the
    // text before its first newline is no hexadecimal number.
    [[nodiscard]] static ::fixy::Option<ContentHash> parse_head_(::fixy::TextView text) noexcept;

    // The bytes of the cached image of hash, or no bytes.  The View borrows
    // the cache until the next remember_cached_bytes.
    [[nodiscard]] ::fixy::View<const std::byte> cached_bytes(ContentHash hash) const noexcept;

    void remember_cached_bytes(ContentHash hash, ::fixy::View<const std::byte> bytes) const;

    // The store on a root directory that opened, at the canonical path root
    // of its set, with the duplicate proc_root of the proc root of the set.
    // Only open calls it, so each Cipher has a root.  A root of a set holds
    // at most kRootPathBytes characters, which RootPath holds.
    Cipher(::foundation::effects::Alloc allocation, ::fixy::fs::DirectoryLock&& root_lock,
           ::foundation::os::AbsoluteCText root, ::fixy::fs::DirectoryHandle&& root_directory,
           ::fixy::fs::ProcRoot&& proc_root) noexcept
        : root_lock_{std::move(root_lock)},
          root_{::fixy::mint_tagged<::fixy::tags::source::Durable>(
              RootPath::copy_of(root).expect("a root of a set fits the bound of the root of a store"))},
          root_directory_{std::move(root_directory)},
          proc_root_{std::move(proc_root)},
          allocation_{allocation} {}

    // The duplicate of the number of the root of key in roots, with each
    // right of a directory, or the reason of the error of its slot.
    [[nodiscard]] static ::fixy::Result<::fixy::fs::DirectoryHandle, OpenError>
    open_root_directory_(FileCtx const& file_ctx, ::foundation::os::RootSetRef const& roots, RootKey key);

    // The lock of the root directory, which the open takes before it reads a
    // file of the store, or the reason that the store does not get it.
    [[nodiscard]] static ::fixy::Result<::fixy::fs::DirectoryLock, OpenError>
    lock_root_(FileCtx const& file_ctx, ::fixy::fs::DirectoryHandle const& directory, ::fixy::fs::LockReach reach);

    // The duplicate of the proc root of roots, or no_proc_root when the proc
    // root of the set did not open.
    [[nodiscard]] static ::fixy::Result<::fixy::fs::ProcRoot, OpenError>
    open_proc_root_(FileCtx const& file_ctx, ::foundation::os::RootSetRef const& roots);

    // The open of the root of key in roots: the store on its directory, then
    // prepare on that store, and then the read of its log and of HEAD.
    template <typename CtxT, typename Prepare>
        requires ::crucible::CtxFitsCipherPersistence<CtxT>
    [[gnu::cold]] static auto open_after_(CtxT const& ctx, ::foundation::effects::Alloc allocation,
                                          ::foundation::os::RootSetRef const& roots, RootKey key,
                                          ::fixy::fs::LockReach reach, Prepare const& prepare) {
        using Opened = ::fixy::Result<Cipher, OpenRefusal>;
        const auto refuse = [](OpenError reason) noexcept { return OpenRefusal{reason}; };
        return open_root_directory_(file_ctx_(ctx), roots, key)
            .match(
                [&](::fixy::fs::DirectoryHandle directory) -> Opened {
                    CRUCIBLE_TRY(lock, lock_root_(file_ctx_(ctx), directory, reach).map_err(refuse));
                    CRUCIBLE_TRY(proc_root, open_proc_root_(file_ctx_(ctx), roots).map_err(refuse));
                    Cipher c{allocation, std::move(lock), roots.path_of(key.slot()), std::move(directory),
                             std::move(proc_root)};
                    CRUCIBLE_TRY(_, prepare(c).map_err(refuse));
                    CRUCIBLE_TRY(_, c.read_root_state_(file_ctx_(ctx), allocation));
                    return c;
                },
                [&refuse](OpenError reason) -> Opened { return ::fixy::err(refuse(reason)); });
    }

    // Sets the log aside for open_past_damage, and puts the damaged bytes into
    // log_loss_.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, OpenError> set_log_aside_(FileCtx const& file_ctx,
                                                                         ::foundation::effects::Alloc allocation,
                                                                         cipher::DamagedLog const& damaged_log);

    // Makes the object directory under the root, and reads the log and HEAD.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, OpenRefusal> read_root_state_(FileCtx const& file_ctx,
                                                                             ::foundation::effects::Alloc allocation);

    // The log is a file, so it is data from outside the process, and this
    // load is its one check.  The payload of a frame of the framed log of
    // fixy/os/Fs.h has one line, or a newline between two lines, and at most 64
    // lines.  Malformed lines are skipped rather than fatal.  A torn last frame (a
    // stop of the host cut its append) leaves the in-memory state as the lines
    // before it, and log_loss_ takes the count of its bytes and of the skipped
    // lines.  A line whose step is above MAX_COMMIT_STEP, whose order is above
    // MAX_COMMIT_ORDER, or whose hash is zero, is corrupt.  The steps and the
    // places of the commits only grow, so a line whose step goes back, or whose
    // place does not grow, is a corrupt line too.  The load reports each line
    // that it skips on the standard error, with the number of the line and the
    // reason.  A missing log is the empty log of a new store.  A read that does not give each frame of the log gives
    // OpenError::no_memory when the host refused memory, and else (a read error, or
    // more than MAX_LOG_BYTES) OpenError::log_unreadable, so the open never takes a
    // part of the log.
    // A log with no header of a framed log and no whole record gives
    // OpenError::log_not_framed, a log of an earlier or a later version gives
    // OpenError::log_of_another_version with that version, and a damage of a framed
    // log gives OpenError::log_damaged with its offset.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, OpenRefusal> load_log(FileCtx const& file_ctx,
                                                                     ::foundation::effects::Alloc allocation);
};

// The result of Cipher::open and of Cipher::open_past_damage: an open store, or
// the refusal of the open.
using CipherOpenResult = ::fixy::Result<Cipher, Cipher::OpenRefusal>;

// Type-level witness that a caller validated a head hash at its source.
// Zero is the sentinel for "no commit yet", so a zero head is
// indistinguishable from a step before the first commit and corrupts the
// binary search in hash_at_step.
//
// This catches the value where it is produced.  A commit takes a StoredObject,
// and the store makes none for the none hash.
using ValidCipherHead = ::fixy::Refined<::fixy::non_zero, ContentHash>;

[[nodiscard, gnu::pure]] inline constexpr ContentHash make_cipher_head(ValidCipherHead raw) noexcept {
    return raw.value();
}

}  // namespace crucible
