#include <crucible/topology/Telemetry.h>

#include <crucible/topology/TextFields.h>

namespace crucible::topology {

namespace {

using ::fixy::TextView;

// The value that a parser admitted, with no tag.  Each parser is the check of
// a validator of its text (validate of fixy/Tagged.h), and the tag Sanitized
// of its result names only the door that the text passed.
template <class Value>
[[nodiscard]] ::fixy::Result<Value, NicTelemetryError> admitted_(
    ::fixy::Result<::fixy::Tagged<Value, ::fixy::tags::source::Sanitized>, NicTelemetryError>&& checked) noexcept {
    return std::move(checked).map([](::fixy::Tagged<Value, ::fixy::tags::source::Sanitized> admitted) noexcept {
        return std::move(admitted).into();
    });
}

// The count that word spells, or MalformedRecord when a character of the word
// is no decimal digit, the word is empty, or the count does not fit Count.
template <class Count>
[[nodiscard]] constexpr ::fixy::Result<Count, NicTelemetryError> read_count(TextView word) noexcept {
    if (word.size() == 0 || text::leading_digits(word) != word.size()) {
        return ::fixy::err(NicTelemetryError::MalformedRecord);
    }
    return ::fixy::parse<Count>(word).ok().ok_or(NicTelemetryError::MalformedRecord);
}

// The count of the first word of rest.  rest then holds the text after that
// word.
template <class Count>
[[nodiscard]] constexpr ::fixy::Result<Count, NicTelemetryError> take_count(TextView& rest) noexcept {
    return read_count<Count>(text::take_word(rest));
}

// The word without its last characters, when these are suffix, or
// MalformedRecord.
[[nodiscard]] constexpr ::fixy::Result<TextView, NicTelemetryError> strip_suffix(TextView word,
                                                                                 TextView suffix) noexcept {
    if (!::fixy::ends_with(word, suffix)) {
        return ::fixy::err(NicTelemetryError::MalformedRecord);
    }
    return text::head(word, word.size() - suffix.size());
}

// The bytes of a size that tc writes.  tc writes a count of bytes ("312b"), and
// it rounds a size near a whole count of 1024 or of 1048576 bytes to that count
// ("4Kb" and "2Mb").  Each other form is malformed.
[[nodiscard]] constexpr ::fixy::Result<std::uint64_t, NicTelemetryError> read_tc_size(TextView word) noexcept {
    std::size_t const digits = text::leading_digits(word);
    TextView const unit = text::tail(word, digits);
    std::uint64_t bytes_per_unit = 1;
    if (unit == "Kb") {
        bytes_per_unit = 1024;
    } else if (unit == "Mb") {
        bytes_per_unit = std::uint64_t{1024} * 1024;
    } else if (unit != "b") {
        return ::fixy::err(NicTelemetryError::MalformedRecord);
    }
    CRUCIBLE_TRY(units, read_count<std::uint64_t>(text::head(word, digits)));
    return ::fixy::checked_mul(units, bytes_per_unit).ok_or(NicTelemetryError::MalformedRecord);
}

// The counters of a row of /proc/net/dev after the name of its device: eight
// columns of the receive side and eight of the transmit side.  A row that is
// cut has fewer columns, so the reader refuses it.
[[nodiscard]] ::fixy::Result<DeclaredNetdevCounters, NicTelemetryError> read_netdev_row(TextView row) noexcept {
    NetdevCounters counters{};
    CRUCIBLE_TRY(rx_bytes, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(rx_packets, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(rx_errors, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(rx_dropped, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(rx_fifo_errors, take_count<std::uint64_t>(row));
    // The columns frame, compressed and multicast.
    for (int skipped = 0; skipped < 3; ++skipped) {
        CRUCIBLE_TRY(_, take_count<std::uint64_t>(row));
    }
    CRUCIBLE_TRY(tx_bytes, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(tx_packets, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(tx_errors, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(tx_dropped, take_count<std::uint64_t>(row));
    CRUCIBLE_TRY(tx_fifo_errors, take_count<std::uint64_t>(row));
    // The columns colls, carrier and compressed.
    for (int skipped = 0; skipped < 3; ++skipped) {
        CRUCIBLE_TRY(_, take_count<std::uint64_t>(row));
    }
    counters.rx_bytes = rx_bytes;
    counters.rx_packets = rx_packets;
    counters.rx_errors = rx_errors;
    counters.rx_dropped = rx_dropped;
    counters.rx_fifo_errors = rx_fifo_errors;
    counters.tx_bytes = tx_bytes;
    counters.tx_packets = tx_packets;
    counters.tx_errors = tx_errors;
    counters.tx_dropped = tx_dropped;
    counters.tx_fifo_errors = tx_fifo_errors;
    return declare_netdev_counters(counters);
}

[[nodiscard]] ::fixy::Result<DeclaredNetdevCounters, NicTelemetryError> parse_netdev_text_(TextView table,
                                                                                           TextView device) noexcept {
    if (text::trim(table).size() == 0) {
        return ::fixy::err(NicTelemetryError::EmptyInput);
    }
    while (table.size() != 0) {
        text::Field const row = text::split_field(text::take_line(table), ":");
        if (row.key == device) {
            return read_netdev_row(row.value);
        }
    }
    return ::fixy::err(NicTelemetryError::MissingRequiredField);
}

// The counts of the first discipline of the text stand in this order:
//
//    Sent 48904 bytes 567 pkt (dropped 3, overlimits 4 requeues 0)
//    backlog 4Kb 7p requeues 0
//
// A discipline with a rate estimator has its rate in front of the backlog on
// the same line, so the reader looks for words and not for lines.
[[nodiscard]] ::fixy::Result<DeclaredQdiscBacklog, NicTelemetryError> parse_qdisc_text_(TextView input) noexcept {
    if (text::trim(input).size() == 0) {
        return ::fixy::err(NicTelemetryError::EmptyInput);
    }
    CRUCIBLE_TRY(at_drops, text::after_word(input, "(dropped").ok_or(NicTelemetryError::MissingRequiredField));
    TextView rest = at_drops;
    CRUCIBLE_TRY(drops_word, strip_suffix(text::take_word(rest), ","));
    CRUCIBLE_TRY(drops, read_count<std::uint64_t>(drops_word));

    CRUCIBLE_TRY(at_overlimits, text::after_word(rest, "overlimits").ok_or(NicTelemetryError::MissingRequiredField));
    rest = at_overlimits;
    CRUCIBLE_TRY(overlimits, take_count<std::uint64_t>(rest));

    CRUCIBLE_TRY(at_backlog, text::after_word(rest, "backlog").ok_or(NicTelemetryError::MissingRequiredField));
    rest = at_backlog;
    CRUCIBLE_TRY(backlog_bytes, read_tc_size(text::take_word(rest)));
    CRUCIBLE_TRY(packets_word, strip_suffix(text::take_word(rest), "p"));
    CRUCIBLE_TRY(backlog_packets, read_count<std::uint32_t>(packets_word));
    return declare_qdisc_backlog(QdiscBacklog{
        .backlog_bytes = backlog_bytes,
        .backlog_packets = backlog_packets,
        .drops = drops,
        .overlimits = overlimits,
    });
}

// The largest size of a window of TCP: the last of the three counts of
// net.ipv4.tcp_rmem and of net.ipv4.tcp_wmem, after the smallest and the
// preset size.
[[nodiscard]] ::fixy::Result<std::uint32_t, NicTelemetryError> read_largest_window(TextView sizes) noexcept {
    CRUCIBLE_TRY(_, take_count<std::uint32_t>(sizes));
    CRUCIBLE_TRY(_, take_count<std::uint32_t>(sizes));
    return take_count<std::uint32_t>(sizes);
}

// sysctl ends each line with a line feed.  A text with no line feed at its end
// is cut, and its last number can lack digits, so the reader refuses it.
[[nodiscard]] ::fixy::Result<DeclaredSysctlSnapshot, NicTelemetryError> parse_sysctl_text_(TextView input) noexcept {
    if (text::trim(input).size() == 0) {
        return ::fixy::err(NicTelemetryError::EmptyInput);
    }
    if (!::fixy::ends_with(input, "\n")) {
        return ::fixy::err(NicTelemetryError::MalformedRecord);
    }
    ::fixy::Option<std::uint64_t> rmem_max{};
    ::fixy::Option<std::uint64_t> wmem_max{};
    ::fixy::Option<std::uint32_t> tcp_rmem_max{};
    ::fixy::Option<std::uint32_t> tcp_wmem_max{};
    std::uint32_t busy_poll_us = 0;
    while (input.size() != 0) {
        text::Field field = text::split_field(text::take_line(input), "=");
        if (field.key == "net.core.rmem_max") {
            CRUCIBLE_TRY(bytes, take_count<std::uint64_t>(field.value));
            rmem_max = ::fixy::some(bytes);
        } else if (field.key == "net.core.wmem_max") {
            CRUCIBLE_TRY(bytes, take_count<std::uint64_t>(field.value));
            wmem_max = ::fixy::some(bytes);
        } else if (field.key == "net.ipv4.tcp_rmem") {
            CRUCIBLE_TRY(bytes, read_largest_window(field.value));
            tcp_rmem_max = ::fixy::some(bytes);
        } else if (field.key == "net.ipv4.tcp_wmem") {
            CRUCIBLE_TRY(bytes, read_largest_window(field.value));
            tcp_wmem_max = ::fixy::some(bytes);
        } else if (field.key == "net.core.busy_poll") {
            CRUCIBLE_TRY(microseconds, take_count<std::uint32_t>(field.value));
            busy_poll_us = microseconds;
        }
    }
    CRUCIBLE_TRY(rmem_max_bytes, std::move(rmem_max).ok_or(NicTelemetryError::MissingRequiredField));
    CRUCIBLE_TRY(wmem_max_bytes, std::move(wmem_max).ok_or(NicTelemetryError::MissingRequiredField));
    CRUCIBLE_TRY(tcp_rmem_max_bytes, std::move(tcp_rmem_max).ok_or(NicTelemetryError::MissingRequiredField));
    CRUCIBLE_TRY(tcp_wmem_max_bytes, std::move(tcp_wmem_max).ok_or(NicTelemetryError::MissingRequiredField));
    return declare_sysctl_snapshot(SysctlSnapshot{
        .rmem_max_bytes = rmem_max_bytes,
        .wmem_max_bytes = wmem_max_bytes,
        .busy_poll_us = busy_poll_us,
        .tcp_rmem_max_bytes = tcp_rmem_max_bytes,
        .tcp_wmem_max_bytes = tcp_wmem_max_bytes,
    });
}

// The three parsers as the validators of the text of a counter source.  A
// text comes from the kernel or a tool, never from this process, so a parser
// reads it only as the check of its validator.
struct NetdevCountersText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DeclaredNetdevCounters, NicTelemetryError> check(TextView table,
                                                                                         TextView device) noexcept {
        return parse_netdev_text_(table, device);
    }
};

struct QdiscBacklogText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DeclaredQdiscBacklog, NicTelemetryError> check(TextView input) noexcept {
        return parse_qdisc_text_(input);
    }
};

struct SysctlSnapshotText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DeclaredSysctlSnapshot, NicTelemetryError> check(TextView input) noexcept {
        return parse_sysctl_text_(input);
    }
};

}  // namespace

::fixy::Result<DeclaredNetdevCounters, NicTelemetryError> parse_netdev_counters(ExternalTelemetryText table,
                                                                                TextView device) noexcept {
    return admitted_(::fixy::validate<NetdevCountersText>(std::move(table), device));
}

::fixy::Result<DeclaredQdiscBacklog, NicTelemetryError> parse_qdisc_backlog(ExternalTelemetryText text) noexcept {
    return admitted_(::fixy::validate<QdiscBacklogText>(std::move(text)));
}

::fixy::Result<DeclaredSysctlSnapshot, NicTelemetryError> parse_sysctl_snapshot(ExternalTelemetryText text) noexcept {
    return admitted_(::fixy::validate<SysctlSnapshotText>(std::move(text)));
}

}  // namespace crucible::topology
