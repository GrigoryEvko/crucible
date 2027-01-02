#pragma once

// The Atomic family: one cell that two threads touch, with the memory
// order in the name of each operation.
//
// Atomic<T> holds one value whose atomic operations do not take a lock on
// this target.  Each operation is one call of a raw door of
// foundation/core/AtomicWord.h, which holds each atomic builtin of the family,
// so it compiles to the instructions of the same std::atomic operation.  The
// order is in the name:
//
//   load_acquire()                 the value, with acquire order
//   store_release(v)               stores v, with release order
//   exchange_acq_rel(v)            stores v, and gives the value before
//   cas_acq_rel(e, d)              stores d if the cell holds e, strong, and
//                                  gives a Result with the value it read
//   cas_weak_acq_rel(e, d)         the same, but it can fail when the cell
//                                  holds e, so a caller runs it in a loop
//   fetch_add_acq_rel(d)           adds d, for an integer
//   fetch_sub_acq_rel(d)           subtracts d, for an integer
//   fetch_or_acq_rel(b)            sets the bits b, for an unsigned integer
//   fetch_and_acq_rel(b)           keeps only the bits b, for an unsigned integer
//   fetch_xor_acq_rel(b)           flips the bits b, for an unsigned integer
//   fetch_max_acq_rel(v)           stores v if v is larger, for an integer
//   fetch_min_acq_rel(v)           stores v if v is smaller, for an integer
//   cas_seq_cst(e, d)              stores d if the cell holds e, strong, with
//                                  seq_cst order, and its failure gives no value
//
// The type has no operator and no conversion, so no operation takes the
// sequentially consistent order without a name that says so.  Only four
// cells take the relaxed order, each for a read that carries no data: the
// writer of a cell of one writer and the owner of the cell of an owner read
// their own value with it, each thread steps a count with it, and a claim
// cell asks with it if the calling thread holds the claim (below).
//
// A value of a class type is admitted when it has one bit pattern for each
// value.  The cell holds it as the unsigned integer of its size, and the
// compare of a compare-and-swap then compares the bits of the value.  The
// bits of a value with no padding are the value, so the compare agrees with
// a compare of the members.
//
// Word of a value
//   A value that keeps an invariant, such as a Ref that is never null, is
//   not trivially copyable, so std::bit_cast cannot make it from bytes.  Its
//   class states a word with members of its own definition:
//
//     using atomic_word_type             an integer, an enum or a pointer
//     value.to_atomic_word()             the word of a value, a const member
//     from_atomic_word(key, word)        the value of a word that to_atomic_word gave
//     atomic_empty_word                  a constant word that no value gives,
//                                        the zero word when the class names none
//
//   to_atomic_word is a member function that is not static, and the zero
//   word needs no member.  So a class whose niche states its fact, such as
//   Ref, declares no static member that names the word type, and the check
//   of the statement of Choice.h reads no part of a pointer target.
//
//   atomic_word<T> is the one reader of the members, as word_type, to_word,
//   from_word and empty_word.  Only this header specializes it (the rule
//   specialization-home refuses each other specialization), and a member
//   stands only in the definition of its class, so only the author of T
//   states the word of T.  A class that derives from T does not take the
//   word of T: the protocol reads the own members of a class only.
//
//   from_atomic_word takes an atomic_word_key<T> by reference.  Only the
//   cells of this family make one, so only a cell makes a value from a word,
//   and a cell holds only words that to_atomic_word gave.  The key of T opens
//   only the from_atomic_word of T.
//   A protocol whose from_atomic_word takes no key is refused, because each
//   caller could then make a value from a word.  The cell copies the value
//   out on each read and destroys no value, so the value is trivially
//   destructible and copies with no throw.  A value with one bit pattern for
//   each value keeps its own bits as its word, and a word protocol for it is
//   refused.
//
//   The word of Option<X> comes from the word of X: a full Option gives the
//   word of its payload, and an empty Option gives empty_word.  The cell
//   reads empty_word as an empty Option, and it never makes the empty value
//   of a niche.  A store of a full Option whose payload gives empty_word ends
//   the process, because the cell would read the Option back as empty.
//
// Word of a stated payload
//   The niche of a payload of the base can state that no door builds its
//   empty value (the check of the statement of foundation/core/Choice.h).  Its
//   class can then state with one more member that only the empty value of
//   the niche gives the empty word:
//
//     static constexpr niche_statement is_atomic_word_of_niche{};
//
//   The gate of the protocol holds the statement: the mark of Choice.h, in a
//   header of the base, for a payload whose niche states its fact.
//   No door builds the empty value, so no payload gives empty_word, and the
//   store of a full Option of such a payload tests no word.
//
// Cell of one writer
//   Atomic<T, SoleWriter<Role, Brand>> names its writer in its type, and
//   each write takes the proof of that writer:
//
//     load_acquire()             the value, with acquire order, on each thread
//     load_owned(writer)         the value, with relaxed order, for the writer
//     store_release(writer, v)   stores v, with release order, for the writer
//
//   The holder of the proof is the only thread that writes the cell, so a
//   read by the writer reads a value that the same thread stored.  That read
//   needs no order.  A proof moves to a different thread only through a
//   handoff that orders it, such as a thread start, a join or a channel of
//   the base.  The last store of the old holder then happens before the
//   first read of the new holder.  The cell has no read-modify-write
//   operation: the writer reads with load_owned and stores with
//   store_release, with no locked instruction.
//
//   SoleWriter<Role, Brand> is the proof, a linear token of 8 bytes.
//   mint_sole_writer<Role>() is its one door, and each call site of the
//   door gives a fresh brand.  A brand is a call site: a mint in a loop
//   gives one type in each turn.  So each mint also takes a run-time id
//   (misc/12_10_2026_linear.md, phase B), and the token holds it.  The cell
//   takes its writer at construction and keeps the id of that writer.
//   load_owned and store_release compare the id of the proof with it, and a
//   proof of a different id ends the process.  So a token that leaves its
//   turn cannot read or write the cell of a different turn.  The cost is one
//   compare and one branch to a cold call at each read and each write of the
//   writer.
//
// Cell of an owner
//   Atomic<T, SoleWriterProof<Owner, Role>> names its writer in its type as
//   the counter of one writer of fixy/Mutation.h does, with no run-time id:
//
//     load_acquire()             the value, with acquire order, on each thread
//     load_owned(proof)          the value, with relaxed order, for the writer
//     store_release(proof, v)    stores v, with release order, for the writer
//
//   Only Owner makes the proof (the proof of the one writer of
//   foundation/SoleWriterProof.h), and the proof lives for one call of
//   Owner.  So the one writer of the cell is the code of Owner, and the type
//   carries the check that the cell of a SoleWriter makes at run time.  A
//   proof of another owner or another role has no overload.  Each cell of
//   one type takes the same proof type, so the owner keeps two cells apart
//   by its structure: each object of Owner reaches only its own cell.  The
//   comment of Owner states how.  The read and the write of the writer
//   compile to a plain load and a plain release store.
//
// Cell of one filler
//   Atomic<T, SoleFiller<Owner, Role>> is a slot that one thread fills and
//   each thread empties, such as a slot of a stash that a broker fills and
//   each allocator takes from.  It holds an Option<T>, and it starts empty:
//
//     load_acquire()             the Option, with acquire order
//     fill(proof, v)             fills an empty slot with v, with release
//                                order, and gives no value.  A full slot
//                                keeps its value, and the fill gives v back
//     take()                     empties the slot with one exchange, with
//                                acq_rel order, from any thread, and gives
//                                the value that it held
//
//   The fill takes the proof of the one writer of Owner and Role, as the
//   store of the cell of an owner does.  A taker only empties the slot, so a
//   slot that the filler reads empty stays empty until the filler stores.
//   The fill is then a load and a release store, with no locked instruction.
//   Each take is one exchange, so two takers never take one value, and the
//   release store of the fill publishes the writes before it to the taker.
//
// Count
//   Atomic<T, Counter> is a count that each thread adds to, for an integer
//   that is not bool.  No thread reads other data through it, so a change
//   of the count needs no order:
//
//     load_acquire()             the count, with acquire order
//     fetch_add_relaxed(d)       adds d, with relaxed order
//     fetch_sub_relaxed(d)       subtracts d, with relaxed order
//     fetch_max_relaxed(v)       stores v if v is larger, with relaxed order
//     fetch_min_relaxed(v)       stores v if v is smaller, with relaxed order
//     load_seed()                the seed of a loop of compare-and-swap steps
//
//   Each change is one atomic read-modify-write, so no addition is lost.  A
//   read takes the acquire order, as a read of each other cell does, because
//   a relaxed read is only for a value of the own thread.  On x86-64 a relaxed
//   and an acq_rel addition are the same locked instruction, and an acquire
//   load is a plain mov.  On aarch64 a relaxed addition has no barrier.  The
//   cell has no store and no step with release order, so no thread can
//   publish data through it.
//
// Seed of a count
//   A count of tickets, such as the head of a ring of many producers, takes
//   each ticket with a loop of compare-and-swap steps.  load_seed() reads the
//   count with relaxed order and gives a Seed of the count, which belongs to
//   the one count that made it:
//
//     seed.value()               the value that the seed read
//     seed.reload()              reads the count again, with relaxed order
//     seed.cas_weak_relaxed(d)   stores d if the count holds the value of the
//                                seed, weak, with relaxed order.  A failure
//                                reads the count into the seed
//
//   The seed gives its value, and the reason is the type of the count.  A
//   count has no store and no step with release order, so no write of the
//   count publishes data, and an acquire read of it synchronizes with
//   nothing.  A relaxed read of a count then misses no edge that the type
//   permits, and the value of a seed carries no data in each order.  A
//   protocol that publishes data through a word takes a cell of another
//   writer, whose reads take acquire order.  The compare-and-swap is a door
//   of the seed and not of the count, so a seed steps only the count that
//   made it.  The seed refers to its count, so it lives in one scope: it
//   does not copy and does not move, and a temporary count makes no seed.
//
// Claim of a thread
//   Atomic<ThreadIdentity, ThreadClaim> is the cell of a claim that one thread holds
//   at a time.  The cell reads the identity of the calling thread itself
//   (calling_thread_identity), so no door takes an identity, and each thread
//   stores only its own:
//
//     is_held_by_caller()        true when the calling thread holds the
//                                claim, with relaxed order
//     try_claim_by_caller()      claims the free cell for the calling thread,
//                                with acquire order, and gives false when a
//                                thread holds the claim
//     release_by_caller()        frees the claim of the calling thread, with
//                                release order
//     load_acquire()             the holder, with acquire order
//
//   The one relaxed read compares the holder with the identity of the
//   calling thread.  Only the calling thread stores its identity, and a
//   thread reads its own stores in order, so a read that gives that
//   identity reads the last store of the calling thread, and a read that
//   gives a different identity tells that the calling thread does not hold
//   the claim.  No door gives the holder with relaxed order.  A claim
//   acquires the release of the last holder, so each write of the last
//   holder happens before each access of the next one.
//
// CacheLine<T> aligns a cell to 64 bytes and pads it to a multiple of 64
// bytes, so the type states that no other data shares its cache line.
// *line and line->member borrow the cell.
//
// AtomicCell<T> holds for a cell of this family, of each writer.  A frame
// lends a run of such cells to many writers through share_atomic_cells of
// foundation/core/AtomicCells.h.
//
// Tally is a statistics counter of 64 bits over a count (the count).  add()
// is a relaxed fetch-add, and read() is an acquire load.  A value of a Tally
// orders no other data.
//
// Fence
//   fence_seq_cst() of foundation/core/AtomicWord.h is the fence of the
//   family, with the sequentially consistent order.  This header includes
//   it, so each cell and the fence come from one family.
//
// Wait
//   A cell has no wait and no notify of its own.  This header is in
//   foundation/core and cannot include a door of the kernel.  A thread waits
//   for a change of an Atomic<std::uint32_t> through the futex door of
//   fixy/os/Futex.h: wait, wake_one and wake_all, under the Block gate.  A
//   thread waits for each other condition through the event count of
//   fixy/concurrent/EventCount.h, and the cell of 64 bits is one of them,
//   because the futex of Linux reads only 32 bits.  Do not add a second wait
//   form.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Choice.h>
#include <foundation/core/MustBeGiven.h>
#include <foundation/core/Report.h>
#include <foundation/core/StatedValues.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

