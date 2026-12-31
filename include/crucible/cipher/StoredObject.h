#pragma once

// An object that a store holds (Cipher::store of crucible/Cipher.h).  A commit takes a
// StoredObject and no hash, and only the store makes one.  So no commit names an object
// that no store wrote.

#include <crucible/Types.h>
#include <crucible/cipher/StoreError.h>
#include <fixy/Core.h>
#include <foundation/ByteSeal.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace crucible {

class Cipher;

// The gate of Cipher::mint_test_stored_object: a context that owns Test.
template <typename Ctx>
concept CtxFitsTestStoredObject = ::foundation::effects::IsCtx<Ctx>
                               && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

// One open of a store.  No two opens of a process have one id, also when they open one
// root one after the other.  The value zero names no open.
enum class StoreOpenId : std::uint64_t {
};

// The proof that an entry of a directory of a store is on the disk.  Only the store makes
// one, in two places: after a sync of the directory that passed, when no earlier sync of
// it failed in this process (Cipher::sync_entries_), and after the commit of a file that
// the store wrote under the entry (Cipher::put_entry_ and Cipher::proof_of_).  Linux tells
// a failed sync one time, so a second sync that passes gives no proof (the failed sync of a
// directory of fixy/os/Fs.h).
class [[nodiscard]] EntryOnDisk {
private:
    friend class Cipher;

    constexpr EntryOnDisk() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// An object that a store holds on the disk: its content hash, and the open of its store.
// Only the store makes one, from the proof of the directory of the object and the proof of
// the object there, and its
// test mint for a context that owns Test.  No bytes become one (foundation/ByteSeal.h).
// A commit in another store, or after the next open of the same root, gives
// object_of_another_store.  The object proves nothing about a person who removes the
// file.
class [[nodiscard]] StoredObject {
public:
    [[nodiscard]] constexpr ContentHash hash() const noexcept { return hash_; }

private:
    friend class Cipher;

    constexpr StoredObject(ContentHash hash, StoreOpenId open, EntryOnDisk const& /*directory*/,
                           EntryOnDisk const& /*object*/) noexcept
        : hash_{hash}, open_{open} {}

    ContentHash hash_{};
    StoreOpenId open_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The result of the store of an object.
using StoreResult = ::fixy::Result<StoredObject, StoreError>;

}  // namespace crucible
