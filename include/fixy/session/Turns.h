#pragma once

// The messages that can be under way in a protocol, from its type alone.
//
//   message_bounds_v<Proto>     the most messages under way in each direction
//   is_dialog_v<Proto>          true when the two sides speak in turn, one message each
//   fits_capacity_v<Proto, N>   true when a buffer of N messages in each direction never
//                               makes a send of the protocol wait
//   sends_first_v<Proto>        true when the first message goes out
//   is_plain_send_v<Position>   true when the position sends a value with no label
//
// Messages
//   A send of a value is one message.  The word of a choice or of a keyed step waits for the
//   value of the next step, when that step is a plain send in the same direction, and the two
//   are then one message.  A word with no such value after it is a message of its own.  The
//   channel of fixy/session/ProtocolChannel.h sends its messages by the same rule.
//
// Bound
//   The bound of a direction is the longest row of its messages with no message of the
//   other direction between them, over each path of the protocol.  It is the most messages
//   under way.  The two sides of a channel run exact duals, and a channel keeps the order of
//   its messages.  So the peer sends a message only after it has received each message that
//   stands before it in the protocol.  When a side receives that message, no earlier message
//   of its own is under way.  A loop with messages of one direction alone has no bound.
//
//   The theorem needs exact duals.  Two sides that agree only up to the asynchronous
//   relation (fixy/session/AsyncChannel.h) can have more messages under way.
//
// Dialog
//   A protocol is a dialog when the bound of each direction is one.  No two messages of one
//   direction then follow each other, so the directions alternate at each position, also
//   over the end of a loop.  The two sides can use a wire of turns
//   (fixy/concurrent/TurnWire.h).  A protocol with a delegation, a checkpoint, a crash
//   branch or another part that is no plain message is no dialog, because such a part moves
//   more than a value.

#include <fixy/session/Protocol.h>
#include <fixy/session/Registry.h>
#include <fixy/session/Transport.h>

#include <foundation/core/Choice.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::session {

// The most messages under way in one direction, or no bound.
class MessageBound final {
    std::size_t count_ = 0;
    bool has_bound_ = true;

public:
    constexpr MessageBound() noexcept = default;
    constexpr explicit MessageBound(std::size_t count) noexcept : count_{count} {}

    [[nodiscard]] static constexpr MessageBound none() noexcept {
        MessageBound bound{};
        bound.has_bound_ = false;
        return bound;
    }

    // The count, or no value for a direction with no bound.
    [[nodiscard]] constexpr ::foundation::core::Option<std::size_t> count() const noexcept {
        if (!has_bound_) return ::foundation::core::none;
        return ::foundation::core::some(count_);
    }
    // True when at most `most` messages are under way.
    [[nodiscard]] constexpr bool is_at_most(std::size_t most) const noexcept { return has_bound_ && count_ <= most; }

    // The bound of a row with some messages more, the bound of a row that has no end, and the
    // larger of two bounds.
    [[nodiscard]] constexpr MessageBound with_more(std::size_t more) const noexcept {
        return has_bound_ ? MessageBound{count_ + more} : *this;
    }
    [[nodiscard]] constexpr MessageBound without_end() const noexcept { return none(); }
    [[nodiscard]] constexpr MessageBound larger_of(MessageBound other) const noexcept {
        if (!has_bound_ || !other.has_bound_) return none();
        return count_ < other.count_ ? other : *this;
    }

    [[nodiscard]] constexpr bool operator==(MessageBound const&) const noexcept = default;
};

// The bounds of a protocol, seen from the side that runs it.  is_plain is false when a part
// of the protocol is no plain message (the dialog).
struct MessageBounds final {
    MessageBound sent{};
    MessageBound received{};
    bool is_plain = true;

    [[nodiscard]] constexpr bool operator==(MessageBounds const&) const noexcept = default;
};

// What one message of a direction holds: its word, when it has one, and the type of its
// value, or null for a word alone.
struct MessageKind final {
    LabelWord word{};
    bool has_word = false;
    std::meta::info value{};

    [[nodiscard]] consteval bool operator==(MessageKind const&) const noexcept = default;
};

