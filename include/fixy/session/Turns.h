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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <vector>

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
        return MessageBound{std::max(count_, other.count_)};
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

// The walk of a protocol for its bounds.  A binder is a loop above the position of the walk,
// and is_in_row is true when no message of the other direction came after the walk entered
// its body.  A row carries a word that waits for its value.  Complexity: the square of the
// positions of the protocol, and one more walk of the body for each loop on a row.
class BoundWalk final {
    using Direction = ::fixy::session::transition::polarity;
    using Kind = ::fixy::session::transition::shape_kind;
    using Node = ::fixy::session::transition::node;

    struct Binder {
        std::meta::info body{};
        std::meta::info name{};
        bool is_in_row = false;
    };
    using Binders = std::vector<Binder>;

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

    // The place of the binder that a back node binds: the nearest one, or the nearest one of
    // its name.  A well-formed protocol has it.
    [[nodiscard]] static consteval std::size_t place_of_binder_(Binders const& binders, std::meta::info name) {
        for (std::size_t place = binders.size(); place != 0; --place)
            if (name == std::meta::info{} || binders[place - 1].name == name) return place - 1;
        ::foundation::reflect::refuse_at_compile_time(
            u8"fixy::session::diagnostic [Unbound_Continue]: a back node of the protocol has no loop", name);
        return 0;
    }

    // The longest row of messages of one direction that starts at the position.  has_word is
    // true when a word of the row waits for its value there.
    [[nodiscard]] static consteval MessageBound row_from_(std::meta::info protocol, Binders binders,
                                                          Direction direction, bool has_word = false) {
        Node const view = view_of_(protocol);
        // A word that meets no value is a message of its own.
        std::size_t const alone = has_word ? 1 : 0;
        switch (view.entry.kind) {
            case Kind::step:
                if (view.entry.direction != direction) return MessageBound{alone};
                if (!is_keyed_(view)) return row_from_(view.next, binders, direction).with_more(1);
                if (has_value_(view)) return row_from_(view.next, binders, direction).with_more(alone + 1);
                return row_from_(view.next, binders, direction, true).with_more(alone);
            case Kind::choice: {
                if (view.entry.direction != direction) return MessageBound{alone};
                MessageBound longest{};
                // The keyed step at the head of a branch brings the word of its label.
                for (std::meta::info const branch : view.branches)
                    longest = longest.larger_of(row_from_(branch, binders, direction, !is_keyed_(view)));
                return longest.with_more(alone);
            }
            case Kind::binder:
                binders.push_back(Binder{view.next, view.binder_name, true});
                return row_from_(view.next, binders, direction, has_word);
            case Kind::back: {
                std::size_t const place = place_of_binder_(binders, view.binder_name);
                // The row came around the loop with no message of the other direction.
                if (binders[place].is_in_row) return MessageBound{alone}.without_end();
                binders[place].is_in_row = true;
                std::meta::info const body = binders[place].body;
                binders.resize(place + 1);
                return row_from_(body, binders, direction, has_word);
            }
            case Kind::terminal:
                return MessageBound{alone};
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                return row_from_(view.next, binders, direction, has_word);
        }
    }

    // Visits each position below one, and adds the rows that start there.
    static consteval void visit_(std::meta::info protocol, Binders& binders, MessageBounds& bounds) {
        Node const view = view_of_(protocol);
        bounds.sent = bounds.sent.larger_of(row_from_(protocol, binders, Direction::output));
        bounds.received = bounds.received.larger_of(row_from_(protocol, binders, Direction::input));
        bounds.is_plain = bounds.is_plain && view.is_registered && view.entry.is_plain;
        switch (view.entry.kind) {
            case Kind::step:
                bounds.is_plain = bounds.is_plain && !view.entry.payload_is_protocol;
                visit_(view.next, binders, bounds);
                return;
            case Kind::choice:
                for (std::meta::info const branch : view.branches) {
                    // A branch that is no label, such as the one of a crash, has no message.
                    bounds.is_plain =
                        bounds.is_plain
                        && ::fixy::session::transition::detail::head_of_branch(protocol_registry, branch).is_label;
                    visit_(branch, binders, bounds);
                }
                return;
            case Kind::binder:
                binders.push_back(Binder{view.next, view.binder_name, false});
                visit_(view.next, binders, bounds);
                binders.pop_back();
                return;
            case Kind::back:
            case Kind::terminal:
                return;
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                visit_(view.next, binders, bounds);
        }
    }