template <class T>
class atomic_word_key;

namespace detail {

// The annotation of the primary template of atomic_word.  A specialization
// does not carry it.
struct UndeclaredWord final {};

}  // namespace detail

// The reader of the word protocol of a value (the word of a value).  The
// primary template is empty and carries the annotation UndeclaredWord, so a
// class with no member of the protocol has no word.
template <class T>
struct[[= detail::UndeclaredWord{}]] atomic_word {};

namespace detail {

// A class that declares a member of the word protocol in its own definition.
// A class that names only some members declares a word that is not complete,
// and the gate of the protocol refuses it.
template <class T>
consteval bool declares_own_word_member() {
    bool is_declared = false;
    if constexpr (requires { &T::atomic_empty_word; }) {
        is_declared = is_declared || is_own_member(^^T::atomic_empty_word, ^^T);
    }
    if constexpr (requires { &T::to_atomic_word; }) {
        is_declared = is_declared || is_own_member(^^T::to_atomic_word, ^^T);
    }
    if constexpr (requires { &T::from_atomic_word; }) {
        is_declared = is_declared || is_own_member(^^T::from_atomic_word, ^^T);
    }
    if constexpr (requires { &T::is_atomic_word_of_niche; }) {
        is_declared = is_declared || is_own_member(^^T::is_atomic_word_of_niche, ^^T);
    }
    return is_declared;
}

template <class T>
concept NamesMemberWord = declares_own_word_member<T>();

// The word type of a class of the member protocol, when the class names one.
// A base of the reader, so a class with no word type gives a reader with no
// word_type, and the gate of the protocol refuses it with no hard error.
template <class T>
struct MemberWordType {};

template <class T>
    requires requires { typename T::atomic_word_type; }
struct MemberWordType<T> {
    using word_type = typename T::atomic_word_type;
};

// The empty word of a class of the member protocol: the constant that the
// class names, or the zero word of its word type when the class names no
// empty word.  A class that names an empty word that is no constant gives a
// reader with no empty_word.  A base of the reader, for the reason of
// MemberWordType.
template <class T>
struct MemberEmptyWord {};

template <class T>
    requires(
        !requires { T::atomic_empty_word; } && requires { typename T::atomic_word_type; })
struct MemberEmptyWord<T> {
    static constexpr typename T::atomic_word_type empty_word{};
};

template <class T>
    requires requires { typename std::bool_constant<(T::atomic_empty_word == T::atomic_empty_word)>; }
struct MemberEmptyWord<T> {
    static constexpr std::remove_cvref_t<decltype(T::atomic_empty_word)> empty_word = T::atomic_empty_word;
};

}  // namespace detail

// The reader of the members of the word protocol of a class.  Each member
// holds the shape of its member of the class in a constraint, so the gate of
// the protocol refuses a member of a wrong shape with no hard error.
template <class T>
    requires detail::NamesMemberWord<T>
struct atomic_word<T> : detail::MemberWordType<T>, detail::MemberEmptyWord<T> {
    [[nodiscard]] static constexpr auto to_word(T const& value) noexcept
        requires requires(T const& held) {
            { held.to_atomic_word() } noexcept -> std::same_as<typename T::atomic_word_type>;
        }
    {
        return value.to_atomic_word();
    }

    template <class Word>
        requires requires(atomic_word_key<T> const& held_key, Word held_word) {
            { T::from_atomic_word(held_key, held_word) } noexcept -> std::same_as<T>;
        }
    [[nodiscard]] static constexpr T from_word(atomic_word_key<T> const& key, Word word) noexcept {
        return T::from_atomic_word(key, word);
    }
};

