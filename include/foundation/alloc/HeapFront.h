#pragma once

// The front of a heap of the allocator of the base: the words that a take and a
// release read, the bins, the fast paths, the sentinel front, and the cell of
// each thread that names its front (the cell).
//
//   HeapFront          the first part of a HeapState of
//                      foundation/alloc/HeapState.h: the map of the chunks, the
//                      owner entry, the window and the bin of each class
//   front.allocate(c)  one block of the class c from its bin (the fast paths),
//                      a raw door (the raw doors)
//   front.release(c, b)
//                      the block b of the class c back into its bin, a raw door
//   front.release_local_(c, b)
//                      the same for the block of a LocalBlock (the erased mark)
//   sentinel_front_    the front of a thread before its claim (the sentinel)
//   tls_heap_          the cell of each thread: the address of its front
//   current_front()    the front of the calling thread: one read of the cell
//   is_sentinel(front) true for a front that no claim took
//
// Light header
//   A unit that holds an owner with a constant layout takes the fast paths from
//   this header, so almost each unit of the tree reads it.  It includes two
//   headers of the allocator, foundation/alloc/Layout.h and
//   foundation/alloc/OwnerMap.h, and the core headers MarkedAddress.h, Quantity.h
//   and Stamp.h.  It names no window, no record, no slab and no envelope.  The
//   slow paths are functions of src/foundation/alloc/.  Add no other header of
//   foundation/alloc here: foundation/alloc/ChunkMap.h costs a unit more than the
//   rest of this header, and foundation/alloc/HeapState.h costs it about a third
//   of its compile time.
//
// Bins
//   A bin is a stack of the addresses of free blocks of one class: three
//   addresses of the bin stacks of the heap.  The stack of a bin is the run
//   [full_begin, empty_end), and its blocks are the run [head, empty_end).
//   An allocation takes the block at head and moves head up.  A release
//   moves head down and writes the block there.  So the bin is empty when
//   head is empty_end, and full when head is full_begin.  The bin keeps
//   full_begin + 1 (full_limit) and its mark in bit 0 of head (the erased
//   mark below), so the bin is empty when head is at or past empty_end, and
//   full when head is at or below full_limit, with and without the mark.  A
//   bin holds bin_capacity(c) addresses (foundation/alloc/Layout.h): 128 for
//   each class to 128 bytes, then the slots of 16 KiB, and at least two.  The
//   stacks of the classes 1 to 64 hold 1,720 addresses, 13,760 bytes.  The
//   words of a stack are AddressWords: no path reads through one.
//
// Erased mark
//   release() takes a raw word that no type proves: the erased release of a
//   door of a raw pointer, and of the tests of the engine.  The typed door of
//   foundation/heap/HeapScope.h gives back only a LocalBlock through the
//   local release: a block of the bin of its class from the heap of its
//   scope, at the first byte of its slot, released one time.  So each bin
//   holds a mark, true while the bin can hold a word of the erased release:
//   bit 0 of head, which no address of a word has.  The erased release sets
//   it with an or before it steps head, so the mark costs no store, and the
//   address of the word lies one below the head.  The price is one and on each
//   path that reads a word through head, and on a local release, which does not
//   know the mark.  A full bin of the erased release sets the mark in
//   the flush, after its test of the sentinel, so no thread writes a byte of
//   the sentinel.  A store of a mark byte on each erased release costs more:
//   the warm release went from 1.75 to 2.45 cycles.  The flush of a bin
//   with no mark skips the two checks of each block, the first byte of a
//   slot and the second release, and it keeps the checks of the window, the
//   chunk and the class of each slab.  A flush keeps the newer half of the
//   bin, which can still hold a word of the erased release, so it keeps the
//   mark.  The refill runs on an empty bin, so it clears the mark, and so
//   does flush_bins.  A bad word of the erased release that an allocation
//   takes out of the bin before a flush escapes each check, as without the
//   mark, and so does its later release through the typed door.
//
// Raw doors
//   allocate, release and release_any of foundation/alloc/HeapState.h take and
//   give raw words.  They are private: only the door of a HeapScope
//   (LocalBlockDoor), the door of the ambient blocks
//   (foundation/alloc/AmbientBlock.h), the testing door of
//   foundation/heap/RawHeap.h and the cold bodies of the engine reach them.
//   The scope gives each word as a LocalBlock and takes back only a LocalBlock
//   of its brand.  The ambient door takes back only the block of an owner of
//   the base.  So in code that ships, a bin holds only the words of a refill,
//   of LocalBlocks and of the owners, and no block has the address 0.
//   The release of a LocalBlock keeps its test of a block that a move
//   emptied, because the rule must-consume counts such a use and the
//   compiler takes it.  The tests of the engine put bad raw words into a bin
//   through the testing door, which takes the Test context.
//
// Fast paths
//   Each fast path is inline, with one compare for each branch, because
//   -fharden-compares doubles a compound condition (design 6, PF2):
//     allocate  load head, compare it with empty_end, branch to the cold
//               refill, add 8, store head, clear the mark of head, load the
//               block
//     release   load head, compare it with full_limit, branch to the cold
//               flush, subtract 8, store the block there, store head.  The
//               erased release sets the mark before it steps head, and the
//               local release clears it for the address of the block
//   No fast path takes an atomic, a lock or a system call.  The class of a
//   typed door is a constant, so the offset of its bin folds into each load.
//   foundation/alloc/HeapState.h holds the refill and the flush.
//
// Cell
//   tls_heap_ is a thread_local with the initial-exec model and constinit, so
//   a read is the load of its offset and one load through the thread pointer,
//   with no call of an init function of the TLS.  Its start value is the
//   address of the sentinel front.  CRUCIBLE_PROCESS_WIDE makes the cell and
//   the sentinel front one object for the process, so each shared library that
//   holds this header reads the same cell and the same sentinel on a thread.
//   test/test_process_wide_across_libraries.cpp holds the start value in two
//   libraries.  The cell adds 8 bytes to the static TLS of each library.
//
// Sentinel
//   The sentinel front has the owner entry none, which no chunk holds, a window
//   of zero bytes, and zero words in each bin, so each bin is empty and full at
//   once.  The first allocation and the first release of a thread thus
//   take a cold path, with no test of null on a fast path, and the cold path
//   claims a heap and runs the call again on it.  A release tests the window
//   before it reads the map, so the sentinel needs no map.
//
//   The cell names the sentinel front again after the end of the heap of the
//   thread (the life of a heap of foundation/alloc/HeapState.h).  An object of
//   the thread that ends later can still allocate and release: it takes the
//   cold path, which claims a heap one more time, with a hook that ends it.
//
//   No thread writes the sentinel front.  One thread writes the front of a
//   heap: its owner thread, after the claim.
//
// Constant blocks
//   An owner with a constant layout, such as a Box, knows its class at compile
//   time.  So its unit holds the pop and the push of the bin itself
//   (ConstantBlockDoor), with no call and no computation of the class.  Each
//   other case calls the door out of line, which starts the path again.  So an
//   empty bin, a full bin, a block of another heap, the sentinel and a refusal
//   have one body in the program, with the same checks as for each other
//   owner.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, so the
// allocation door of foundation/core/Heap.h can read the cell and the fast
// paths.

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/core/MarkedAddress.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Stamp.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