    // The first step, choice or end of the protocol, also through the back nodes of the
    // loops above it.  A well-formed loop has a step or a choice in its body.
    [[nodiscard]] static consteval Node head_of_(std::meta::info protocol, Binders binders = {}) {
        while (true) {
            Node const view = view_of_(protocol);
            switch (view.entry.kind) {
                case Kind::step:
                case Kind::choice:
                case Kind::terminal:
                    return view;
                case Kind::binder:
                    binders.push_back(Binder{view.next, view.binder_name, false});
                    protocol = view.next;
                    break;
                case Kind::back: {
                    std::size_t const place = place_of_binder_(binders, view.binder_name);
                    protocol = binders[place].body;
                    binders.resize(place + 1);
                    break;
                }
                case Kind::wrapper:
                case Kind::marker:
                case Kind::named:
                default:
                    protocol = view.next;
            }
        }
    }

    static consteval void add_kind_(std::vector<MessageKind>& kinds, MessageKind kind) {
        if (std::ranges::find(kinds, kind) == kinds.end()) kinds.push_back(kind);
    }

    // The message of a word whose sender then stands at the position: with the value of a
    // plain step of the same direction, or alone.
    [[nodiscard]] static consteval MessageKind kind_of_word_(LabelWord word, std::meta::info after,
                                                             Binders const& binders, Direction direction) {
        Node const head = head_of_(after, binders);
        bool const joins = head.entry.kind == Kind::step && head.entry.direction == direction && !is_keyed_(head);
        return MessageKind{
            .word = word, .has_word = true, .value = joins ? std::meta::dealias(head.payload) : std::meta::info{}};
    }

    // Adds the kinds of the messages of the direction that start at each position below one.
    static consteval void add_kinds_(std::meta::info protocol, Binders& binders, Direction direction,
                                     std::vector<MessageKind>& kinds) {
        Node const view = view_of_(protocol);
        switch (view.entry.kind) {
            case Kind::step:
                if (view.entry.direction == direction && !is_keyed_(view)) {
                    add_kind_(kinds, MessageKind{.value = std::meta::dealias(view.payload)});
                } else if (view.entry.direction == direction) {
                    LabelWord const word =
                        ::fixy::session::transition::wire_word_of_step(protocol_registry, view.type).value;
                    std::meta::info const value = std::meta::dealias(keyed_value_of(view.payload));
                    add_kind_(kinds, has_value_(view) ? MessageKind{.word = word, .has_word = true, .value = value}
                                                      : kind_of_word_(word, view.next, binders, direction));
                }
                add_kinds_(view.next, binders, direction, kinds);
                return;
            case Kind::choice:
                for (std::size_t index = 0; index < view.branches.size(); ++index) {
                    // The keyed step at the head of a branch gives the kind of its label.
                    if (view.entry.direction == direction && !is_keyed_(view)) {
                        LabelWord const word{static_cast<std::uint64_t>(index)};
                        add_kind_(kinds, kind_of_word_(word, view.branches[index], binders, direction));
                    }
                    add_kinds_(view.branches[index], binders, direction, kinds);
                }
                return;
            case Kind::binder:
                binders.push_back(Binder{view.next, view.binder_name, false});
                add_kinds_(view.next, binders, direction, kinds);
                binders.pop_back();
                return;
            case Kind::back:
            case Kind::terminal:
                return;
            case Kind::wrapper:
            case Kind::marker:
            case Kind::named:
            default:
                add_kinds_(view.next, binders, direction, kinds);
        }
    }

public:
    [[nodiscard]] static consteval MessageBounds of(std::meta::info protocol) {
        MessageBounds bounds{};
        Binders binders{};
        visit_(std::meta::dealias(protocol), binders, bounds);
        return bounds;
    }
    [[nodiscard]] static consteval std::vector<MessageKind> kinds_of(std::meta::info protocol, Direction direction) {
        std::vector<MessageKind> kinds{};
        Binders binders{};
        add_kinds_(std::meta::dealias(protocol), binders, direction, kinds);
        return kinds;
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
[[nodiscard]] consteval std::vector<MessageKind> message_kinds_of(std::meta::info protocol,
                                                                  ::fixy::session::transition::polarity direction) {
    require_registered_spine(protocol);
    return BoundWalk::kinds_of(protocol, direction);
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