namespace detail {

// The shape of each value of a cell: an object type, not an array and not
// cv-qualified.
template <class T>
concept AtomicObject = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

// A value that the cell holds as its own bits: trivially copyable, with one
// bit pattern for each value, and lock-free for each object of its size.
// The one bit pattern makes a compare-and-swap compare values: a type with
// padding, or a floating type with two zeros, has no such bits.
template <class T>
concept AtomicBitsValue = std::is_trivially_copyable_v<T> && std::has_unique_object_representations_v<T>
                       && __atomic_always_lock_free(sizeof(T), 0);

// The word of a word protocol: an integer, an enum or a pointer that the
// cell holds as its own bits.
template <class W>
concept AtomicWordType = AtomicBitsValue<W> && (std::is_integral_v<W> || std::is_enum_v<W> || std::is_pointer_v<W>);

// A type that declares a word: its atomic_word is the reader of its members,
// which does not carry the annotation of the primary template.
template <class T>
concept HasAtomicWord = !::foundation::reflect::carries_annotation(^^atomic_word<T>, ^^UndeclaredWord);

// The statement of the word of a stated payload in the protocol of a value.
enum class WordStatement : unsigned char {
    absent,  // the protocol states nothing, and the cell tests the word
    holds,  // a niche_statement of a header of the base, for a payload whose niche states its fact
    refused,  // each other statement, which the gate of the protocol refuses
};

// The statement of the word of a stated payload in the class T, in its own
// public member is_atomic_word_of_niche.  The caller makes sure that the
// value declares a word.  A statement of a base class is refused.  The read
// names the member and reads no list of the members of the class, for the
// reason that is_own_member of StatedValues.h gives.
template <class T>
consteval WordStatement word_statement_in() {
    if constexpr (requires { &T::is_atomic_word_of_niche; }) {
        constexpr std::meta::info statement = ^^T::is_atomic_word_of_niche;
        bool const is_held =
            states_empty_never_built<T> && is_own_member(statement, ^^T) && is_base_statement(statement);
        return is_held ? WordStatement::holds : WordStatement::refused;
    } else {
        return WordStatement::absent;
    }
}

template <class T>
inline constexpr WordStatement word_statement_v = word_statement_in<T>();

// The statement of the word of the class that the type reflects
// (word_statement_in).  The rule specialization-home refuses a specialization
// of word_statement_v outside this header.  Complexity: constant.
consteval WordStatement word_statement_of(std::meta::info type) {
    return std::meta::extract<WordStatement>(std::meta::substitute(^^word_statement_v, {std::meta::dealias(type)}));
}

// The members of a word protocol.  empty_word is a constant of the word
// type.  from_word takes the key of T, and no from_word of the reader and no
// from_atomic_word of T takes the word alone.  The reader of this header can
// hold an explicit specialization of the check file of this header, so the
// gate reads the two.  The cell copies the value out on each read and
// destroys no value.
template <class T>
concept AtomicWordMembers =
    HasAtomicWord<T> && AtomicWordType<typename atomic_word<T>::word_type>
    && std::same_as<std::remove_cv_t<decltype(atomic_word<T>::empty_word)>, typename atomic_word<T>::word_type>
    && requires { typename std::bool_constant<(atomic_word<T>::empty_word == atomic_word<T>::empty_word)>; }
    && requires(T const& value, atomic_word_key<T> const& key, typename atomic_word<T>::word_type word) {
           { atomic_word<T>::to_word(value) } noexcept -> std::same_as<typename atomic_word<T>::word_type>;
           { atomic_word<T>::from_word(key, word) } noexcept -> std::same_as<T>;
       } && !requires(typename atomic_word<T>::word_type word) {
           atomic_word<T>::from_word(word);
       } && !requires(typename atomic_word<T>::word_type word) {
           T::from_atomic_word(word);
       } && std::is_trivially_destructible_v<T> && std::is_nothrow_copy_constructible_v<T> && word_statement_of(^^T) != WordStatement::refused;

// An Option whose payload declares a word.  The cell derives the word of the
// Option from the word of the payload.  IsOption of Choice.h holds for an
// Option<X>, and option_payload_t of Choice.h gives its X.
template <class T>
concept OptionOfWordShape = IsOption<T> && HasAtomicWord<option_payload_t<T>>;

}  // namespace detail

// A complete word protocol of a value that has no bits of its own.  An
// Option of a payload with a word takes the word of the payload, so the
// protocol refuses a word of its own for that Option.
template <class T>
concept AtomicWordProtocol =
    detail::AtomicWordMembers<T> && !detail::AtomicBitsValue<T> && !detail::OptionOfWordShape<T>;

namespace detail {

// The three gates of a value.  Each value takes one road: the word that it
// declares, the word of the payload of an Option, or its own bits.  Each
// gate holds for a value of a different road, so the note of a refusal names
// the gate of the road of the value.

// A value that declares a word gives a complete protocol.
template <class T>
concept DeclaredWordIsComplete = !HasAtomicWord<T> || AtomicWordProtocol<T>;

// An Option of a payload that declares a word: the protocol of the payload
// is complete, and the Option copies and ends as a plain value does.
template <class T>
concept OptionOfWordIsComplete = HasAtomicWord<T> || !OptionOfWordShape<T>
                              || (AtomicWordProtocol<option_payload_t<T>> && !AtomicBitsValue<T>
                                  && std::is_trivially_destructible_v<T> && std::is_nothrow_copy_constructible_v<T>);

// A value with no word has bits of its own.
template <class T>
concept OtherValueHasOwnBits = HasAtomicWord<T> || OptionOfWordShape<T> || AtomicBitsValue<T>;

}  // namespace detail

// The value of an Atomic: an object type, not an array and not
// cv-qualified, that the cell holds through the word that it declares,
// through the word of the payload of an Option, or as its own bits.  Each
// value takes one of the three, so the cell gives each value one word.
template <class T>
concept AtomicValue = detail::AtomicObject<T> && detail::DeclaredWordIsComplete<T> && detail::OptionOfWordIsComplete<T>
                   && detail::OtherValueHasOwnBits<T>;

// An integral value that an addition, a subtraction, a maximum or a minimum
// can change.  A bool or an enum has no meaning for these operations.
template <class T>
concept AtomicCount = AtomicValue<T> && std::integral<T> && !std::same_as<T, bool>;

// An unsigned integral value that a bitwise operation can change.
template <class T>
concept AtomicBits = AtomicCount<T> && std::unsigned_integral<T>;

// The error of a compare-and-swap that stored nothing: the value that the
// cell held.  After a strong compare-and-swap it is not the expected value.
// A weak compare-and-swap can also fail when the cell holds the expected
// value, and the error then holds the expected value.
template <class T>
struct CasRefusal final {
    T observed = must_be_given<T, T>();
};

// The error of a compare-and-swap that stored nothing and reads with relaxed
// order on failure (Atomic::cas_seq_cst).  It holds no value: a relaxed read
// of a cell that publishes data is not a read for a value.
struct CasLost final {};

template <AtomicValue T, class Writer = void>
class Atomic;

// The writer of a count that each thread adds to with no order (the count).
// A count has no store and no step with release order, so no write of it
// publishes data, and an acquire read of it synchronizes with nothing.  So a
// relaxed read of a count misses no edge that the type permits, and the seed
// of a count gives its value (the seed of a count).
struct Counter final {};

// The writer of a claim cell: each thread that claims the cell stores only
// its own identity (the claim of a thread).
struct ThreadClaim final {};

// The writer of a cell of one filler and many takers (the cell of one
// filler).  The filler holds the proof of the one writer of Owner and Role
// (foundation/SoleWriterProof.h), and each other thread only takes.
template <class Owner, class Role>
struct SoleFiller final {};

