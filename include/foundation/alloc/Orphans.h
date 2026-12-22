#pragma once

// The orphan records of each NUMA node, and the order of a claim (the orphans).
//
//   NodeStacks<T, Tag, Link>         one lock-free stack of built records of a
//                                    record table for each node, linked
//                                    through the member Link of T, an
//                                    Atomic<RecordLink<T, Tag>>
//   stacks.push(view, node, built)   puts a built record on the stack of the
//                                    node
//   stacks.link_next(view, record, next)
//   stacks.push_chain(view, node, first, last)
//                                    builds a chain of records, and puts it
//                                    on the stack with one swap, so the pops
//                                    give its records in its order
//   stacks.pop(view, node)           the top record of the stack of the node,
//                                    or none
//   stacks.pop_other(view, node)     the top record of the first stack of
//                                    another node that holds one, or none
//   stacks.clear_after_fork()        empties each stack, in a child after a
//                                    fork
//   claim_record(stacks, view, fresh, node)
//                                    a record for a claim on the node: an
//                                    orphan of the node, else a fresh record,
//                                    else an orphan of another node, or none
//   ClaimSource                      where the record of a claim came from
//
// Orphans
//   A record whose owner ended goes on the stack of the node of its owner,
//   with its state and the memory that it holds.  The next claim on that
//   node takes it whole, in one step.  The heap of a thread is such a record:
//   a heap whose thread ended keeps each chunk with a live block, and remote
//   frees still reach its inbox, so the next thread of the node adopts all of
//   it.
//
// Order of a claim
//   1. An orphan of the node of the claim.
//   2. A fresh record, while the table holds one.
//   3. An orphan of another node, only when no fresh record remains.
//   The memory of a record lies on the node of its first owner.  An orphan
//   of another node would put each small block of the new owner on a remote
//   node for the life of the record, and a remote load costs about twice a
//   local one.  A full table is the rare case, and a remote record would be
//   the common one if a claim took it before a fresh record.  So a claim
//   takes a remote orphan only at the high-water mark of the table, its
//   last fresh record, where the other choice is the end of the process.
//
// Stacks
//   Each head is a TaggedLink in one Atomic word: a link and a tag of 32
//   bits that each move raises, so a pop that read a head before a pop and
//   a push of the same record fails its compare-and-swap.  A push stores the
//   link of the record with release order before its swap, and a pop reads
//   it with acquire order after it read the head, so each write of the last
//   owner happens before each access of the next one.  No push and no pop
//   waits for another thread: a failed swap reads the head again.
//
// This header is in the layer F0_doors of utils/rule-table.txt, beside the
// root of foundation/alloc/Root.h, because a node is a NumaNodeId of
// foundation/os/NumaNode.h.

#include <foundation/Platform.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/os/NumaNode.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// Where the record of a claim came from (the order of a claim).
enum class ClaimSource : std::uint8_t {
    own_node_orphan,
    fresh,
    other_node_orphan,
};

// The record of a claim and its source.
template <class T, class Tag>
struct RecordClaim final {
    Built<T, Tag> built;
    ClaimSource source = ClaimSource::fresh;
};

// A source of fresh records: take() gives the Built of a record that no
// owner held before, or none when the table holds no more.
template <class Fresh, class T, class Tag>
concept FreshRecords = requires(Fresh& fresh) {
    requires std::is_same_v<decltype(fresh.take()), ::foundation::core::Option<Built<T, Tag>>>;
    requires noexcept(fresh.take());
};

// One lock-free stack of orphan records for each node (the stacks).
template <class T, class Tag, auto Link>
class NodeStacks final {
public:
    using head_type = TaggedLink<T, Tag>;
    using link_type = RecordLink<T, Tag>;

    constexpr NodeStacks() noexcept = default;
    NodeStacks(NodeStacks const&) = delete("the stacks hold atomic heads, which other threads reach at their address");
    NodeStacks& operator=(NodeStacks const&) = delete("the stacks hold atomic heads for their life");

    // Puts the built record on the stack of the node.  Complexity: O(1), one
    // compare-and-swap with no contention.
    void push(RecordView<T, Tag> view, ::foundation::os::NumaNodeId node, Built<T, Tag> built) noexcept {
        push_chain(view, node, built, built);
    }

    // Links next after the record in a chain that the calling thread builds
    // (the chain).  Both records are on no stack.  Complexity: O(1).
    static void link_next(RecordView<T, Tag> view, Built<T, Tag> record, Built<T, Tag> next) noexcept {
        ((*view.at(record)).*Link).store_release(link_type{next});
    }