namespace detail {

// The walk of a protocol for its bounds.  A binder is a loop above the position of the walk.
// Each call that enters a loop keeps its binder in its own frame, with the binder of the loop
// around it.  is_in_row is true when no message of the other direction came after the walk
// entered the body.  Each walk carries a word that waits for its value.  Complexity: the square of
// the positions of the protocol, and one more walk of the body for each loop on a row.
class BoundWalk final {
    using Direction = ::fixy::session::transition::polarity;
    using Kind = ::fixy::session::transition::shape_kind;
    using Node = ::fixy::session::transition::node;
    using Pile = ::fixy::session::transition::stack<std::meta::info>;

    struct Binder {
        std::meta::info body{};
        std::meta::info name{};
        Binder const* outer = nullptr;
        bool is_in_row = false;
    };

    [[nodiscard]] static consteval Node view_of_(std::meta::info protocol) {
        return ::fixy::session::transition::decompose(protocol_registry, protocol);
    }
    [[nodiscard]] static consteval bool is_keyed_(Node const& view) {
        return view.entry.kind == Kind::choice ? ::fixy::session::transition::is_keyed_choice(protocol_registry, view)
                                               : ::fixy::session::transition::is_keyed_step(protocol_registry, view);
    }
    // True when the message of a keyed step has a value after its word.
    [[nodiscard]] static consteval bool has_value_(Node const& keyed_step) {
        return keyed_value_of(keyed_step.payload) != ^^void;
    }

    // The binder that a back node binds: the nearest one, or the nearest one of its name.  A
    // well-formed protocol has it.
    [[nodiscard]] static consteval Binder binder_of_(Binder const* binder, std::meta::info name) {
        for (; binder != nullptr; binder = binder->outer)
            if (name == std::meta::info{} || binder->name == name) return *binder;
        ::foundation::reflect::refuse_at_compile_time(
            u8"fixy::session::diagnostic [Unbound_Continue]: a back node of the protocol has no loop", name);
        return Binder{};
    }

    // What the sender of the direction did right before a position: a word that waits for its
    // value, or anything else.
    enum class Before : std::uint8_t {
        no_word,
        word,
    };
    // The word that a choice or a keyed step of the direction leaves for the position after it.
    // The keyed step at the head of a branch brings the word of its label.
    [[nodiscard]] static consteval Before after_(Node const& view) {
        bool const leaves_a_word =
            view.entry.kind == Kind::choice ? !is_keyed_(view) : is_keyed_(view) && !has_value_(view);
        return leaves_a_word ? Before::word : Before::no_word;
    }

    // The longest row of messages of one direction that starts at the position.
    [[nodiscard]] static consteval MessageBound row_from_(std::meta::info protocol, Binder const* binder,
                                                          Direction direction, Before before = Before::no_word) {
        Node const view = view_of_(protocol);
        // A word that meets no value is a message of its own.
        std::size_t const alone = before == Before::word ? 1 : 0;
        switch (view.entry.kind) {
            case Kind::step:
                if (view.entry.direction != direction) return MessageBound{alone};
                if (!is_keyed_(view)) return row_from_(view.next, binder, direction).with_more(1);
                if (has_value_(view)) return row_from_(view.next, binder, direction).with_more(alone + 1);
                return row_from_(view.next, binder, direction, after_(view)).with_more(alone);
            case Kind::choice: {
                if (view.entry.direction != direction) return MessageBound{alone};
                MessageBound longest{};
                for (std::meta::info const branch : view.branches)
                    longest = longest.larger_of(row_from_(branch, binder, direction, after_(view)));
                return longest.with_more(alone);
            }
            case Kind::binder: {
                Binder const entered{view.next, view.binder_name, binder, true};
                return row_from_(view.next, &entered, direction, before);
            }
            case Kind::back: {
                Binder entered = binder_of_(binder, view.binder_name);
                // The row came around the loop with no message of the other direction.
                if (entered.is_in_row) return MessageBound{alone}.without_end();
                entered.is_in_row = true;
                return row_from_(entered.body, &entered, direction, before);
            }
            case Kind::terminal:
                return MessageBound{alone};
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                return row_from_(view.next, binder, direction, before);
        }
    }