// The identity of a thread: the address of its thread control block, which
// the thread pointer register holds.  Each live thread has its own block, so
// two live threads never have one identity, and one thread keeps its identity
// for its life.  The block of a live thread is never at address zero, so
// no_thread names no thread.  As a std::thread::id, a value can name a new
// thread after the thread that owned it ends, because the runtime can give its
// block to the new thread.  The identity is the same in each shared library.
enum class ThreadIdentity : std::uintptr_t {
    no_thread = 0,
};

// The identity of the calling thread: one read of the thread pointer.
[[nodiscard]] CRUCIBLE_INLINE ThreadIdentity calling_thread_identity() noexcept {
    return static_cast<ThreadIdentity>(__builtin_bit_cast(std::uintptr_t, __builtin_thread_pointer()));
}

// A cell of this family, of each writer: an Atomic of the base, not const,
// and not a class that holds one.  Each write to such a cell is one atomic
// operation, and the cell has no assignment.  So two threads can write one
// run of cells at the same time (share_atomic_cells of
// foundation/core/AtomicCells.h).  A class that holds a cell can add a plain
// member or an assignment, so the concept refuses it.
template <class T>
concept AtomicCell = detail::AtomicObject<T> && ::foundation::reflect::IsInstanceOf<T, ^^Atomic>;

namespace detail {

// The word of a value that the cell holds as its own bits.  An integer, an
// enum and a pointer go to the builtins as they are.  Each other value goes
// as the unsigned integer of its size, because the builtins take only those.
template <class T>
struct atomic_storage {
    using type = std::conditional_t<
        std::is_integral_v<T> || std::is_enum_v<T> || std::is_pointer_v<T>, T,
        std::conditional_t<sizeof(T) == 1, std::uint8_t,
                           std::conditional_t<sizeof(T) == 2, std::uint16_t,
                                              std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>>;
};

// The word of a value that declares a word.
template <class T>
    requires HasAtomicWord<T>
struct atomic_storage<T> {
    using type = typename atomic_word<T>::word_type;
};

// The word of an Option of a payload that declares a word: the word of the
// payload.
template <class T>
    requires(!HasAtomicWord<T> && OptionOfWordShape<T>)
struct atomic_storage<T> {
    using type = typename atomic_word<option_payload_t<T>>::word_type;
};

template <class T, class Codec>
class AtomicWordCell;

// The word of a value, and the value of a word.  Each value round-trips
// through its word.  The members are private, and only the cells of this
// family call them, so only a cell makes a key and a value from a word.
template <class T>
class atomic_codec {
    using storage_type = typename atomic_storage<T>::type;

    template <class U, class Codec>
    friend class AtomicWordCell;

    [[nodiscard]] static constexpr storage_type to_storage_(T const& value) noexcept {
        if constexpr (HasAtomicWord<T>) {
            return atomic_word<T>::to_word(value);
        } else if constexpr (OptionOfWordShape<T>) {
            using Payload = option_payload_t<T>;
            return value.match([](Payload const& payload) noexcept { return payload_word_(payload); },
                               []() noexcept { return atomic_word<Payload>::empty_word; });
        } else if constexpr (std::same_as<storage_type, T>) {
            return value;
        } else {
            return __builtin_bit_cast(storage_type, value);
        }
    }

    [[nodiscard]] static constexpr T from_storage_(storage_type word) noexcept {
        if constexpr (HasAtomicWord<T>) {
            return atomic_word<T>::from_word(atomic_word_key<T>{}, word);
        } else if constexpr (OptionOfWordShape<T>) {
            using Payload = option_payload_t<T>;
            if (word == atomic_word<Payload>::empty_word) return T{};
            return T::some(atomic_word<Payload>::from_word(atomic_word_key<Payload>{}, word));
        } else if constexpr (std::same_as<storage_type, T>) {
            return word;
        } else {
            return __builtin_bit_cast(T, word);
        }
    }

    // The word of the payload of a full Option.  The empty word would read
    // back as an empty Option, so a protocol that gives it ends the process.
    // A protocol of the word of a stated payload gives the empty word only for
    // the empty value of the niche, which no door builds, so its payload gets
    // no test.
    template <class Payload>
    [[nodiscard]] static constexpr storage_type payload_word_(Payload const& payload) noexcept {
        storage_type const word = atomic_word<Payload>::to_word(payload);
        if constexpr (word_statement_of(^^Payload) != WordStatement::holds) {
            if (word == atomic_word<Payload>::empty_word) [[unlikely]] {
                fatal("atomic_word: to_word gave empty_word for the payload of a full Option, and the cell would read "
                      "the Option back as empty");
            }
        }
        return word;
    }
};

// The codec of a count: an integer is its own word.
template <class T>
class atomic_count_codec {
    using storage_type = T;

    template <class U, class Codec>
    friend class AtomicWordCell;

    [[nodiscard]] static constexpr T to_storage_(T value) noexcept { return value; }
    [[nodiscard]] static constexpr T from_storage_(T word) noexcept { return word; }
};

// The memory order of a read-modify-write door of a cell: relaxed or
// acq_rel.  A fetch of an extreme reads the cell first with acquire order
// for acq_rel, and with relaxed order for relaxed.
template <WordOrder Order>
concept StepOrder = Order == WordOrder::relaxed || Order == WordOrder::acq_rel;

// The value that a fetch of an extreme keeps: the larger or the smaller.
enum class AtomicExtreme : unsigned char {
    max,
    min,
};

// The storage word of a cell of this family.  Each form of Atomic holds one
// as its member cell_, and each public door of a form is one call into it.
// The cell is a member and no base, because the escape walk reads no base
// class.  Codec gives the word of a value and the value of a word.  Each
// door is one call of a raw door of foundation/core/AtomicWord.h, one atomic
// instruction, and the fetch of an extreme is one loop of compare-and-swap
// operations, as the fallback of std::atomic is.
template <class T, class Codec>
class AtomicWordCell {
    using storage_type = typename Codec::storage_type;

    alignas(sizeof(storage_type)) storage_type word_{};

public:
    constexpr AtomicWordCell() noexcept
        requires std::is_nothrow_default_constructible_v<T>
        : word_{Codec::to_storage_(T{})} {}

    explicit constexpr AtomicWordCell(T initial) noexcept : word_{Codec::to_storage_(initial)} {}

    [[nodiscard]] T load_acquire() const noexcept { return Codec::from_storage_(load_word<WordOrder::acquire>(word_)); }

    [[nodiscard]] T load_relaxed() const noexcept { return Codec::from_storage_(load_word<WordOrder::relaxed>(word_)); }

    void store_release(T value) noexcept { store_word<WordOrder::release>(word_, Codec::to_storage_(value)); }

    [[nodiscard]] T exchange_acq_rel(T value) noexcept {
        return Codec::from_storage_(exchange_word<WordOrder::acq_rel>(word_, Codec::to_storage_(value)));
    }

    // A failure reads the cell with acquire order, and its error holds the
    // value that it read.
    template <CasStrength Strength>
    [[nodiscard]] Result<Unit, CasRefusal<T>> cas_acq_rel(T expected, T desired) noexcept {
        storage_type observed = Codec::to_storage_(expected);
        if (compare_exchange_word<Strength, WordOrder::acq_rel, WordOrder::acquire>(word_, observed,
                                                                                    Codec::to_storage_(desired))) {
            return Unit{};
        }
        return err(CasRefusal<T>{Codec::from_storage_(observed)});
    }

    // A compare-and-swap whose failure gives no value: true when it stored.
    template <CasStrength Strength, WordOrder Success, WordOrder Failure>
    [[nodiscard]] bool cas_blind(T expected, T desired) noexcept {
        storage_type observed = Codec::to_storage_(expected);
        return compare_exchange_word<Strength, Success, Failure>(word_, observed, Codec::to_storage_(desired));
    }

    // A compare-and-swap of an integer, which is its own word.  A failure
    // writes the value that it read into expected.
    template <CasStrength Strength, WordOrder Success, WordOrder Failure>
        requires std::same_as<storage_type, T>
    [[nodiscard]] bool cas_seen(T& expected, T desired) noexcept {
        return compare_exchange_word<Strength, Success, Failure>(word_, expected, desired);
    }

