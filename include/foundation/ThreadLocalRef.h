#pragma once

// Stateless handle onto a cell of each thread, keyed by (Tag, T).
//
// Every handle naming the same Tag and T reads and writes one cell per
// thread, also when two shared libraries of the process name it, and copying
// a handle does not create a second cell.  A distinct Tag buys a distinct
// cell.  Nothing here can check that a Tag is unique to one logical slot, so
// choosing it is the caller's obligation.
//
// The handle grants nothing that its type does not name, so building one
// authorizes nothing, and the public default constructor is the one door.
// There is no mint.
//
// Cells.  A thread_local of a template has a copy in each shared library,
// because the hidden visibility of the tree hides each instance.  So no
// template holds a cell.  Each thread has one table of thread_local_cell_count
// cells of thread_local_cell_bytes bytes.  The table is an inline thread_local
// variable with CRUCIBLE_PROCESS_WIDE, which the dynamic linker makes one
// object for the process.  A process-wide registry gives each (Tag, T) one
// index of the table at its first use, the same index in each library.  The
// registry is the claim registry of foundation/os/ClaimRegistry.h: a first
// use that meets the claim of another thread waits for its publish with a
// bounded spin and a futex wait, and a fork in the middle of a claim leaves
// no child that waits for ever.  This header is in the layer F0_doors of
// utils/rule-table.txt, because the wait is a door of that layer.
//
// Key.  The key of the registry has 128 bits, two independent words of
// the stable name of the handle type: its stable type id (FNV-1a and fmix64,
// foundation/reflect/Hash.h), and its SipHash-2-4 under a fixed public key
// (foundation/core/SipHash.h).  The registry is inside one process and no
// peer chooses its input, so the second word guards against an accident
// and needs no secret key.  A key that meets the type id of a different
// second key ends the process at its first use, so no two handles share a
// cell silently.  A tag with no stable identity, such as a class with
// internal linkage, is a different type in each unit, so the handle refuses
// it.
//
// Steady path.  Each handle type keeps its index in a cache of its own,
// which holds thread_local_cell_count until the first use.  After the first
// use, one access is the acquire load of the cache, which is a plain load on
// x86-64, its test, and the address of the table of the thread.  The
// registry publishes each slot with release and reads it with acquire, on
// the first use only.
//
// Values.  A cell holds bytes, so peek() copies the value out and store()
// copies it in.  A value is a CopyElement (foundation/core/CopyElement.h) with a
// size and an alignment of at most thread_local_cell_bytes.  So a value holds no
// address: a cell of a thread lives longer than each borrow, and no owner would
// keep the object of an address in it alive.  A cell starts as zero bytes, and
// the value T{} of a type of a cell is zero bytes (ValueInitIsZeroBytes of
// foundation/Lifetime.h).  So each field can have an initializer whose value is
// zero, and a type with a different first value or with a padding byte has no
// cell.  The rule runs at compile time, and peek() and store() stay one copy of
// bytes each.

#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Report.h>
#include <foundation/core/SipHash.h>
#include <foundation/core/StableIdentity.h>
#include <foundation/os/ClaimRegistry.h>
#include <foundation/reflect/Hash.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation {

// The cells of each thread.  The table is static TLS of each unit that uses
// a handle, 128 bytes, half of the limit of the rule static-tls.  A raise of
// the count needs a row of that rule.
inline constexpr std::uint32_t thread_local_cell_count = 16;
inline constexpr std::size_t thread_local_cell_bytes = 8;

// The size comes first, so the walk of the kind of the element and the check of
// the first value read only a complete type of at most thread_local_cell_bytes
// bytes.
template <typename T>
concept ThreadLocalValue = sizeof(T) <= thread_local_cell_bytes && alignof(T) <= thread_local_cell_bytes
                        && ::foundation::core::CopyElement<T> && ::foundation::lifetime::ValueInitIsZeroBytes<T>;

namespace detail {

// The cells of one thread.
struct ThreadLocalTable {
    alignas(thread_local_cell_bytes) unsigned char cells[thread_local_cell_count][thread_local_cell_bytes]{};
};

// Slot I of the registry holds the key of cell I.  A reader that finds a
// published slot with acquire sees its key (the claim of
// foundation/os/ClaimRegistry.h).
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::os::ClaimRegistry<thread_local_cell_count>
    thread_local_registry_{};
// The initial-exec model makes the address of the table one load relative
// to the thread pointer, with no call.  The table then takes static TLS in
// each library that holds it, which the rule static-tls bounds.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local ThreadLocalTable thread_local_table_{};

// The fixed public key of the second key: the 16 characters of the text
// "ThreadLocalRef 2", one byte each.
[[nodiscard]] consteval ::foundation::core::SipKeyBytes thread_local_second_key_() noexcept {
    constexpr ::foundation::core::TextView text{"ThreadLocalRef 2"};
    return ::foundation::core::build_fixed_array<std::byte, ::foundation::core::SipKeyBytes::size()>(
        [text](auto run) noexcept {
            auto letter = text.begin();
            for (std::byte& byte : run) {
                byte = static_cast<std::byte>(*letter);
                ++letter;
            }
        });
}

// The second key of a handle type: the SipHash-2-4 of its stable name under
// the fixed key, as one little-endian word.  It is a function of the name
// that is independent of the first key, so it catches an accidental
// collision of the first key at the first use.
template <typename Handle>
[[nodiscard]] consteval std::uint64_t thread_local_second_id_() noexcept {
    ::foundation::core::SipTag const tag =
        ::foundation::core::sip_hash(thread_local_second_key_(), ::foundation::core::stable_name_text<Handle>());
    std::uint64_t word = 0;
    int shift = 0;
    for (std::byte const byte : tag) {
        word |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(byte)) << shift;
        shift += 8;
    }
    return word;
}

