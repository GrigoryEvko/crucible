// The commit of many regions to the store in one call (Cipher::commit_regions of
// crucible/Cipher.h).  The regions go in groups, and a group writes its objects with one
// wait for each slow step (fixy/os/DurableBatch.h).  src/Cipher.cpp holds the store of one
// region and the log.

#include "CipherObjects.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/cipher/StoreError.h>
#include <fixy/Core.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace {

using detail_store::EntryCommit;
using detail_store::kGroupRegions;
using detail_store::LeafName;
using detail_store::open_level_;
using detail_store::ShardName;
using detail_store::store_error_of_;
using detail_store::with_file_ctx_;

// The most bytes of the images of a group with more than one image.
constexpr std::size_t kGroupImageBytes = std::size_t{64} << 20;

using GroupEngine = ::fixy::atom::io::engine<::fixy::io::engine::IoUring>;
using GroupEntries = ::fixy::atom::io::sq_entries<std::uint32_t{kGroupRegions}>;
using GroupIssuer = ::fixy::atom::io::ring_flag<::fixy::io::ring_flag::SingleIssuer>;
using GroupTaskrun = ::fixy::atom::io::ring_flag<::fixy::io::ring_flag::DeferTaskrun>;

// The new objects of a group: the files that the disk does not have yet, their images and
// their names.  The three lists have one order.
using GroupFiles = ::fixy::fs::OpenFiles<EntryCommit, kGroupRegions>;
using GroupImages = ::fixy::FixedList<::fixy::HeapArray<std::byte>, kGroupRegions>;
using GroupLeaves = ::fixy::FixedList<LeafName, kGroupRegions>;

// How each file of a group ended, in the same order.
using GroupEnds = ::fixy::fs::CommittedFiles<EntryCommit, kGroupRegions>;

// The regions of a group whose object is a file of the group.
using NewObjects = ::fixy::BitSet<kGroupRegions>;

// What a group is before its regions are settled: how many of the first regions it has, which
// of them have a file, the images and the ends of the files, and true when a file had an
// exclusive name.
using WrittenGroup = ::fixy::Record<std::size_t, NewObjects, GroupImages, GroupEnds, bool>;

// What add_object did with a region.
enum class AddedObject : std::uint8_t {
    // The group has the file of the object.
    opened,
    // The group has the file of the object, and it is the last one that leaves the rest of the
    // process enough descriptors.
    opened_last,
    // The store has an entry at the name of the object.  The group does nothing with it.
    present,
    // The image of the object is past the bound of the group.
    no_room,
};

// Puts the object of the next region of a group behind the ones before it, or its reason into
// stop.
void take_stored(::fixy::FixedList<StoredObject, kGroupRegions>& objects, ::fixy::Option<StoreError>& stop,
                 StoreResult next) noexcept {
    std::move(next).match(
        [&objects](StoredObject object) noexcept {
            static_cast<void>(objects.append(object).expect("a group has room for each of its objects"));
        },
        [&stop](StoreError reason) noexcept { stop = ::fixy::some(reason); });
}

// The index of a region in its group.
[[nodiscard]] ::fixy::Index<kGroupRegions> index_of(std::size_t place) noexcept {
    return ::fixy::Index<kGroupRegions>::check(place).expect("a group has at most 64 regions");
}

// True when an image of image_bytes bytes goes into the group with images.
[[nodiscard]] bool has_room_for(GroupImages const& images, std::size_t image_bytes) noexcept {
    std::size_t held = 0;
    for (::fixy::HeapArray<std::byte> const& image : images)
        held += image.size();
    return held == 0 || (held <= kGroupImageBytes && image_bytes <= kGroupImageBytes - held);
}

// The bound of the numbers of the descriptors of a group: the last quarter of the numbers
// below the limit of the process stays free for its other threads while the group waits.
template <class Ctx>
[[nodiscard]] ::fixy::ElementCount descriptor_bound(Ctx const& ctx) noexcept {
    return ::fixy::fs::open_file_limit(ctx).match(
        [](::fixy::ElementCount limit) noexcept { return ::fixy::ElementCount{limit.raw() - limit.raw() / 4}; },
        [](::foundation::os::Errno) noexcept { return ::fixy::ElementCount{::fixy::max_of<std::size_t>}; });
}