class HeapState;

// The clock of the ticks of a heap: the count of its slow paths (the ticks of
// foundation/alloc/HeapState.h).
struct HeapTickTag final {};
using HeapTick = ::foundation::core::Stamp<HeapTickTag, std::uint64_t>;

namespace detail {

// The door of a HeapScope to the fast paths (the raw doors): the allocation of
// a LocalBlock and its local release (the erased mark).  The typed door of
// foundation/heap/HeapScope.h defines it.
class LocalBlockDoor;

// The door of the ambient blocks to the allocation and to the ambient free
// (the raw doors).  foundation/alloc/AmbientBlock.h defines it.
class AmbientBlockDoor;

// The door of the owners with a constant layout to the pop and the push of a bin
// (the constant blocks).  Its definition ends this header.
class ConstantBlockDoor;

// The testing door of the raw doors (the raw doors): foundation/heap/RawHeap.h
// defines it, for the Test context.
class RawHeapDoor;

// The doors of the slow paths to the fields of a front, whose definitions are in
// src/foundation/alloc/: the start of a heap (Root.cpp), the refill
// (Refill.cpp), the give-back of a run (Flush.cpp) and the remote free
// (Remote.cpp).
struct HeapStateDoor;
struct RefillDoor;
struct GiveBackDoor;
struct RemoteDoor;

// The kind of a release that reaches the flush of a full bin (the erased
// mark): a local release sets no mark, and an erased release sets it.
enum class ReleaseKind : std::uint8_t {
    local,
    erased,
};

// The mark of the head of a bin (the erased mark): erased while the bin can
// hold a word of the erased release.
enum class BinMark : std::uint8_t {
    none,
    erased,
};

// The domain of the head of a bin.
struct BinHeadTag final {};

// The head of a bin: the address of its next word, with the erased mark in
// bit 0.  The words of a stack are 8 bytes, so no address of a word has the
// bit.
using BinHead = ::foundation::core::MarkedAddress<BinHeadTag, BinMark>;

// What an allocation does when the allocator refuses the block (the fast
// paths): end the process with the text of the refusal, or give the address
// 0, which no block has.
enum class RefusedBlock : std::uint8_t {
    ends_process,
    gives_null,
};

}  // namespace detail

