#pragma once

// The message of one direction of a protocol, as one plain value of a ring.
//
//   sent_message_t<Proto>       the type of the messages that a side running Proto sends
//   received_message_t<Proto>   the type of the messages that it receives
//
// Form
//   A direction whose messages are values of one type T, with no word, has the type T
//   itself.  A direction with words alone has the type LabelWord.  A direction with no
//   message has the type void.  Each other direction has a ChannelMessage.
//
// Kind
//   A ChannelMessage holds one number, the kind: the place of its word and of the type of its
//   value in the list of the kinds of the direction (MessageKind of fixy/session/Turns.h).
//   The protocol gives that list, and both sides read the same one.  So the word and the type
//   of the value cost one number together, and no value is read as a different type: value<T>()
//   ends the process for a kind whose value has another type.  The session steps prove the
//   type at compile time, so that test never fails in a session.
//
// Empty kind
//   The number after the last kind is the niche of an Option of a message.  So a receive gives
//   an Option<ChannelMessage> of 16 bytes for a value of one word, and the x86-64 System V ABI
//   gives it back in two registers.  Without the niche the message passes through memory.
//
// Value
//   When each value of the direction has one type, the message holds a value of that type.
//   Its copy into a cell then goes part by part (foundation/core/FreshCopy.h).  For more than
//   one type, the message holds the bytes of the value in words, and zeros after them.  Each
//   byte of a message has a name in both forms, so a ring can copy it.  A value beside a word
//   is copied as its bytes, so it holds no address and no secret (CopyElement of
//   foundation/core/CopyElement.h).

#include <fixy/session/LabelWord.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Registry.h>
#include <fixy/session/Turns.h>

#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Index.h>
#include <foundation/core/MustBeGiven.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::session {

namespace detail {

// The value of a message whose values have one type, and named bytes up to the next word.
template <typename T>
class OneValueStore final {
    static constexpr std::size_t pad_bytes_ = (8 - sizeof(T) % 8) % 8;

    T value_{};
    [[= ::foundation::core::pad_part{}]] ::foundation::core::FixedArray<std::uint8_t, pad_bytes_> pad_{};

public:
    constexpr OneValueStore() noexcept = default;
    constexpr explicit OneValueStore(T const& value) noexcept : value_{value} {}

    template <std::same_as<T>>
    [[nodiscard]] constexpr T const& get() const noexcept {
        return value_;
    }
};
template <typename T>
    requires(sizeof(T) % 8 == 0)
class OneValueStore<T> final {
    T value_{};

public:
    constexpr OneValueStore() noexcept = default;
    constexpr explicit OneValueStore(T const& value) noexcept : value_{value} {}

    template <std::same_as<T>>
    [[nodiscard]] constexpr T const& get() const noexcept {
        return value_;
    }
};

// The bytes of a value of one of some types, in words.
template <std::size_t Count>
class WordStore final {
    using Words = ::foundation::core::FixedArray<std::uint64_t, Count>;

    Words words_{};

    // A value of T, and named zero bytes up to the size of the words.
    template <typename T, std::size_t Pad = sizeof(Words) - sizeof(T)>
    struct Filled final {
        T value = ::foundation::core::must_be_given<T, T>();
        [[= ::foundation::core::pad_part{}]] ::foundation::core::FixedArray<std::uint8_t, Pad> pad{};
    };
    template <typename T>
    struct Filled<T, 0> final {
        T value = ::foundation::core::must_be_given<T, T>();
    };

public:
    constexpr WordStore() noexcept = default;
    template <::foundation::core::CopyElement T>
    constexpr explicit WordStore(T const& value) noexcept
        : words_{__builtin_bit_cast(Words, Filled<T>{.value = value})} {}