// Opens the file of the object of payload in its shard under objects_dir, and adds it to the
// group with its image.  Complexity: linear in the image and in the files of the group.
template <class Ctx>
[[nodiscard]] ::fixy::Result<AddedObject, StoreError>
add_object(Ctx const& ctx, ::foundation::effects::Alloc allocation, ::fixy::fs::ProcRootRef proc,
           ::fixy::fs::DirectoryHandle const& objects_dir, ::fixy::ElementCount bound,
           Cipher::ContentAddressedRegionPayload payload, GroupImages& images, GroupLeaves& leaves,
           GroupFiles& files) noexcept {
    CRUCIBLE_LET_ELSE(held, payload.get(), ::fixy::err(StoreError::no_payload));
    const std::uint64_t hash = held->content_hash.raw();
    if (hash == 0) return ::fixy::err(StoreError::no_payload);
    const ShardName shard = detail_store::object_shard_(hash);
    const LeafName leaf = detail_store::object_leaf_(hash);
    const ::fixy::fs::DirectoryHandle shard_dir = open_level_(ctx, objects_dir, shard.c_text());
    if (!shard_dir.is_open()) return ::fixy::err(StoreError::directory_failed);
    if (::fixy::fs::has_entry_at(ctx, shard_dir.ref(), leaf.c_text()).value_or(false)) return AddedObject::present;
    CRUCIBLE_TRY(image, detail_store::loadable_image_(allocation, *held));
    if (!has_room_for(images, image.size())) return AddedObject::no_room;
    CRUCIBLE_TRY(file,
                 ::fixy::fs::mint_durable_file_at<EntryCommit>(ctx, proc, shard_dir.ref()).map_err(store_error_of_));
    const bool has_spare = ::fixy::fs::has_numbers_below(file, bound);
    static_cast<void>(files.append(std::move(file)).expect("a group has room for each of its files"));
    static_cast<void>(images.append(std::move(image)).expect("a group has room for each of its images"));
    static_cast<void>(leaves.append(leaf).expect("a group has room for each of its names"));
    return has_spare ? AddedObject::opened : AddedObject::opened_last;
}

// Makes the shard directory of each region of commits under objects_dir, with no sync.
template <class Ctx>
void make_shards(Ctx const& ctx, ::fixy::fs::DirectoryHandle const& objects_dir,
                 ::fixy::View<Cipher::RegionCommit const> commits) noexcept {
    if (!objects_dir.is_open()) return;
    for (Cipher::RegionCommit const& commit : commits) {
        for (const auto region : commit.payload.get()) {
            const ShardName shard = detail_store::object_shard_(region->content_hash.raw());
            static_cast<void>(::fixy::fs::make_directory_at(ctx, objects_dir.ref(), shard.c_text()).is_ok());
        }
    }
}