    // Unsigned arithmetic wraps, and signed arithmetic of an atomic operation
    // wraps too.  An integer is its own word, so these doors take no codec.
    template <WordOrder Order>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_add(T delta) noexcept {
        return fetch_add_word<Order>(word_, delta);
    }

    template <WordOrder Order>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_sub(T delta) noexcept {
        return fetch_sub_word<Order>(word_, delta);
    }

    template <WordOrder Order>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_or(T bits) noexcept {
        return fetch_or_word<Order>(word_, bits);
    }

    template <WordOrder Order>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_and(T bits) noexcept {
        return fetch_and_word<Order>(word_, bits);
    }

    template <WordOrder Order>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_xor(T bits) noexcept {
        return fetch_xor_word<Order>(word_, bits);
    }

    // GCC has no builtin for a maximum or a minimum.  A value that does not
    // change the cell writes nothing, and the door is then one load.
    template <WordOrder Order, AtomicExtreme Kind>
        requires std::same_as<storage_type, T> && StepOrder<Order>
    [[nodiscard]] T fetch_extreme(T value) noexcept {
        constexpr WordOrder read_order = Order == WordOrder::acq_rel ? WordOrder::acquire : WordOrder::relaxed;
        T observed = load_word<read_order>(word_);
        while ((Kind == AtomicExtreme::max ? observed < value : value < observed)
               && !compare_exchange_word<CasStrength::weak, Order, read_order>(word_, observed, value)) {}
        return observed;
    }
};

}  // namespace detail

// The key of from_atomic_word (the word of a value).  Only a cell of this
// family makes one, and the key of T opens only the from_atomic_word of T.
// The protocol takes the key by reference, as the niche protocol of Choice.h
// takes its key, so nothing copies one.  Both constructors are user-provided
// and private, so std::bit_cast and a lifetime start over bytes build no key.
template <class T>
class [[nodiscard]] atomic_word_key final {
    template <class U>
    friend class detail::atomic_codec;

    constexpr atomic_word_key() noexcept {}
    constexpr atomic_word_key(atomic_word_key const&) noexcept {}

public:
    atomic_word_key& operator=(atomic_word_key const&) = delete("a word key lives for one call of the word protocol");

    // The mark of a key of the base (the check of the statement of
    // foundation/core/Choice.h).  A cell holds only words that to_atomic_word
    // gave, so from_atomic_word of a stated payload, which takes this key,
    // builds no empty value.
    static constexpr niche_statement is_niche_voucher{};
};

namespace detail {

// The role of a sole writer: an empty class that is not cv-qualified.  A role
// names a kind of cell, such as the head of a ring.
template <class Role>
concept SoleWriterRole =
    std::is_class_v<Role> && std::is_empty_v<Role> && !std::is_const_v<Role> && !std::is_volatile_v<Role>;

// The template arguments of mint_sole_writer: a role and no other argument.
// A second argument would name the brand of a writer that the caller holds.
template <class Role, class... Arguments>
concept SoleWriterMint = SoleWriterRole<Role> && sizeof...(Arguments) == 0;

}  // namespace detail

template <class Role, class Brand>
class SoleWriter;

// The one door to a sole writer.  The fresh brand is the last template
// parameter, after a pack, so an explicit second argument goes into the pack,
// and the constraint refuses it.  The result type holds the brand in
// undeducible_brand_t, so no type sets the brand by deduction.  An address of
// the mint with a target type that names a held brand then matches no
// specialization, and the declared type of an explicit specialization sets
// no brand, so no specialization becomes a friend of the key.  Each call
// takes the next run-time id of the process, with one atomic add, so the
// mint runs only at run time.
template <class Role, class... Arguments, class Brand = CRUCIBLE_FRESH_BRAND>
    requires detail::SoleWriterMint<Role, Arguments...>
[[nodiscard]] SoleWriter<Role, ::foundation::brand::undeducible_brand_t<Brand>> mint_sole_writer() noexcept;

// The key of the constructor of a sole writer.  Only mint_sole_writer makes
// one, and no explicit specialization of the mint matches its declaration.
// The two constructors are user-provided, so std::bit_cast and a lifetime
// start over bytes build no key.  The key stays in this namespace, because a
// friend declaration in a nested namespace would declare a different mint
// there.
class sole_writer_key final {
    constexpr sole_writer_key() noexcept {}

public:
    constexpr sole_writer_key(sole_writer_key const&) noexcept {}

private:
    template <class Role, class... Arguments, class Brand>
        requires detail::SoleWriterMint<Role, Arguments...>
    friend SoleWriter<Role, ::foundation::brand::undeducible_brand_t<Brand>> mint_sole_writer() noexcept;
};

// The proof of the one thread that writes a cell (the cell of one writer).
// The token holds the run-time id of its mint, 8 bytes, and only the cells of
// this family read it.  A move gives the id to the target and leaves the id 0
// in the source.  No mint gives 0, and no cell takes a writer of 0, so a
// moved-from token authorizes no operation.  The move constructor is then
// user-provided, so the ABI passes a token by value in memory.  Each cell
// takes its writer by const reference, so the code of a cell does not change.
// The token is not trivially copyable, so std::bit_cast builds no token.  The
// annotation no_start_over_bytes refuses the checked lifetime start of
// foundation/Lifetime.h.
//
// The id is no record of a move.  The rule must-consume refuses a use of a
// moved-from token at compile time, as for each linear token, so a Permission
// and a Capability hold no byte.  The id stays because two runs of one mint
// site give two tokens of one type, and no type tells them apart (fact 2 of
// foundation/Brand.h).  Only the compare of the id keeps the writer of one
// cell from the cell of the other run.
//
// A token moves to another thread, and its holder there is the one writer.
// Two threads that read one token through a reference to const would both
// pass the check of the id, and both write the cell.  So the token is not
// Shareable (foundation/Transfer.h), and a door of concurrent threads refuses
// a body that borrows it.
template <class Role, class Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]]
                   [[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::transfer::not_shareable{}]]
    SoleWriter final {
    static_assert(detail::SoleWriterRole<Role>, "SoleWriter<Role, Brand>: the role names a kind of cell, such as the "
                                                "head of a ring.  It must be an empty class that is not cv-qualified.");
    static_assert(::foundation::brand::IsFreshBrand<Brand>,
                  "SoleWriter<Role, Brand>: the brand is the identity of one writer.  DefaultBrand would give each "
                  "writer of the role one type, so the writer of one cell could write a different cell.  Mint the "
                  "writer with mint_sole_writer<Role>().");

    // The run-time id of the mint of this token.  The cell of the writer
    // keeps the same id.
    std::uint64_t identity_ = 0;

    template <AtomicValue T, class Writer>
    friend class Atomic;

public:
    using brand_type = Brand;

    // A writer of the run-time id, with the key that only the mint makes.
    [[nodiscard]] constexpr SoleWriter(sole_writer_key const& /*key*/, std::uint64_t identity) noexcept
        : identity_{identity} {}

    SoleWriter(SoleWriter const&) = delete("SoleWriter: a copy gives the cell a second writer, and load_owned then "
                                           "reads a value that a different thread stores.  Move the writer.");
    SoleWriter& operator=(SoleWriter const&) = delete("SoleWriter: a copy gives the cell a second writer.");

    [[nodiscard]] constexpr SoleWriter(SoleWriter&& other) noexcept : identity_{other.identity_} {
        other.identity_ = 0;
    }

    // The source gives its id up before the target takes it, so a self move
    // keeps the id.
    constexpr SoleWriter& operator=(SoleWriter&& other) noexcept {
        std::uint64_t const taken = other.identity_;
        other.identity_ = 0;
        identity_ = taken;
        return *this;
    }
    ~SoleWriter() = default;

private:
    // A writer lives in a scope, a handle or a parameter.  A new-expression
    // gives it storage that no scope ends, and each copy of the pointer
    // reaches the one token.  The class operator new hides each global form,
    // and it is private, so it is no part of the public surface.
    static void* operator new(std::size_t) = delete("a SoleWriter lives in a scope or a handle, not on the heap");
    static void* operator new[](std::size_t) = delete("a SoleWriter lives in a scope or a handle, not on the heap");
    static void operator delete(void*) = delete("a SoleWriter lives in a scope or a handle, not on the heap");
    static void operator delete[](void*) = delete("a SoleWriter lives in a scope or a handle, not on the heap");
};