    // The value whose bytes a store of a T took.  The kind of the message proves the type.
    template <::foundation::core::CopyElement T>
    [[nodiscard]] constexpr T get() const noexcept {
        return __builtin_bit_cast(Filled<T>, words_).value;
    }
};

// Adds the type of the value of the kind to the types, when it has a value of a type that the
// types do not hold.
consteval void add_value_of(::fixy::session::transition::stack<std::meta::info>& types, MessageKind kind) {
    if (kind.value != std::meta::info{}) BoundWalk::add_one_time(types, kind.value);
}

// The store of a message for the values of its kinds.
template <MessageKind... Kinds>
[[nodiscard]] consteval std::meta::info store_of() {
    ::fixy::session::transition::stack<std::meta::info> types{};
    (add_value_of(types, Kinds), ...);
    if (types.top == 1) return std::meta::substitute(^^OneValueStore, types);
    std::size_t bytes = 0;
    for (std::meta::info const type : types)
        bytes = ::foundation::core::max(bytes, std::meta::size_of(type));
    return std::meta::substitute(^^WordStore, {std::meta::reflect_constant((bytes + 7) / 8)});
}

// The one type of the values of the kinds, or void.
template <MessageKind... Kinds>
[[nodiscard]] consteval std::meta::info sole_value_type_of() {
    ::fixy::session::transition::stack<std::meta::info> types{};
    (add_value_of(types, Kinds), ...);
    return types.top == 1 ? types.items[0] : ^^void;
}

}  // namespace detail

// One message of a direction with the kinds Kinds (the kind).
template <MessageKind... Kinds>
class ChannelMessage final {
    static_assert(sizeof...(Kinds) <= 64, "the kinds of one direction have one bit each in a word of 64 bits");

    using Store = typename[:detail::store_of<Kinds...>():];
    using KindIndex = ::foundation::core::Index<sizeof...(Kinds)>;

    static constexpr ::foundation::core::FixedArray<LabelWord, sizeof...(Kinds)> kWords{Kinds.word...};

    std::uint64_t kind_ = 0;
    Store store_{};

    constexpr explicit ChannelMessage(std::uint64_t kind) noexcept : kind_{kind} {}
    template <typename T>
    constexpr ChannelMessage(std::uint64_t kind, T const& value) noexcept : kind_{kind}, store_{value} {}

    // One bit for each kind of the list of booleans, in the order of the kinds.
    [[nodiscard]] static consteval std::uint64_t bits_of_(std::same_as<bool> auto... are_named) noexcept {
        std::uint64_t bits = 0;
        std::uint64_t next = 1;
        ((bits |= are_named ? next : 0, next <<= 1), ...);
        return bits;
    }
    // The kinds of a word with a value of the type, the kinds of a word alone, and the kinds of
    // a value of the type alone.
    [[nodiscard]] static consteval std::uint64_t words_with_(std::meta::info value) noexcept {
        return bits_of_((Kinds.has_word && Kinds.value == value)...);
    }
    [[nodiscard]] static consteval std::uint64_t words_alone_() noexcept { return words_with_(std::meta::info{}); }
    [[nodiscard]] static consteval std::uint64_t values_alone_(std::meta::info value) noexcept {
        return bits_of_((!Kinds.has_word && Kinds.value == value)...);
    }
    // True when each kind has a word, and the word is the number of the kind.  A choice with no
    // labels has such kinds.
    [[nodiscard]] static consteval bool is_kind_the_word_() noexcept {
        std::uint64_t kind = 0;
        return (... && (Kinds.has_word && Kinds.word == LabelWord{kind++}));
    }
    // The first kind of the bits, which name one or more.
    [[nodiscard]] static consteval std::uint64_t first_of_(std::uint64_t bits) noexcept {
        std::uint64_t kind = 0;
        while ((bits >> kind & 1) == 0)
            ++kind;
        return kind;
    }

    // The kind of the bits that has the word.  The protocol of a step has each message of the
    // step, so the walk finds one.  Complexity: linear in the kinds, and no step at run time
    // when the word is a constant.
    template <std::uint64_t Bits>
    [[nodiscard, gnu::always_inline]] static constexpr std::uint64_t kind_of_word_(LabelWord word) noexcept {
        std::uint64_t found = sizeof...(Kinds);
        for (KindIndex const at : ::foundation::core::IndexRange<sizeof...(Kinds)>{})
            if ((Bits >> at.raw() & 1) != 0 && kWords.at(at) == word) found = at.raw();
        CRUCIBLE_PRE(found < sizeof...(Kinds));
        return found;
    }

public:
    // The one type of the values of the direction, or void when it has more than one.
    using sole_value_type = typename[:detail::sole_value_type_of<Kinds...>():];

