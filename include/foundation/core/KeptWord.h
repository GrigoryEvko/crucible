#pragma once

// A word of a table that owns a share of a shared arena, and that threads read while one of
// them replaces it.
//
//   KeptWord<T, Tag, Authority>    one atomic word, for a table on the heap such as a cache
//     word.publish(kept)           gives the first share to the word
//     word.replace(key, alloc, kept, replaced)
//                                  gives a share to the word in place of the one that it holds,
//                                  and puts the old one into replaced
//     word.observe()               the object, or no value before the publish
//     word.another()               one more share of the object, or no value
//   ReplacedShares                 the shares that a replace took out of the words of a table
//   kept_word_key<Authority>       the key of replace, which only the authority builds
//
// Life
//   A reader loads the word and then reads the object or takes a share.  A replace between the
//   two steps takes the share out of the word.  So the old share must not end there, and replace
//   gives it to the ReplacedShares of the table, which keeps it until its own end.  An object that
//   the table gave to a reader is thus good while the table lives.  The price is the arena of each
//   replaced object, which stays open until the table ends.
//   No type here tells that the list lives as long as the words.  The authority proves that: it
//   holds the words and the list as members, so both end with it.  Its comment states this.
//   The end of a word gives its share back, and so does the end of the list for each share.
//
// Threads
//   Each thread can publish, replace, observe and take a share at the same time.  The end of a
//   word and of a list is for one thread, after each other user is gone.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/ArenaShare.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

// The key of the replace of a KeptWord.  Only a member of the authority builds one, as with the
// key of the word of a Box (foundation/core/Ref.h).
template <class Authority>
    requires std::is_class_v<Authority>
class [[nodiscard]] kept_word_key {
    friend Authority;

    // Both constructors are user-provided, so no byte copy and no lifetime start over a buffer
    // builds a key.
    constexpr kept_word_key() noexcept {}
    constexpr kept_word_key(kept_word_key const&) noexcept {}

public:
    kept_word_key& operator=(kept_word_key const&) = delete("a key of a kept word lives for one call of a door");
};

// The shares that a replace took out of the words of one table (the life).  A replace is rare, so
// each share has a node of its own on the heap.
class CRUCIBLE_OWNER[[= owns_its_storage{}]] ReplacedShares final : ::foundation::Pinned<ReplacedShares> {
public:
    constexpr ReplacedShares() noexcept = default;

    // Gives each share back.  Complexity: linear in the shares.
    ~ReplacedShares();

    // The count of the shares, for a test.  Complexity: linear in the shares.
    [[nodiscard]] std::size_t count() const noexcept;

private:
    template <KeptObject T, class Tag, class Authority>
        requires NamedArenaTag<Tag> && std::is_class_v<Authority>
    friend class KeptWord;

    // One share and the node before it.  The node holds the cell of its own Box, so its storage
    // goes back through the end of a Box.
    class Node final {
    public:
        // Writes the address of the node into place.
        Node(detail::KeptBase& share, detail::ReleaseOfBase* release, Node*& place) noexcept
            : share_{&share}, release_{release} {
            place = this;
        }

    private:
        friend class ReplacedShares;

        detail::KeptBase* share_;
        detail::ReleaseOfBase* release_;
        Node* next_ = nullptr;
        BoxCell<Node, ReplacedShares> self_{};
    };

    // The address of a node, or null.  It moves between threads, because no thread writes a node
    // after the step that puts it on the list, and the end of the list is for one thread.
    struct[[= ::foundation::transfer::sendable{}]] NodeAddress final {
        Node* node = nullptr;
    };

    // Puts a share on the list, with the function that gives it back.
    CRUCIBLE_COLD void keep_(Alloc alloc, detail::KeptBase& share, detail::ReleaseOfBase* release) noexcept;

    Atomic<NodeAddress> first_{};
};

template <KeptObject T, class Tag, class Authority>
    requires NamedArenaTag<Tag> && std::is_class_v<Authority>
class CRUCIBLE_OWNER[[= owns_its_storage{}]] KeptWord final : ::foundation::Pinned<KeptWord<T, Tag, Authority>> {
public:
    using brand_type = Tag;

    constexpr KeptWord() noexcept = default;
    ~KeptWord() {
        detail::KeptBase* const base = slot_.word_.load_acquire().base;
        if (base != nullptr) detail::release_base_<T>(*base);
    }

    // Gives the first share to the word.  A second publish ends the process in each build.
    CRUCIBLE_INLINE void publish(ArenaKept<T, Tag> kept) noexcept {
        slot_.publish(static_cast<ArenaKept<T, Tag>&&>(kept));
    }

    // Gives the share to the word, and the share that the word held to the list of the authority.
    // Complexity: one atomic exchange, and one allocation when the word held a share.
    template <class Marker>
        requires AllocationCapability<Marker>
    void replace(kept_word_key<Authority> const& /*key*/, Marker alloc, ArenaKept<T, Tag> kept,
                 ReplacedShares& replaced) noexcept {
        detail::KeptBase* const old = slot_.word_.exchange_acq_rel(detail::KeptAddress{&kept.held_()}).base;
        static_cast<void>(kept.take_state_());
        if (old != nullptr) replaced.keep_(alloc, *old, &detail::release_base_<T>);
    }

    [[nodiscard]] CRUCIBLE_INLINE Option<Ref<T, Tag>> observe(this KeptWord const& self
                                                              CRUCIBLE_LIFETIMEBOUND) noexcept {
        return self.slot_.observe();
    }
    void observe(this KeptWord const&& self) =
        delete("a Ref of a temporary word names an object whose share ends with the statement");
    [[nodiscard]] Option<ArenaKept<T, Tag>> another() const noexcept { return slot_.another(); }
    [[nodiscard]] CRUCIBLE_INLINE bool is_published() const noexcept { return slot_.is_published(); }

private:
    using Slot = KeptSlot<T, Tag>;

    Slot slot_{typename Slot::EndsWithWord{}};
};

}  // namespace foundation::core
