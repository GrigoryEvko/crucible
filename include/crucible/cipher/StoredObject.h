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

// An object that a store holds on the disk: its content hash, and the open of its store.
// Only the store makes one, after the object and its entry reached the disk, and its
// test mint for a context that owns Test.  No bytes become one (foundation/ByteSeal.h).
// A commit in another store, or after the next open of the same root, gives
// object_of_another_store.  The object proves nothing about a person who removes the
// file.
class [[nodiscard]] StoredObject {
public:
    [[nodiscard]] constexpr ContentHash hash() const noexcept { return hash_; }

private:
    friend class Cipher;

    constexpr StoredObject(ContentHash hash, StoreOpenId open) noexcept : hash_{hash}, open_{open} {}

    ContentHash hash_{};
    StoreOpenId open_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The result of the store of an object.
using StoreResult = ::fixy::Result<StoredObject, StoreError>;

}  // namespace crucible