// The writer of a cell: void for a cell that each thread can write, Counter
// for a count that each thread adds to, ThreadClaim for the claim of a
// thread, a SoleWriter for a cell of one writer, a SoleWriterProof for the
// cell of an owner, or a SoleFiller for the cell of one filler.  Each step of
// a cell is atomic, so two threads read and write one cell at the same time.
// A value that one thread stores, another loads, so the cell is a cell of its
// payload: it holds each transfer property when T is Sendable
// (foundation/Transfer.h).
template <AtomicValue T, class Writer>
class[[= ::foundation::transfer::payload_cell{}]] Atomic : ::foundation::Pinned<Atomic<T, Writer>> {
    static_assert(std::is_void_v<Writer>,
                  "Atomic<T, Writer>: the writer is void, for a cell that each thread can write, Counter, for a "
                  "count that each thread adds to, ThreadClaim, for the claim of a thread, SoleWriter<Role, "
                  "Brand>, for a cell of one writer, SoleWriterProof<Owner, Role>, for the cell of an owner, or "
                  "SoleFiller<Owner, Role>, for the cell of one filler of a value whose Option is an AtomicValue.");

    detail::AtomicWordCell<T, detail::atomic_codec<T>> cell_{};

public:
    using value_type = T;
    // The sure room of the cell in a proof of a wait (foundation/alloc/PlaceFacts.h): it holds one
    // content, such as a link or a signal.  A store waits for no reader, and it replaces a content that
    // nobody read.  So each loop over the cell must let a reader take it before the next store.
    static constexpr std::size_t sure_room = 1;

    constexpr Atomic() noexcept
        requires std::is_nothrow_default_constructible_v<T>
        : cell_{} {}

    explicit constexpr Atomic(T initial) noexcept : cell_{initial} {}

    [[nodiscard]] T load_acquire() const noexcept { return cell_.load_acquire(); }

    void store_release(T value) noexcept { cell_.store_release(value); }

    [[nodiscard]] T exchange_acq_rel(T value) noexcept { return cell_.exchange_acq_rel(value); }

    // A strong compare-and-swap: it fails only when the cell holds a value
    // other than expected.  A failure reads the cell with acquire order, and
    // its error holds the value that it read.
    [[nodiscard]] Result<Unit, CasRefusal<T>> cas_acq_rel(T expected, T desired) noexcept {
        return cell_.template cas_acq_rel<detail::CasStrength::strong>(expected, desired);
    }

    // A weak compare-and-swap: it can fail when the cell holds expected, so
    // a caller runs it in a loop that reads the cell again.  On x86-64 it is
    // the same lock cmpxchg as the strong form.  On aarch64 it is one pair of
    // exclusive load and store, with no loop of its own.
    [[nodiscard]] Result<Unit, CasRefusal<T>> cas_weak_acq_rel(T expected, T desired) noexcept {
        return cell_.template cas_acq_rel<detail::CasStrength::weak>(expected, desired);
    }

    // A strong compare-and-swap with the sequentially consistent order on
    // success and the relaxed order on failure: the claim of the top of the
    // Chase-Lev deque (Le, Pop, Cohen and Zappa Nardelli, PPoPP 2013).  The
    // seq_cst steps of the cells and fence_seq_cst make one total order, and
    // the two threads that race for one item read that order.  A failure only
    // gives up, and it reads with relaxed order, so its error holds no value.
    // On x86-64 it is the same lock cmpxchg as cas_acq_rel.
    [[nodiscard]] Result<Unit, CasLost> cas_seq_cst(T expected, T desired) noexcept {
        if (cell_.template cas_blind<detail::CasStrength::strong, detail::WordOrder::seq_cst,
                                     detail::WordOrder::relaxed>(expected, desired)) {
            return Unit{};
        }
        return err(CasLost{});
    }

    // Unsigned arithmetic wraps, and signed arithmetic of an atomic
    // operation wraps too.
    [[nodiscard]] T fetch_add_acq_rel(T delta) noexcept
        requires AtomicCount<T>
    {
        return cell_.template fetch_add<detail::WordOrder::acq_rel>(delta);
    }

    [[nodiscard]] T fetch_sub_acq_rel(T delta) noexcept
        requires AtomicCount<T>
    {
        return cell_.template fetch_sub<detail::WordOrder::acq_rel>(delta);
    }

    [[nodiscard]] T fetch_or_acq_rel(T bits) noexcept
        requires AtomicBits<T>
    {
        return cell_.template fetch_or<detail::WordOrder::acq_rel>(bits);
    }

    [[nodiscard]] T fetch_and_acq_rel(T bits) noexcept
        requires AtomicBits<T>
    {
        return cell_.template fetch_and<detail::WordOrder::acq_rel>(bits);
    }

    [[nodiscard]] T fetch_xor_acq_rel(T bits) noexcept
        requires AtomicBits<T>
    {
        return cell_.template fetch_xor<detail::WordOrder::acq_rel>(bits);
    }

    // A value that does not change the cell writes nothing, and the operation
    // is then an acquire load.
    [[nodiscard]] T fetch_max_acq_rel(T value) noexcept
        requires AtomicCount<T>
    {
        return cell_.template fetch_extreme<detail::WordOrder::acq_rel, detail::AtomicExtreme::max>(value);
    }

    [[nodiscard]] T fetch_min_acq_rel(T value) noexcept
        requires AtomicCount<T>
    {
        return cell_.template fetch_extreme<detail::WordOrder::acq_rel, detail::AtomicExtreme::min>(value);
    }
};

namespace detail {

// The next run-time id of the process.  mint_sole_writer() and mint_identity()
// of foundation/core/Identity.h take it, so no two mints give one id.  No id is
// 0, because 0 is the id of a moved-from writer and of an emptied right.  The ids
// come from the domain identity_ids of foundation/IdBatch.h, in a batch for
// each thread.  The take claims no thread slot, so a mint registers no hook of
// the end of its thread.  This header is below that one, so the take is out of
// line, in src/foundation/IdBatch.cpp.  The ids of two threads do not keep the
// order of their mints, so a reader compares an id only for equality.
// Complexity: one call, and one fetch_add of the domain for each batch of the
// ids of a thread.
[[nodiscard]] std::uint64_t take_identity_word() noexcept;

}  // namespace detail

template <class Role, class... Arguments, class Brand>
    requires detail::SoleWriterMint<Role, Arguments...>
[[nodiscard]] SoleWriter<Role, ::foundation::brand::undeducible_brand_t<Brand>> mint_sole_writer() noexcept {
    return SoleWriter<Role, Brand>{sole_writer_key{}, detail::take_identity_word()};
}