    // Visits each position below one, and adds the rows that start there.
    static consteval void visit_(std::meta::info protocol, Binder const* binder, MessageBounds& bounds) {
        Node const view = view_of_(protocol);
        bounds.sent = bounds.sent.larger_of(row_from_(protocol, binder, Direction::output));
        bounds.received = bounds.received.larger_of(row_from_(protocol, binder, Direction::input));
        bounds.is_plain = bounds.is_plain && view.is_registered && view.entry.is_plain;
        switch (view.entry.kind) {
            case Kind::step:
                bounds.is_plain = bounds.is_plain && !view.entry.payload_is_protocol;
                visit_(view.next, binder, bounds);
                return;
            case Kind::choice:
                for (std::meta::info const branch : view.branches) {
                    // A branch that is no label, such as the one of a crash, has no message.
                    bounds.is_plain =
                        bounds.is_plain
                        && ::fixy::session::transition::detail::head_of_branch(protocol_registry, branch).is_label;
                    visit_(branch, binder, bounds);
                }
                return;
            case Kind::binder: {
                Binder const entered{view.next, view.binder_name, binder, false};
                visit_(view.next, &entered, bounds);
                return;
            }
            case Kind::back:
            case Kind::terminal:
                return;
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                visit_(view.next, binder, bounds);
        }
    }

    // The first step, choice or end of the protocol, also through the back nodes of the
    // loops above it.  A well-formed loop has a step or a choice in its body.
    [[nodiscard]] static consteval Node head_of_(std::meta::info protocol, Binder const* binder = nullptr) {
        Node const view = view_of_(protocol);
        switch (view.entry.kind) {
            case Kind::step:
            case Kind::choice:
            case Kind::terminal:
                return view;
            case Kind::binder: {
                Binder const entered{view.next, view.binder_name, binder, false};
                return head_of_(view.next, &entered);
            }
            case Kind::back: {
                Binder const entered = binder_of_(binder, view.binder_name);
                return head_of_(entered.body, &entered);
            }
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                return head_of_(view.next, binder);
        }
    }

    // The message of a word whose sender then stands at the position: with the value of a
    // plain step of the same direction, or alone.
    [[nodiscard]] static consteval MessageKind kind_of_word_(LabelWord word, std::meta::info after,
                                                             Binder const* binder, Direction direction) {
        Node const head = head_of_(after, binder);
        bool const joins = head.entry.kind == Kind::step && head.entry.direction == direction && !is_keyed_(head);
        return MessageKind{
            .word = word, .has_word = true, .value = joins ? std::meta::dealias(head.payload) : std::meta::info{}};
    }

    // The message that starts at a step: a bare value, a word with its value, or a word.
    [[nodiscard]] static consteval MessageKind kind_of_step_(Node const& step, Binder const* binder) {
        if (!is_keyed_(step)) return MessageKind{.value = std::meta::dealias(step.payload)};
        LabelWord const word = ::fixy::session::transition::wire_word_of_step(protocol_registry, step.type).value;
        if (!has_value_(step)) return kind_of_word_(word, step.next, binder, step.entry.direction);
        return MessageKind{.word = word, .has_word = true, .value = std::meta::dealias(keyed_value_of(step.payload))};
    }

    // Adds the kinds of the messages of the direction that start at each position below one.
    // A plain value right after a word is no message of its own.  A loop enters its body also
    // from its back nodes, so its body starts with no word.
    static consteval void add_kinds_(std::meta::info protocol, Binder const* binder, Direction direction, Pile& kinds,
                                     Before before = Before::no_word) {
        Node const view = view_of_(protocol);
        switch (view.entry.kind) {
            case Kind::step: {
                if (view.entry.direction != direction) {
                    add_kinds_(view.next, binder, direction, kinds);
                    return;
                }
                bool const travels_with_a_word = before == Before::word && !is_keyed_(view);
                if (!travels_with_a_word) add_one_time(kinds, std::meta::reflect_constant(kind_of_step_(view, binder)));
                add_kinds_(view.next, binder, direction, kinds, after_(view));
                return;
            }
            case Kind::choice:
                for (std::size_t index = 0; index < view.branches.size(); ++index) {
                    if (view.entry.direction != direction) {
                        add_kinds_(view.branches[index], binder, direction, kinds);
                        continue;
                    }
                    // The keyed step at the head of a branch gives the kind of its label.
                    if (!is_keyed_(view)) {
                        LabelWord const word{static_cast<std::uint64_t>(index)};
                        add_one_time(kinds, std::meta::reflect_constant(
                                                kind_of_word_(word, view.branches[index], binder, direction)));
                    }
                    add_kinds_(view.branches[index], binder, direction, kinds, after_(view));
                }
                return;
            case Kind::binder: {
                Binder const entered{view.next, view.binder_name, binder, false};
                add_kinds_(view.next, &entered, direction, kinds);
                return;
            }
            case Kind::back:
            case Kind::terminal:
                return;
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                add_kinds_(view.next, binder, direction, kinds, before);
        }
    }

public:
    // Adds the item to the pile, when the pile does not hold it.
    static consteval void add_one_time(Pile& pile, std::meta::info item) {
        for (std::meta::info const each : pile)
            if (each == item) return;
        ::fixy::session::transition::push(pile, item);
    }