// Writes the new objects of the first regions of commits into their shards under objects_dir,
// with one wait for the bytes of all objects and one for the entries of all shards.  commits
// has at most one region for each entry of ring.
template <class Ring, class Ctx>
[[nodiscard]] WrittenGroup write_group(Ctx const& ctx, ::foundation::effects::Alloc allocation,
                                       ::fixy::fs::ProcRootRef proc, ::fixy::fs::DirectoryHandle const& objects_dir,
                                       ::fixy::View<Cipher::RegionCommit const> commits,
                                       ::fixy::Linear<Ring> ring) noexcept {
    namespace fs = ::fixy::fs;
    // The group has the regions before the first one whose object does not open, and the next
    // group starts with that one.  A group has two descriptors for each region, so a process
    // near its limit of open files gets smaller groups and no failure.
    const ::fixy::ElementCount bound = descriptor_bound(ctx);
    GroupFiles files{};
    GroupImages images{};
    GroupLeaves leaves{};
    NewObjects is_new{};
    std::size_t count = 0;
    bool is_last = false;
    for (Cipher::RegionCommit const& commit : commits) {
        if (is_last) break;
        const ::fixy::Result<AddedObject, StoreError> added =
            add_object(ctx, allocation, proc, objects_dir, bound, commit.payload, images, leaves, files);
        if (!added.is_ok_and([](AddedObject what) { return what != AddedObject::no_room; })) break;
        is_last = added.is_ok_and([](AddedObject what) { return what == AddedObject::opened_last; });
        if (added.is_ok_and([](AddedObject what) { return what != AddedObject::present; })) is_new.set(index_of(count));
        ++count;
    }

    bool has_exclusive_name = false;
    for (auto const& file : files)
        has_exclusive_name = has_exclusive_name || file.has_exclusive_name();
    auto [ends, ring_back] = fs::commit_each_at(
        ctx, proc, std::move(ring), std::move(files),
        [&images](std::size_t place) noexcept {
            return ::fixy::View<std::byte const>{images.get(place).expect("each file has its image")->view()};
        },
        [&leaves](std::size_t place) noexcept { return leaves.get(place).expect("each file has its name")->c_text(); });
    static_cast<void>(std::move(ring_back).consume());
    return WrittenGroup{count, std::move(is_new), std::move(images), std::move(ends), std::move(has_exclusive_name)};
}

}  // namespace

Cipher::StoredGroup Cipher::store_in_turn_(FileCtx const& file_ctx, OpenView const& view,
                                           ::fixy::View<RegionCommit const> commits) {
    StoredGroup stored{};
    for (RegionCommit const& commit : commits) {
        if (stored.stop.is_some()) break;
        take_stored(stored.objects, stored.stop, store_(file_ctx, view, commit.payload));
    }
    return stored;
}

Cipher::StoredGroup Cipher::store_group_(FileCtx const& file_ctx, OpenView const& view,
                                         ::fixy::View<RegionCommit const> commits) {
    const ::fixy::View<RegionCommit const> group =
        commits.window(0, ::fixy::min(commits.size(), kGroupRegions)).expect("a group is a part of its call");
    // A child after a fork owns no store, and store() gives its reason.
    if (group.size() == 1 || !root_lock_.is_of_this_process()) return store_in_turn_(file_ctx, view, group);
    StoredGroup stored{};
    stored.stop = make_objects_directory_(file_ctx).err();
    if (stored.stop.is_some()) return stored;

    // Make each shard directory, and then sync the directory of the shards one time.  The sync
    // puts each new shard on the disk, and also one whose maker ended before its sync.  Its
    // error ends the group: a second sync could pass, and it would prove no shard.
    using Written = ::fixy::Result<::fixy::Record<EntryOnDisk, WrittenGroup>, StoreError>;
    using MaybeWritten = ::fixy::Option<Written>;
    MaybeWritten maybe = with_file_ctx_(file_ctx, [&](auto const& ctx) -> MaybeWritten {
        return ::fixy::io::mint_io_uring_ring<GroupEngine, GroupEntries, GroupIssuer, GroupTaskrun>(ctx).match(
            [&](auto ring) {
                const ::fixy::fs::DirectoryHandle objects_dir = open_level_(ctx, root_directory_, "objects");
                make_shards(ctx, objects_dir, group);
                ::fixy::Result<EntryOnDisk, StoreError> shards = sync_entries_(ctx, objects_dir);
                if (shards.is_err()) {
                    static_cast<void>(std::move(ring).consume());
                    return MaybeWritten::some(
                        ::fixy::err(std::move(shards).err().value_or(StoreError::directory_failed)));
                }
                return MaybeWritten::some(::fixy::Record<EntryOnDisk, WrittenGroup>{
                    std::move(shards).expect("the test for a reason returned"),
                    write_group(ctx, allocation_, proc_root_.ref(), objects_dir, group, std::move(ring))});
            },
            [](::foundation::os::Errno) { return MaybeWritten{::fixy::none}; });
    });
    if (maybe.is_none()) return store_in_turn_(file_ctx, view, group);
    Written written = std::move(maybe).expect("the test for no ring returned");
    if (written.is_err()) {
        stored.stop = std::move(written).err();
        return stored;
    }
    auto [shards, written_group] = std::move(written).expect("the test for a stop returned");
    auto [count, is_new, images, ends, has_exclusive_name] = std::move(written_group);
    with_file_ctx_(file_ctx, [&](auto const& ctx) { remove_left_names_once_(ctx, has_exclusive_name); });
    // The first object does not open.  store() needs fewer descriptors, and it gives the reason.
    if (count == 0) return store_in_turn_(file_ctx, view, group.window(0, 1).expect("a group has a region"));

    // An entry that was there, or that another writer or the same call made, takes the way of
    // store(): a sound one counts as stored, and a damaged one gets the image of this region.
    std::size_t new_place = 0;
    std::size_t place = 0;
    for (RegionCommit const& commit : group.window(0, count).expect("the group holds its first regions")) {
        ::fixy::Option<EntryOnDisk> entry{};
        if (is_new.test(index_of(place))) {
            ::fixy::Result<::fixy::fs::ReplaceOutcome, ::fixy::fs::DurableFault> given =
                *ends.get(new_place).expect("each file has its end");
            ::fixy::Result<::fixy::Option<EntryOnDisk>, StoreError> end =
                std::move(given).map(proof_of_).map_err(store_error_of_);
            if (end.is_err()) {
                stored.stop = std::move(end).err();
                return stored;
            }
            entry = std::move(end).expect("the test for a stop returned");
            if (entry.is_some()) {
                remember_cached_bytes(commit.payload.get().expect("a new object has its region")->content_hash,
                                      images.get(new_place).expect("each file has its image")->view());
            }
            ++new_place;
        }
        for (EntryOnDisk const& object : entry) {
            const ContentHash hash = commit.payload.get().expect("a new object has its region")->content_hash;
            take_stored(stored.objects, stored.stop, StoredObject{hash, open_id_, shards, object});
        }
        if (entry.is_none()) take_stored(stored.objects, stored.stop, store_(file_ctx, view, commit.payload));
        if (stored.stop.is_some()) return stored;
        ++place;
    }
    return stored;
}