// The cell of one writer (the cell of one writer).  The parameter of the
// brand has the name Identity, so the rule erased-brand reads no brand of the
// primary template here.
//
// The cell hands its value to each reader, so it is a cell of its payload
// (foundation/Transfer.h).
template <AtomicValue T, class Role, class Identity>
class[[= ::foundation::transfer::payload_cell{}]]
    Atomic<T, SoleWriter<Role, Identity>> : ::foundation::Pinned<Atomic<T, SoleWriter<Role, Identity>>> {
    static_assert(detail::SoleWriterRole<Role>, "Atomic<T, SoleWriter<Role, Brand>>: the role names a kind of cell.  "
                                                "It must be an empty class that is not cv-qualified.");
    static_assert(::foundation::brand::IsFreshBrand<Identity>,
                  "Atomic<T, SoleWriter<Role, Brand>>: the brand is the identity of one writer.  DefaultBrand would "
                  "give each writer of the role one type, so the writer of one cell could write a different cell.");

    detail::AtomicWordCell<T, detail::atomic_codec<T>> cell_{};
    // The run-time id of the writer that the constructor took.
    std::uint64_t writer_identity_ = 0;

    // The id of the writer that builds the cell.  A moved-from writer holds 0,
    // and a cell of 0 would take each moved-from writer, so the build ends the
    // process.
    [[nodiscard]] static constexpr std::uint64_t builder_identity_(SoleWriter<Role, Identity> const& writer) noexcept {
        if (writer.identity_ == 0) [[unlikely]] {
            fatal("Atomic<T, SoleWriter<Role, Brand>>: a moved-from writer built the cell.  A move gives the id of the "
                  "writer to its target, so build the cell with the target.");
        }
        return writer.identity_;
    }

    // Each read and each write of the writer shows a proof of the id of the
    // cell.  A proof of a different id comes from a different run of the mint
    // site of the writer, such as a different turn of a loop.  A moved-from
    // writer holds 0, which no cell holds.
    //
    // The compare stays at run time because of fact 2 of foundation/Brand.h:
    // two runs of one mint site give two tokens of one type, and no type
    // tells them apart.  A token that held a Ref to its cell would need no
    // id, but it would be a borrow.  HoldsNoBorrow of foundation/core/
    // Choice.h refuses a borrow in a thread task, and a thread task is how a
    // writer goes to its thread.  A cell that the code of one owner writes
    // takes the cell of an owner below, with no compare.
    // The check stands for fact 2 of foundation/Brand.h, because no type tells two runs of one site apart.
    void expect_writer_(SoleWriter<Role, Identity> const& writer) const noexcept {
        if (writer.identity_ != writer_identity_) [[unlikely]] {
            fatal("Atomic<T, SoleWriter<Role, Brand>>: a writer of a different run of the mint site used the cell.  "
                  "Each run of one mint site gives one brand, and the cell keeps the run-time id of the writer that "
                  "built it.");
        }
    }

public:
    using value_type = T;

    explicit constexpr Atomic(SoleWriter<Role, Identity> const& writer) noexcept
        requires std::is_nothrow_default_constructible_v<T>
        : cell_{}, writer_identity_{builder_identity_(writer)} {}

    constexpr Atomic(SoleWriter<Role, Identity> const& writer, T initial) noexcept
        : cell_{initial}, writer_identity_{builder_identity_(writer)} {}

    // A read on each thread, with acquire order.  It pairs with each
    // store_release of the writer.
    [[nodiscard]] T load_acquire() const noexcept { return cell_.load_acquire(); }

    // The read of the writer.  Each value of the cell is a value that the
    // holder of the proof stored, so the read needs no order.
    [[nodiscard]] T load_owned(SoleWriter<Role, Identity> const& writer) const noexcept {
        expect_writer_(writer);
        return cell_.load_relaxed();
    }

    void store_release(SoleWriter<Role, Identity> const& writer, T value) noexcept {
        expect_writer_(writer);
        cell_.store_release(value);
    }
};

// The cell of an owner (the cell of an owner).  The cell hands its value to
// each reader, so it is a cell of its payload (foundation/Transfer.h).  The
// build takes no proof: no other thread reads the cell before its owner
// hands it out.
template <AtomicValue T, class Owner, class Role>
class[[= ::foundation::transfer::payload_cell{}]] Atomic<T, ::foundation::SoleWriterProof<Owner, Role>>
    : ::foundation::Pinned<Atomic<T, ::foundation::SoleWriterProof<Owner, Role>>> {
    using proof_type = ::foundation::SoleWriterProof<Owner, Role>;

    detail::AtomicWordCell<T, detail::atomic_codec<T>> cell_{};

public:
    using value_type = T;

    constexpr Atomic() noexcept
        requires std::is_nothrow_default_constructible_v<T>
        : cell_{} {}

    explicit constexpr Atomic(T initial) noexcept : cell_{initial} {}

    // A read on each thread, with acquire order.  It pairs with each
    // store_release of the owner.
    [[nodiscard]] T load_acquire() const noexcept { return cell_.load_acquire(); }

    // The read of the owner.  Each value of the cell is a value that the
    // owner stored, so the read needs no order.
    [[nodiscard]] T load_owned(proof_type const& /*proof*/) const noexcept { return cell_.load_relaxed(); }

    void store_release(proof_type const& /*proof*/, T value) noexcept { cell_.store_release(value); }
};

// The cell of one filler (the cell of one filler).  It holds an Option of
// its value, and it starts empty.  The cell hands its value to a taker, so
// it is a cell of its payload (foundation/Transfer.h).
template <AtomicValue T, class Owner, class Role>
    requires AtomicValue<Option<T>>
class[[= ::foundation::transfer::payload_cell{}]]
    Atomic<T, SoleFiller<Owner, Role>> : ::foundation::Pinned<Atomic<T, SoleFiller<Owner, Role>>> {
    using proof_type = ::foundation::SoleWriterProof<Owner, Role>;

    detail::AtomicWordCell<Option<T>, detail::atomic_codec<Option<T>>> cell_{};

public:
    using value_type = T;

    constexpr Atomic() noexcept : cell_{} {}

    // The value of the slot, or no value for an empty slot, with acquire
    // order, on each thread.
    [[nodiscard]] Option<T> load_acquire() const noexcept { return cell_.load_acquire(); }

    // Fills an empty slot with value, with release order, and gives no
    // value.  A full slot keeps its value, and the fill gives value back.
    // Only the filler fills, and a taker only empties, so a slot that the
    // filler reads empty stays empty until its store: a load and a store,
    // with no locked instruction.
    [[nodiscard]] Option<T> fill(proof_type const& /*proof*/, T value) noexcept {
        if (cell_.load_acquire().is_some()) return Option<T>::some(value);
        cell_.store_release(Option<T>::some(value));
        return Option<T>{};
    }

    // Takes the value of the slot and leaves the slot empty, from any thread,
    // with one exchange of acq_rel order.  No value for an empty slot.  Two
    // takers never take one value.
    [[nodiscard]] Option<T> take() noexcept { return cell_.exchange_acq_rel(Option<T>{}); }
};

// The cell of a count (the count).  An integer is its own word, so the cell
// holds the value with no codec.  It is a cell of its payload
// (foundation/Transfer.h).
template <AtomicValue T>
class[[= ::foundation::transfer::payload_cell{}]] Atomic<T, Counter> : ::foundation::Pinned<Atomic<T, Counter>> {
    static_assert(AtomicCount<T>, "Atomic<T, Counter>: a count is an integer that is not bool, because only an "
                                  "integer has an addition.");

    detail::AtomicWordCell<T, detail::atomic_count_codec<T>> cell_{};

public:
    using value_type = T;

    // The seed of a loop of compare-and-swap steps on one count (the seed of
    // a count).  It reads its count when it is built, so it holds a value that
    // its count gave, and the swap is a door of the seed, so a seed steps only
    // its own count.  The seed refers to its count, so it does not copy and
    // does not move, a temporary count makes no seed, and it lives in the
    // scope of its loop.
    class [[nodiscard]] Seed final {
        Atomic& count_;
        T value_;

    public:
        // The seed of count: one read of the count with relaxed order.
        explicit Seed(Atomic& count) noexcept : count_{count}, value_{count.cell_.load_relaxed()} {}

        Seed(Seed const&) = delete("a seed belongs to one loop of one count, so a copy steps nothing new");
        Seed& operator=(Seed const&) = delete("a seed belongs to one loop of one count");
        ~Seed() = default;

        // The value that the seed read.  A count publishes no data, so the
        // value carries none (the seed of a count).
        [[nodiscard]] constexpr T value() const noexcept { return value_; }

        // Reads the count again, with relaxed order.
        void reload() noexcept { value_ = count_.cell_.load_relaxed(); }