    // Puts a chain of link_next on the stack of the node: first is the new
    // top, and the old top follows last.  So the pops give the records of the
    // chain in its order.  Complexity: O(1), one compare-and-swap with no
    // contention.
    void push_chain(RecordView<T, Tag> view, ::foundation::os::NumaNodeId node, Built<T, Tag> first,
                    Built<T, Tag> last) noexcept {
        ::foundation::core::Atomic<head_type>& head = heads_[node.index().raw()];
        auto record = view.at(last);
        head_type seen = head.load_acquire();
        for (;;) {
            ((*record).*Link).store_release(seen.link());
            bool const is_pushed = head.cas_acq_rel(seen, seen.moved_to(link_type{first}))
                                       .match([](::foundation::core::Unit) noexcept { return true; },
                                              [&seen](::foundation::core::CasRefusal<head_type> refusal) noexcept {
                                                  seen = refusal.observed;
                                                  return false;
                                              });
            if (is_pushed) return;
        }
    }

    // The top record of the stack of the node, or none.  Complexity: O(1),
    // one compare-and-swap with no contention.
    [[nodiscard]] ::foundation::core::Option<Built<T, Tag>> pop(RecordView<T, Tag> view,
                                                                ::foundation::os::NumaNodeId node) noexcept {
        ::foundation::core::Atomic<head_type>& head = heads_[node.index().raw()];
        for (;;) {
            head_type const observed = head.load_acquire();
            ::foundation::core::Option<Built<T, Tag>> top = observed.link().built();
            if (top.is_none()) return ::foundation::core::none;
            Built<T, Tag> const built =
                static_cast<::foundation::core::Option<Built<T, Tag>>&&>(top).expect("the test above found a record");
            // A pop and a push of the same record by other threads change the
            // tag, and the swap fails.
            link_type const next = ((*view.at(built)).*Link).load_acquire();
            if (head.cas_acq_rel(observed, observed.moved_to(next)).is_ok()) {
                return ::foundation::core::Option<Built<T, Tag>>::some(built);
            }
        }
    }

    // The top record of the first stack of another node that holds one, in
    // the order of the nodes, or none.  Complexity: O(kMaxNumaNodes).
    [[nodiscard]] ::foundation::core::Option<Built<T, Tag>> pop_other(RecordView<T, Tag> view,
                                                                      ::foundation::os::NumaNodeId node) noexcept {
        for (auto const index : ::foundation::core::IndexRange<::foundation::os::kMaxNumaNodes>{}) {
            ::foundation::os::NumaNodeId const other{index};
            if (other == node) continue;
            ::foundation::core::Option<Built<T, Tag>> popped = pop(view, other);
            if (popped.is_some()) return popped;
        }
        return ::foundation::core::none;
    }

    // Empties each stack, in a child after a fork (the repair of
    // foundation/alloc/Root.h).  The records of the stacks stay where they
    // are, and no pop reaches them.  Each move raises the tag of the head.
    // Only the thread of the repair calls it.  Complexity: O(kMaxNumaNodes).
    void clear_after_fork() noexcept {
        for (::foundation::core::Atomic<head_type>& head : heads_) {
            head.store_release(head.load_acquire().moved_to(link_type{}));
        }
    }

private:
    ::foundation::core::Atomic<head_type> heads_[::foundation::os::kMaxNumaNodes]{};
};

// A record for a claim on the node, in the order of a claim: an orphan of
// the node, else a fresh record, else an orphan of another node, or none
// when the table is full and no node holds an orphan.  Complexity: O(1) for
// an orphan of the node and for a fresh record, and O(kMaxNumaNodes) for an
// orphan of another node.
template <class T, class Tag, auto Link, class Fresh>
    requires FreshRecords<Fresh, T, Tag>
[[nodiscard]] ::foundation::core::Option<RecordClaim<T, Tag>> claim_record(NodeStacks<T, Tag, Link>& stacks,
                                                                           RecordView<T, Tag> view, Fresh& fresh,
                                                                           ::foundation::os::NumaNodeId node) noexcept {
    using claim_type = RecordClaim<T, Tag>;
    ::foundation::core::Option<Built<T, Tag>> own = stacks.pop(view, node);
    if (own.is_some()) {
        return ::foundation::core::Option<claim_type>::some(
            claim_type{.built = static_cast<::foundation::core::Option<Built<T, Tag>>&&>(own).expect("an orphan"),
                       .source = ClaimSource::own_node_orphan});
    }
    ::foundation::core::Option<Built<T, Tag>> taken = fresh.take();
    if (taken.is_some()) {
        return ::foundation::core::Option<claim_type>::some(
            claim_type{.built = static_cast<::foundation::core::Option<Built<T, Tag>>&&>(taken).expect("a record"),
                       .source = ClaimSource::fresh});
    }
    ::foundation::core::Option<Built<T, Tag>> other = stacks.pop_other(view, node);
    if (other.is_some()) {
        return ::foundation::core::Option<claim_type>::some(
            claim_type{.built = static_cast<::foundation::core::Option<Built<T, Tag>>&&>(other).expect("an orphan"),
                       .source = ClaimSource::other_node_orphan});
    }
    return ::foundation::core::none;
}

}  // namespace foundation::alloc