Cipher::CommitRegionsResult Cipher::commit_regions_(FileCtx const& file_ctx, OpenView const& view,
                                                    ::fixy::View<RegionCommit const> commits) {
    std::size_t committed = 0;
    ::fixy::Option<StoreRegionsStop> stop{};
    while (committed != commits.size() && stop.is_none()) {
        const ::fixy::View<RegionCommit const> rest =
            commits.window(committed, commits.size() - committed).expect("the loop stays in the call");
        const StoredGroup stored = store_group_(file_ctx, view, rest);
        CRUCIBLE_FATAL_INVARIANT(stored.objects.size() != 0 || stored.stop.is_some());
        ::fixy::FixedList<StoredCommit, kGroupRegions> records{};
        std::size_t place = 0;
        for (StoredObject const& object : stored.objects) {
            RegionCommit const& commit = *rest.get(place).expect("a group is a part of its call");
            static_cast<void>(records.append(StoredCommit{.object = object, .step_id = commit.step_id})
                                  .expect("a group has room for each of its records"));
            ++place;
        }
        const AppendedCommits appended = append_commits_(file_ctx, records.view());
        committed += appended.count;
        for (const CommitError reason : appended.stop)
            stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = reason});
        for (const StoreError reason : stored.stop)
            if (stop.is_none()) stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = reason});
    }
    // HEAD is a copy of the last commit of the log.  After another failure, HEAD that stays
    // behind the log is no failure of its own.
    if (committed != 0 && !write_head_(file_ctx) && stop.is_none())
        stop = ::fixy::some(StoreRegionsStop{.committed = committed, .reason = CommitError::head_write});
    return stop.match([](StoreRegionsStop const& at) -> CommitRegionsResult { return ::fixy::err(at); },
                      []() -> CommitRegionsResult { return ::fixy::Unit{}; });
}

}  // namespace crucible