// The front of one heap (the cell).  The map word is at offset 0 and the own
// entry at offset 8, the shape of the free test of the design probe, and the
// bins start at the second cache line.  A front lives at its place, as the first
// member of its HeapState, so it does not copy or move.  Only the thread that
// holds the heap writes it.
class HeapFront final {
public:
    constexpr HeapFront() noexcept = default;
    HeapFront(HeapFront const&) = delete("a front lives at its place: the cell of a thread names it");
    HeapFront& operator=(HeapFront const&) = delete("a front lives at its place");

    // The biased chunk map of the window of the heap: a copy of the map of
    // the window record, so a free reads no root.
    [[nodiscard]] constexpr BiasedChunkMap chunk_map() const noexcept { return chunk_map_; }

    // The owner entry of the chunks of this heap, or none for the sentinel.
    [[nodiscard]] constexpr ChunkOwner self() const noexcept { return self_; }

    // The slow paths of the heap since its first claim (the ticks).  Only the
    // owner thread reads it.  Complexity: one load.
    [[nodiscard]] constexpr HeapTick ticks() const noexcept { return ticks_; }

    // The blocks in the bin of the class (the bins).  Only the owner thread
    // reads it.  Complexity: two loads and one subtraction.
    [[nodiscard]] ::foundation::core::ElementCount bin_blocks(SizeClass size_class) const noexcept {
        Bin const& bin = bins_[size_class.row().raw()];
        return ::foundation::core::ElementCount{(bin.empty_end - bin.head.address()) / sizeof(AddressWord)};
    }

    // True when the own entry is at offset 8, after the map word, the bins start
    // at the second cache line, two in each line, and they end the front: the
    // places of the design probe.
    [[nodiscard]] static consteval bool has_probe_shape() noexcept {
        return offsetof(HeapFront, self_) == 8 && offsetof(HeapFront, bins_) == 64 && sizeof(Bin) == 32
            && sizeof(HeapFront) == 64 + sizeof(bins_);
    }

private:
    friend class HeapState;
    friend class detail::LocalBlockDoor;
    friend class detail::AmbientBlockDoor;
    friend class detail::ConstantBlockDoor;
    friend class detail::RawHeapDoor;
    friend struct detail::HeapStateDoor;
    friend struct detail::RefillDoor;
    friend struct detail::GiveBackDoor;
    friend struct detail::RemoteDoor;

    // One bin (the bins): three addresses of the bin stacks.  head is a
    // BinHead: the address of the next word, with the erased mark in its bit
    // 0, which no address of a word holds.  full_limit is full_begin plus the
    // mark mask of a BinHead, so the test of a full bin holds with and
    // without the mark.  The words of a new bin are zero, so it is empty and
    // full at once, and it has no mark.  The spare word makes a bin 32 bytes, so
    // each bin lies in one cache line, and the index of a class is one shift.
    struct Bin final {
        detail::BinHead head{};
        std::uint64_t empty_end = 0;
        std::uint64_t full_limit = 0;
        std::uint64_t spare = 0;
    };

    // One block of a class with a slab, from the bin of the class (the fast
    // paths).  Complexity: O(1), seven instructions with a constant class.  An
    // empty bin takes the cold refill.  The type of the class proves its row,
    // so the subscript needs no check.  Refused names what a refusal of the
    // refill does.  It chooses the refill that the cold branch calls, and it
    // changes no other instruction.
    template <detail::RefusedBlock Refused = detail::RefusedBlock::ends_process>
    [[nodiscard, gnu::always_inline]] AddressWord allocate(SizeClass size_class) noexcept {
        if (!holds_block_(size_class)) [[unlikely]] {
            if constexpr (Refused == detail::RefusedBlock::ends_process) {
                return refill_(size_class);
            } else {
                return try_refill_(size_class);
            }
        }
        return pop_(size_class);
    }