        // A weak compare-and-swap with relaxed order: it stores desired and
        // gives true when the count holds the value of the seed.  It can fail
        // when the count holds that value, so a caller runs it in a loop.  A
        // failure reads the count into the seed.  The swap reads and writes a
        // local, so the compiler keeps the value in a register, as for a local
        // of a raw swap.
        [[nodiscard]] bool cas_weak_relaxed(T desired) noexcept {
            T observed = value_;
            bool const is_stored = count_.cell_.template cas_seen<detail::CasStrength::weak, detail::WordOrder::relaxed,
                                                                  detail::WordOrder::relaxed>(observed, desired);
            value_ = observed;
            return is_stored;
        }

    private:
        // A seed lives in the scope of its loop.  A new-expression gives it
        // storage that no scope ends, and its count can end first.
        static void* operator new(std::size_t) = delete("a seed lives in the scope of its loop");
        static void* operator new[](std::size_t) = delete("a seed lives in the scope of its loop");
        static void operator delete(void*) = delete("a seed lives in the scope of its loop");
        static void operator delete[](void*) = delete("a seed lives in the scope of its loop");
    };

    constexpr Atomic() noexcept = default;

    explicit constexpr Atomic(T initial) noexcept : cell_{initial} {}

    [[nodiscard]] T load_acquire() const noexcept { return cell_.load_acquire(); }

    // The seed of a loop of compare-and-swap steps on this count, with
    // relaxed order (the seed of a count).  The seed refers to the count, so
    // a temporary count makes no seed.
    [[nodiscard]] Seed load_seed() & noexcept { return Seed{*this}; }
    Seed load_seed() && = delete("a seed refers to its count, and a temporary count ends at the end of the full "
                                 "expression");

    // Unsigned arithmetic wraps, and signed arithmetic of an atomic
    // operation wraps too.
    [[nodiscard]] T fetch_add_relaxed(T delta) noexcept {
        return cell_.template fetch_add<detail::WordOrder::relaxed>(delta);
    }

    [[nodiscard]] T fetch_sub_relaxed(T delta) noexcept {
        return cell_.template fetch_sub<detail::WordOrder::relaxed>(delta);
    }

    // A loop of weak compare-and-swap operations, as fetch_max_acq_rel is.
    // A value that does not change the count writes nothing.
    [[nodiscard]] T fetch_max_relaxed(T value) noexcept {
        return cell_.template fetch_extreme<detail::WordOrder::relaxed, detail::AtomicExtreme::max>(value);
    }

    [[nodiscard]] T fetch_min_relaxed(T value) noexcept {
        return cell_.template fetch_extreme<detail::WordOrder::relaxed, detail::AtomicExtreme::min>(value);
    }
};

// The cell of a claim that one thread holds at a time (the claim of a
// thread).  The cell hands its holder to each reader, so it is a cell of its
// payload (foundation/Transfer.h).
template <AtomicValue T>
class[[= ::foundation::transfer::payload_cell{}]]
    Atomic<T, ThreadClaim> : ::foundation::Pinned<Atomic<T, ThreadClaim>> {
    static_assert(std::same_as<T, ThreadIdentity>,
                  "Atomic<T, ThreadClaim>: a claim cell holds the identity of the thread that holds the claim, so T "
                  "is ThreadIdentity.");

    detail::AtomicWordCell<ThreadIdentity, detail::atomic_codec<ThreadIdentity>> cell_{ThreadIdentity::no_thread};

    [[noreturn]] CRUCIBLE_COLD static void report_release_of_foreign_claim_() noexcept {
        fatal("Atomic<ThreadIdentity, ThreadClaim>: a thread released a claim that it does not hold.  Only the holder "
              "of a claim frees it.");
    }

public:
    using value_type = ThreadIdentity;

    // A free cell: no thread holds the claim.
    constexpr Atomic() noexcept = default;

    // True when the calling thread holds the claim, with relaxed order.  Only
    // the calling thread stores its own identity, so the compare reads its
    // own last store, and a different identity tells that it holds no claim
    // (the claim of a thread).
    [[nodiscard]] bool is_held_by_caller() const noexcept { return cell_.load_relaxed() == calling_thread_identity(); }

    // Claims the free cell for the calling thread, with acquire order on
    // success, so each write of the last holder happens before each access of
    // the calling thread.  False when a thread holds the claim, and then the
    // cell does not change.  A failure reads with relaxed order and gives no
    // holder.
    [[nodiscard]] bool try_claim_by_caller() noexcept {
        return cell_
            .template cas_blind<detail::CasStrength::strong, detail::WordOrder::acquire, detail::WordOrder::relaxed>(
                ThreadIdentity::no_thread, calling_thread_identity());
    }

    // Frees the claim of the calling thread, with release order.  A thread
    // that does not hold the claim ends the process, in each build.
    void release_by_caller() noexcept {
        if (!is_held_by_caller()) [[unlikely]] {
            report_release_of_foreign_claim_();
        }
        cell_.store_release(ThreadIdentity::no_thread);
    }

    // The holder, or none, with acquire order.
    [[nodiscard]] ThreadIdentity load_acquire() const noexcept { return cell_.load_acquire(); }

    ThreadIdentity load_relaxed() const noexcept = delete(
        "a claim cell gives no holder with relaxed order: a relaxed read of a value of another thread is no read "
        "for a value.  Ask is_held_by_caller(), or read the holder with load_acquire()");
};

// A cell alone on its cache lines.  The platform floor of
// foundation/Platform.h holds the line at 64 bytes.
template <class T>
concept CacheLineCell = std::is_object_v<T> && !std::is_array_v<T>;

// A CacheLine always holds its cell, so *line and line->member are total.
// A borrow of a temporary line dangles at the end of the full expression,
// so the rvalue forms are deleted.
template <CacheLineCell T>
class alignas(64) CacheLine {
    T cell_;

public:
    // The line of the value-initialized cell.  The constructor is not
    // explicit, because an array of lines and an aggregate that holds a line
    // copy-list-initialize each line from {}, and an explicit constructor
    // refuses that, such as the arrays of slots and of demand words of the
    // stash of fixy/concurrent/HugePageBroker.h.  No argument converts to a
    // line through it, so it blocks no conversion.
    constexpr CacheLine() noexcept(std::is_nothrow_default_constructible_v<T>)
        requires std::constructible_from<T>
        : cell_() {}

    // The line of the cell from one or more arguments.  The constructor is
    // explicit, so a value of the cell does not convert to a line.
    template <class First, class... Rest>
        requires std::constructible_from<T, First&&, Rest&&...>
    explicit constexpr CacheLine(First&& first,
                                 Rest&&... rest) noexcept(std::is_nothrow_constructible_v<T, First&&, Rest&&...>)
        : cell_(static_cast<First&&>(first), static_cast<Rest&&>(rest)...) {}

    [[nodiscard]] constexpr T& operator*() & noexcept { return cell_; }
    [[nodiscard]] constexpr T const& operator*() const& noexcept { return cell_; }
    [[nodiscard]] constexpr T* operator->() & noexcept { return __builtin_addressof(cell_); }
    [[nodiscard]] constexpr T const* operator->() const& noexcept { return __builtin_addressof(cell_); }

    T& operator*() && = delete("a borrow of a temporary CacheLine dangles at the end of the full expression");
    T const&
    operator*() const&& = delete("a borrow of a temporary CacheLine dangles at the end of the full expression");
    T* operator->() && = delete("a borrow of a temporary CacheLine dangles at the end of the full expression");
    T const*
    operator->() const&& = delete("a borrow of a temporary CacheLine dangles at the end of the full expression");
};

class Tally : ::foundation::Pinned<Tally> {
    Atomic<std::uint64_t, Counter> count_{};

public:
    constexpr Tally() noexcept = default;

    void add(std::uint64_t amount) noexcept { static_cast<void>(count_.fetch_add_relaxed(amount)); }

    [[nodiscard]] std::uint64_t read() const noexcept { return count_.load_acquire(); }
};

}  // namespace foundation::core