// The index of the cell of one handle type, or thread_local_cell_count before
// its first use.  The cache is a copy in each library, and the registry gives
// each copy the same index, so two threads that fill one copy at once write
// one value.
template <typename Handle>
constinit inline ::foundation::core::Atomic<std::uint32_t> thread_local_index_cache_{thread_local_cell_count};

// The index of the key in the registry: the first use of a key claims the
// first free slot, and a thread that meets the claim of another thread waits
// for its publish (the claim and the wait of foundation/os/ClaimRegistry.h).
// Complexity: linear in thread_local_cell_count, once for each key in each
// library.
[[nodiscard, gnu::cold, gnu::noinline]] inline std::uint32_t
claim_thread_local_index_(::foundation::os::RegistryIds key) noexcept {
    using Slot = ::foundation::core::Index<thread_local_cell_count>;
    return thread_local_registry_.index_of(key).match(
        [](Slot slot) noexcept { return ::foundation::core::saturating_narrow<std::uint32_t>(slot.raw()); },
        [key](::foundation::os::RegistryRefusal refusal) noexcept -> std::uint32_t {
            if (refusal == ::foundation::os::RegistryRefusal::key_collision) {
                ::foundation::core::fatal(
                    "two ThreadLocalRef types have the stable type id {} and two names, so they cannot "
                    "share a cell.  Rename one tag.",
                    key.type_id);
            }
            ::foundation::core::fatal(
                "the ThreadLocalRef of the stable type id {} finds no free cell: the process already has "
                "thread_local_cell_count cells.  Raise thread_local_cell_count of foundation/ThreadLocalRef.h, and "
                "add a row of the rule static-tls for the bytes of the larger table.",
                key.type_id);
        });
}

}  // namespace detail

// Gives each cell of the calling thread its first value, which is zero bytes.  A thread
// that runs the bodies of more than one call takes it after each body, so a body finds the
// cells of a new thread (fixy/os/ParkedThreads.h).  Complexity: O(1), 128 bytes.
inline void clear_thread_cells() noexcept { detail::thread_local_table_ = detail::ThreadLocalTable{}; }

template <typename Tag, typename T>
    requires ThreadLocalValue<T> && ::foundation::reflect::HasStableIdentity<Tag>
class [[nodiscard]] ThreadLocalRef {
public:
    using tag_type = Tag;
    using value_type = T;

private:
    static constexpr ::foundation::os::RegistryIds key_{
        .type_id = ::foundation::reflect::stable_type_id(^^ThreadLocalRef<Tag, T>),
        .name_hash = detail::thread_local_second_id_<ThreadLocalRef<Tag, T>>(),
    };

    [[nodiscard, gnu::always_inline]] static std::uint32_t index_() noexcept {
        ::foundation::core::Atomic<std::uint32_t>& cache = detail::thread_local_index_cache_<ThreadLocalRef>;
        std::uint32_t index = cache.load_acquire();
        if (index == thread_local_cell_count) [[unlikely]] {
            index = detail::claim_thread_local_index_(key_);
            cache.store_release(index);
        }
        [[assume(index < thread_local_cell_count)]];
        return index;
    }

    [[nodiscard, gnu::always_inline]] static unsigned char* cell_() noexcept {
        return detail::thread_local_table_.cells[index_()];
    }

public:
    // Constructing a handle does not claim a cell.  The first access does.
    constexpr ThreadLocalRef() noexcept = default;

    // The two words of the key of the cell of this handle type (the key).
    [[nodiscard]] static consteval ::foundation::os::RegistryIds cell_ids() noexcept { return key_; }

    constexpr ThreadLocalRef(ThreadLocalRef const&) noexcept = default;
    constexpr ThreadLocalRef(ThreadLocalRef&&) noexcept = default;
    constexpr ThreadLocalRef& operator=(ThreadLocalRef const&) noexcept = default;
    constexpr ThreadLocalRef& operator=(ThreadLocalRef&&) noexcept = default;
    ~ThreadLocalRef() = default;

    // The writes are const on the handle because the handle owns no state.
    // What they write is the cell of the thread, which a const handle is
    // still entitled to write.
    [[nodiscard]] T peek() const noexcept {
        T value{};
        __builtin_memcpy(&value, cell_(), sizeof(T));
        return value;
    }

    template <typename U>
        requires std::is_assignable_v<T&, U&&>
    void store(U&& v) const noexcept(std::is_nothrow_assignable_v<T&, U&&>) {
        T value{};
        value = std::forward<U>(v);
        __builtin_memcpy(cell_(), &value, sizeof(T));
    }

    void reset() const noexcept { store(T{}); }

    [[nodiscard]] static consteval std::string_view tag_name() noexcept { return std::meta::display_string_of(^^Tag); }
    [[nodiscard]] static consteval std::string_view value_type_name() noexcept {
        return std::meta::display_string_of(^^T);
    }
};

}  // namespace foundation