    constexpr ChannelMessage() noexcept = default;

    // The niche of an Option of a message (the empty kind).
    [[nodiscard, gnu::always_inline]] static constexpr ChannelMessage
    niche_empty(::foundation::core::niche_key<ChannelMessage> const& /*key*/) noexcept {
        return ChannelMessage{std::uint64_t{sizeof...(Kinds)}};
    }
    [[nodiscard, gnu::always_inline]] constexpr bool
    is_niche_empty(::foundation::core::niche_key<ChannelMessage> const& /*key*/) const noexcept {
        return kind_ == sizeof...(Kinds);
    }

    [[nodiscard, gnu::always_inline]] static constexpr ChannelMessage of_word(LabelWord word) noexcept {
        return ChannelMessage{kind_of_word_<words_alone_()>(word)};
    }
    // True when the direction has a message with a value of T and no word.
    template <typename T>
    [[nodiscard]] static consteval bool sends_alone() noexcept {
        return values_alone_(^^T) != 0;
    }
    template <typename T>
    [[nodiscard, gnu::always_inline]] static constexpr ChannelMessage of_value(T const& value) noexcept {
        static_assert(sends_alone<T>(), "the protocol sends no value of this type in this direction");
        constexpr std::uint64_t kind = first_of_(values_alone_(^^T));
        return ChannelMessage{kind, value};
    }
    template <typename T>
    [[nodiscard, gnu::always_inline]] static constexpr ChannelMessage of_both(LabelWord word, T const& value) noexcept {
        return ChannelMessage{kind_of_word_<words_with_(^^T)>(word), value};
    }

    [[nodiscard, gnu::always_inline]] constexpr LabelWord word() const noexcept {
        if constexpr (is_kind_the_word_()) {
            CRUCIBLE_PRE(kind_ < sizeof...(Kinds));
            return LabelWord{kind_};
        } else {
            return kWords.at(KindIndex::check(kind_).expect("a message holds one of the kinds of its direction"));
        }
    }
    [[nodiscard, gnu::always_inline]] constexpr bool has_value() const noexcept {
        constexpr std::uint64_t bits = ~words_alone_();
        return (bits >> kind_ & 1) != 0;
    }
    // The value, whose type the kind of the message proves.
    template <typename T>
    [[nodiscard, gnu::always_inline]] constexpr T value() const noexcept {
        constexpr std::uint64_t bits = words_with_(^^T) | values_alone_(^^T);
        CRUCIBLE_PRE((bits >> kind_ & 1) != 0);
        return store_.template get<T>();
    }
};

namespace detail {

// The type of the messages of the direction, or void (the form).
[[nodiscard]] consteval std::meta::info message_type_of(std::meta::info protocol,
                                                        ::fixy::session::transition::polarity direction) {
    ::fixy::session::transition::static_run<std::meta::info> const kinds = message_kinds_of(protocol, direction);
    ::fixy::session::transition::stack<std::meta::info> types{};
    bool has_word = false;
    for (std::meta::info const each : kinds) {
        MessageKind const kind = std::meta::extract<MessageKind>(each);
        has_word = has_word || kind.has_word;
        add_value_of(types, kind);
    }
    if (types.top == 0) return has_word ? ^^LabelWord : ^^void;
    if (!has_word && types.top == 1) return types.items[0];
    return std::meta::substitute(^^ChannelMessage, kinds);
}

}  // namespace detail

template <typename Proto>
using sent_message_t = typename[:detail::message_type_of(^^Proto, ::fixy::session::transition::polarity::output):];
template <typename Proto>
using received_message_t = typename[:detail::message_type_of(^^Proto, ::fixy::session::transition::polarity::input):];

}  // namespace fixy::session