    [[nodiscard]] static consteval MessageBounds of(std::meta::info protocol) {
        MessageBounds bounds{};
        visit_(std::meta::dealias(protocol), nullptr, bounds);
        return bounds;
    }
    static consteval void add_kinds(std::meta::info protocol, Direction direction, Pile& kinds) {
        add_kinds_(std::meta::dealias(protocol), nullptr, direction, kinds);
    }
    [[nodiscard]] static consteval bool sends_first(std::meta::info protocol) {
        Node const head = head_of_(std::meta::dealias(protocol));
        return (head.entry.kind == Kind::step || head.entry.kind == Kind::choice)
            && head.entry.direction == Direction::output;
    }
    [[nodiscard]] static consteval bool is_plain_send(std::meta::info protocol) {
        Node const head = head_of_(std::meta::dealias(protocol));
        return head.entry.kind == Kind::step && head.entry.direction == Direction::output && !is_keyed_(head);
    }
};

// Functions at namespace scope that are no templates, so no translation unit can specialize
// their answers.
[[nodiscard]] consteval MessageBounds message_bounds_of(std::meta::info protocol) {
    require_registered_spine(protocol);
    return BoundWalk::of(protocol);
}
// The kinds of the messages of a direction, each one time: the reflections of constants of
// the type MessageKind.
[[nodiscard]] consteval ::fixy::session::transition::static_run<std::meta::info>
message_kinds_of(std::meta::info protocol, ::fixy::session::transition::polarity direction) {
    require_registered_spine(protocol);
    ::fixy::session::transition::stack<std::meta::info> kinds{};
    BoundWalk::add_kinds(protocol, direction, kinds);
    return ::fixy::session::transition::to_static_run(kinds);
}
[[nodiscard]] consteval bool sends_first(std::meta::info protocol) {
    require_registered_spine(protocol);
    return BoundWalk::sends_first(protocol);
}
[[nodiscard]] consteval bool is_plain_send(std::meta::info protocol) {
    require_registered_head(protocol);
    return BoundWalk::is_plain_send(protocol);
}

}  // namespace detail

// The bounds of a protocol.  One read for each protocol in a unit.
template <typename Proto>
inline constexpr MessageBounds message_bounds_v = detail::message_bounds_of(^^Proto);

// The two sides of the protocol speak in turn, one message each (the dialog).
template <typename Proto>
concept is_dialog_v = message_bounds_v<Proto>.is_plain && message_bounds_v<Proto>.sent == MessageBound{1}
                   && message_bounds_v<Proto>.received == MessageBound{1};

// A channel that holds Capacity messages in each direction has room for each send.
template <typename Proto, std::size_t Capacity>
concept fits_capacity_v =
    message_bounds_v<Proto>.sent.is_at_most(Capacity) && message_bounds_v<Proto>.received.is_at_most(Capacity);

// The first message of the protocol goes out.
template <typename Proto>
concept sends_first_v = detail::sends_first(^^Proto);

// The position of a handle sends a value that has no label.  A word in front of it travels
// with that value (the messages).
template <typename Position>
concept is_plain_send_v = detail::is_plain_send(^^Position);

}  // namespace fixy::session