    // A raw word of the class back into the bin of the class (the fast paths,
    // the erased release).  The word came from allocate of this heap with the
    // same class, and only a flush checks that.  The release drops the tag byte
    // of the word first (the tag byte of foundation/alloc/OwnerMap.h), so each
    // bin holds words with no tag, and the window test of a flush reads the
    // address alone.  Complexity: O(1), seven instructions with a constant class,
    // and one more on aarch64 for the tag.  A full bin takes the flush, which sets
    // the mark after its sentinel test.
    [[gnu::always_inline]] void release(SizeClass size_class, AddressWord block) noexcept {
        AddressWord const word = strip_tag(block);
        if (!has_room_(size_class)) [[unlikely]] {
            flush_(size_class, word, detail::ReleaseKind::erased);
            return;
        }
        push_(size_class, word);
    }

    // The test and the step of the two fast paths, for the paths above and for
    // the constant blocks.  A step follows its test, and GCC loads head one time
    // for the two.
    [[nodiscard, gnu::always_inline]] bool holds_block_(SizeClass size_class) const noexcept {
        Bin const& bin = bins_[size_class.row().raw()];
        return bin.head.word() < bin.empty_end;
    }
    [[nodiscard, gnu::always_inline]] AddressWord pop_(SizeClass size_class) noexcept {
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const head = bin.head;
        bin.head = head.advanced(sizeof(AddressWord));
        return *__builtin_bit_cast(AddressWord*, head.address());
    }
    [[nodiscard, gnu::always_inline]] bool has_room_(SizeClass size_class) const noexcept {
        Bin const& bin = bins_[size_class.row().raw()];
        return bin.head.word() > bin.full_limit;
    }
    // The push of an erased release: it sets the erased mark of the bin in the
    // store of head, so the flush checks each block of the bin (the erased mark).
    // The word has no tag byte.
    [[gnu::always_inline]] void push_(SizeClass size_class, AddressWord word) noexcept {
        // The erased mark is the top mark of a BinHead, so the store of the word
        // needs no mask: the mark is known, and the address lies below it.
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const next = bin.head.with_top_mark().retreated(sizeof(AddressWord));
        *__builtin_bit_cast(AddressWord*, next.address_under_top_mark()) = word;
        bin.head = next;
    }

    // A block of a LocalBlock back into the bin of its class (the fast paths,
    // the local release).  The type of the block proves each check of a
    // flush that the erased mark names, so the release keeps the mark as it
    // is.  Only LocalBlockDoor calls it.  Complexity: O(1), seven
    // instructions with a constant class.
    [[gnu::always_inline]] void release_local_(SizeClass size_class, AddressWord block) noexcept {
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const head = bin.head;
        if (head.word() <= bin.full_limit) [[unlikely]] {
            flush_(size_class, block, detail::ReleaseKind::local);
            return;
        }
        detail::BinHead const next = head.retreated(sizeof(AddressWord));
        *__builtin_bit_cast(AddressWord*, next.address()) = block;
        bin.head = next;
    }

    // The cold body of an empty bin: claims a heap for the sentinel, or
    // takes half a bin from the slabs of the class (Refill.cpp).  The bin is
    // empty, so the refill clears its mark.  A refusal of the root, of the
    // heap table or of a chunk ends the process in refill_, and gives the
    // address 0 in try_refill_.
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord refill_(SizeClass size_class) noexcept;
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord try_refill_(SizeClass size_class) noexcept;

    // The body of a full bin: claims a heap for the sentinel, or gives back
    // the older half of the bin and pushes the block (Flush.cpp).  The mark
    // of the bin chooses the checks of the give-back, and an erased release
    // sets the mark after it.  It is cold, so the call of each release stands in
    // the cold part of its caller.  It holds the test of the sentinel alone, and
    // flush_bin_ of foundation/alloc/HeapState.h holds the give-back.
    [[gnu::cold, gnu::noinline]] void flush_(SizeClass size_class, AddressWord block,
                                             detail::ReleaseKind kind) noexcept;

    // The cold post of the ambient free (Remote.cpp): claims a heap for the
    // sentinel, else posts the open envelope of the slot of (owner, class),
    // opens an envelope of the key and writes the block into it.  An envelope
    // of a class with one word (envelope_words_of) posts at once.
    [[gnu::cold, gnu::noinline]] void post_and_open_(SizeClass size_class, AddressWord block) noexcept;

    BiasedChunkMap chunk_map_{};
    ChunkOwner self_{ChunkOwner::none};
    std::uint16_t self_padding_{0};
    // The four fields of the slow paths that fill the first cache line.  The
    // units of the chunk of small slabs that a slab took: a new heap has no
    // such chunk, so its count is full.
    std::uint32_t small_units_{kUnitsPerChunk};
    ChunkIndex small_chunk_{0};
    std::uint32_t chunks_taken_{0};
    // A copy of the base and of the bytes of the window, so a release and a
    // flush read no root.
    AddressWord window_base_{};
    std::uint64_t window_bytes_{0};
    // The refills that an envelope of the inbox served with no bitmap work
    // (the census of foundation/alloc/HeapState.h).
    std::uint64_t envelope_refills_ = 0;
    // The slots of the outbox that hold an open envelope, so a flush of an
    // outbox with none open is one load (foundation/alloc/Outbox.h).
    std::uint32_t open_envelopes_ = 0;
    std::uint32_t open_envelopes_padding_ = 0;
    // The slow paths of the heap since its claim (the ticks).
    HeapTick ticks_{};
    // The bin of each class, at the index of the class.  Index 0 names no
    // class.
    Bin bins_[kSizeClassCount + 1]{};
};

// The front of each thread before its claim and after the end of its heap (the
// sentinel).
CRUCIBLE_PROCESS_WIDE inline constinit HeapFront sentinel_front_{};

// The cell of each thread (the cell).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local HeapFront* tls_heap_ = &sentinel_front_;

// The front of the calling thread: the sentinel before its claim.
// Complexity: O(1), one read of the cell.
[[nodiscard, gnu::always_inline]] inline HeapFront& current_front() noexcept { return *tls_heap_; }

// True for a front that no claim took: the sentinel front, and the front of a
// HeapState that no claim started.  Each claimed heap has the entry of its id.
[[nodiscard]] constexpr bool is_sentinel(HeapFront const& front) noexcept { return front.self() == ChunkOwner::none; }

namespace detail {

// The two halves of the constant blocks: the pop of a bin that holds a block,
// and the push of a block of this heap into a bin with room.  Each half is a
// question and a step, and the caller calls the raw door out of line when the
// answer is no.  The functions are no templates and take no closure, because
// almost each unit of the tree holds an owner, and a function for each type of
// owner costs the compiler more than the code that it makes.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.  The storage door of
// foundation/core/Storage.h calls both halves, and the raw door of
// src/foundation/os/Heap.cpp calls the pop, with the class of a run-time size.
class ConstantBlockDoor final : ::foundation::NoObject<ConstantBlockDoor> {
public:
    // True when the bin of the class holds a block.  Each bin of the sentinel is
    // empty.
    [[nodiscard, gnu::always_inline]] static bool holds_block(HeapFront const& front, SizeClass size_class) noexcept {
        return front.holds_block_(size_class);
    }

    // The block of a bin that holds one.
    [[nodiscard, gnu::always_inline]] static AddressWord pop(HeapFront& front, SizeClass size_class) noexcept {
        return front.pop_(size_class);
    }

    // True when the word is a block of this heap and the bin of the class has
    // room.  The answer is no for an address outside the window, for a block of
    // another heap and for a full bin, so the post, the flush and their checks
    // stay out of line.  The first two tests are those of the ambient free
    // (release_any of foundation/alloc/HeapState.h).  Complexity: O(1), one load
    // of the map.
    [[nodiscard, gnu::always_inline]] static bool takes(HeapFront const& front, SizeClass size_class,
                                                        AddressWord word) noexcept {
        if (static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(front.window_base_) >= front.window_bytes_)
            [[unlikely]] {
            return false;
        }
        if (front.chunk_map_.owner_of(word) != front.self_) [[unlikely]] {
            return false;
        }
        return front.has_room_(size_class);
    }

    // The block that the bin of the class takes.
    [[gnu::always_inline]] static void push(HeapFront& front, SizeClass size_class, AddressWord word) noexcept {
        front.push_(size_class, word);
    }
};

}  // namespace detail

}  // namespace foundation::alloc
