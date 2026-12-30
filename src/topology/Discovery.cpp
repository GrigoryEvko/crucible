#include <crucible/topology/Discovery.h>

#include <crucible/topology/TextFields.h>

namespace crucible::topology {

namespace {

using ::fixy::TextView;

// The value that a parser admitted, with no tag.  Each parser is the check of
// a validator of its text (validate of fixy/Tagged.h), and the tag Sanitized
// of its result names only the door that the text passed.
template <class Value>
[[nodiscard]] ::fixy::Result<Value, DiscoveryError>
admitted_(::fixy::Result<::fixy::Tagged<Value, ::fixy::tags::source::Sanitized>, DiscoveryError>&& checked) noexcept {
    return std::move(checked).map([](::fixy::Tagged<Value, ::fixy::tags::source::Sanitized> admitted) noexcept {
        return std::move(admitted).into();
    });
}

// A record line of a discovery tool is a key, a colon or a tab, and a value.
[[nodiscard]] constexpr text::Field split_key_value(TextView line) noexcept { return text::split_field(line, ":\t"); }

[[nodiscard]] constexpr DiscoveryNodeKind node_kind_from_lspci(TextView cls, TextView dev) noexcept {
    if (text::contains_ignoring_case(cls, "ethernet") || text::contains_ignoring_case(cls, "network")) {
        return DiscoveryNodeKind::NicPort;
    }
    if (text::contains_ignoring_case(cls, "vga") || text::contains_ignoring_case(cls, "3d")
        || text::contains_ignoring_case(dev, "gpu") || text::contains_ignoring_case(dev, "nvidia")
        || text::contains_ignoring_case(dev, "amd")) {
        return DiscoveryNodeKind::Gpu;
    }
    if (text::contains_ignoring_case(cls, "non-volatile") || text::contains_ignoring_case(dev, "nvme")) {
        return DiscoveryNodeKind::NvmeNamespace;
    }
    if (text::contains_ignoring_case(cls, "bridge")) {
        return DiscoveryNodeKind::PcieRoot;
    }
    return DiscoveryNodeKind::PcieLaneGroup;
}

// The three texts of one record that name a node.
struct NodeTexts {
    TextView vendor{};
    TextView model{};
    TextView bus_info{};
};

// Copies a text of a tool into a vendor string of a fact, or gives false and
// keeps the field when the text holds more characters than a fact keeps
// (copy_vendor_discovery_string).
[[nodiscard]] bool copy_into(TextView source, VendorDiscoveryString& field) noexcept {
    return copy_vendor_discovery_string(source).match(
        [&field](VendorDiscoveryString copied) noexcept {
            field = copied;
            return true;
        },
        []() noexcept { return false; });
}

// The fact of a node from the texts of one record, or no value when a text
// holds more characters than a fact keeps.  The caller refuses such a record.
[[nodiscard]] ::fixy::Option<DiscoveryNodeFact> node_fact_of(cog::CogKind kind, NodeTexts texts) noexcept {
    DiscoveryNodeFact fact{.kind = kind};
    bool const is_kept = copy_into(texts.vendor, fact.vendor) && copy_into(texts.model, fact.model)
                      && copy_into(texts.bus_info, fact.bus_info);
    if (!is_kept) return ::fixy::none;
    return ::fixy::some(fact);
}

// The node of one lspci record, and its edge from node 0.  A record with a
// text that a fact does not keep counts as seen and not as admitted.
template <std::size_t MaxNodes, std::size_t MaxEdges>
[[nodiscard]] ::fixy::Result<::fixy::Unit, DiscoveryError>
flush_lspci_record(DiscoverySnapshot<MaxNodes, MaxEdges>& snapshot, TextView slot, TextView cls, TextView vendor,
                   TextView device, std::uint16_t& records, std::uint16_t& admitted) noexcept {
    if (slot.size() == 0 && cls.size() == 0 && vendor.size() == 0 && device.size() == 0) {
        return ::fixy::Unit{};
    }
    ++records;
    DiscoveryNodeKind node_kind = node_kind_from_lspci(cls, device);
    using Flushed = ::fixy::Result<::fixy::Unit, DiscoveryError>;
    return node_fact_of(cog_kind_from_discovery(node_kind),
                        NodeTexts{.vendor = vendor, .model = device, .bus_info = slot})
        .match(
            [&snapshot, &admitted](DiscoveryNodeFact fact) noexcept -> Flushed {
                fact.level = default_level_for(fact.kind);
                CRUCIBLE_TRY(added, snapshot.add_node(fact));
                ++admitted;
                if (added != 0) {
                    DiscoveryEdgeFact edge{
                        .from_node = 0,
                        .to_node = added,
                        .kind = LinkKind::PciE,
                    };
                    CRUCIBLE_TRY(_, snapshot.add_edge(edge));
                }
                return ::fixy::Unit{};
            },
            []() noexcept -> Flushed { return ::fixy::Unit{}; });
}

// The parser of the lspci tree: it refuses an empty text, and it adds to the
// snapshot a node for each record that a fact keeps.
[[nodiscard]] CRUCIBLE_NOINLINE ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_lspci_text_(TextView input, DefaultDiscoverySnapshot& snapshot) noexcept {
    if (text::trim(input).size() == 0) {
        return ::fixy::err(DiscoveryError::EmptyInput);
    }

    std::uint16_t records = 0;
    std::uint16_t admitted = 0;
    TextView slot{};
    TextView cls{};
    TextView vendor{};
    TextView device{};

    while (input.size() != 0) {
        TextView const line = text::trim(text::take_line(input));
        if (line.size() == 0) {
            CRUCIBLE_TRY(_, flush_lspci_record(snapshot, slot, cls, vendor, device, records, admitted));
            slot = cls = vendor = device = TextView{};
            continue;
        }
        text::Field const field = split_key_value(line);
        if (field.key == "Slot") {
            slot = field.value;
        } else if (field.key == "Class") {
            cls = field.value;
        } else if (field.key == "Vendor") {
            vendor = field.value;
        } else if (field.key == "Device") {
            device = field.value;
        }
    }
    CRUCIBLE_TRY(_, flush_lspci_record(snapshot, slot, cls, vendor, device, records, admitted));
    DiscoverySourceStatus status{
        .source = DiscoverySource::PcieLspci,
        .outcome = admitted == records ? DiscoveryOutcome::Complete : DiscoveryOutcome::Partial,
        .records_seen = records,
        .records_admitted = admitted,
        .error = admitted == records ? DiscoveryError::EmptyInput : DiscoveryError::MalformedRecord,
    };
    static_cast<void>(snapshot.record(status));
    return status;
}

// The parser of the information of ethtool: it refuses a node index past the
// snapshot and an empty text, and it keeps each field in the fact of the node.
// ethtool writes each of the three lines for each device, so a text that lacks
// one gives the outcome Partial.
[[nodiscard]] CRUCIBLE_NOINLINE ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_ethtool_info_text_(TextView input, DefaultDiscoverySnapshot& snapshot, std::uint16_t node_index) noexcept {
    if (node_index >= snapshot.node_count()) {
        return ::fixy::err(DiscoveryError::InvalidNodeIndex);
    }
    if (text::trim(input).size() == 0) {
        return ::fixy::err(DiscoveryError::EmptyInput);
    }

    std::uint16_t records = 0;
    ::fixy::Option<TextView> driver{};
    ::fixy::Option<TextView> firmware{};
    ::fixy::Option<TextView> bus{};
    while (input.size() != 0) {
        text::Field const field = split_key_value(text::take_line(input));
        if (field.key == "driver") {
            driver = ::fixy::some(field.value);
            ++records;
        } else if (field.key == "firmware-version") {
            firmware = ::fixy::some(field.value);
            ++records;
        } else if (field.key == "bus-info") {
            bus = ::fixy::some(field.value);
            ++records;
        }
    }

    // Each field is a record.  A field with a text that a fact does not keep
    // counts as refused, and the fact keeps the text that it held.  The fact
    // also keeps the text that it held for a line that the input does not have,
    // and for a line of the bus with no text.
    DiscoveryNodeFact fact = *snapshot.node_facts().get(node_index).expect("the node index is below the node count");
    std::uint16_t admitted = records;
    for (TextView const name : driver) {
        if (!copy_into(name, fact.driver)) --admitted;
    }
    for (TextView const version : firmware) {
        if (!copy_into(version, fact.firmware)) --admitted;
    }
    for (TextView const address : bus) {
        if (address.size() != 0 && !copy_into(address, fact.bus_info)) --admitted;
    }
    bool const has_each_line = driver.is_some() && firmware.is_some() && bus.is_some();
    CRUCIBLE_TRY(_, snapshot.update_node(node_index, fact));
    DiscoveryOutcome outcome = DiscoveryOutcome::Complete;
    DiscoveryError error = DiscoveryError::EmptyInput;
    if (records == 0) {
        outcome = DiscoveryOutcome::Failed;
        error = DiscoveryError::MissingRequiredField;
    } else if (admitted != records) {
        outcome = DiscoveryOutcome::Partial;
        error = DiscoveryError::MalformedRecord;
    } else if (!has_each_line) {
        outcome = DiscoveryOutcome::Partial;
        error = DiscoveryError::MissingRequiredField;
    }
    DiscoverySourceStatus status{
        .source = DiscoverySource::EthtoolInfo,
        .outcome = outcome,
        .records_seen = records,
        .records_admitted = admitted,
        .error = error,
    };
    static_cast<void>(snapshot.record(status));
    return status;
}

// The parser of the features of ethtool: it refuses an empty text, and it
// gives the set of the features that the text turns on.  The first word of a
// value is the state of the feature.  The words after it tell why the state
// differs from the wish of the user ("off [requested on]") or that it cannot
// change ("off [fixed]").  The hash of a received frame (receive-hashing) is
// the feature that spreads the frames over the receive queues.
[[nodiscard]] CRUCIBLE_NOINLINE ::fixy::Result<::fixy::Bits<cog::NicFeature>, DiscoveryError>
parse_ethtool_features_text_(TextView input) noexcept {
    if (text::trim(input).size() == 0) {
        return ::fixy::err(DiscoveryError::EmptyInput);
    }
    ::fixy::Bits<cog::NicFeature> bits{};
    while (input.size() != 0) {
        text::Field const field = split_key_value(text::take_line(input));
        if (text::first_word(field.value) != "on") {
            continue;
        }
        if (field.key == "tcp-segmentation-offload") {
            bits.set(cog::NicFeature::Tso);
        } else if (field.key == "generic-segmentation-offload") {
            bits.set(cog::NicFeature::Gso);
        } else if (field.key == "generic-receive-offload") {
            bits.set(cog::NicFeature::Gro);
        } else if (field.key == "large-receive-offload") {
            bits.set(cog::NicFeature::Lro);
        } else if (field.key == "receive-hashing") {
            bits.set(cog::NicFeature::Rss);
        } else if (field.key == "hw-tc-offload") {
            bits.set(cog::NicFeature::TcEbpf);
        }
    }
    return bits;
}

// The parser of the LLDP neighbors: it refuses an empty text and a snapshot
// with no node, and it adds a node and an edge for each neighbor that a fact
// keeps.
[[nodiscard]] CRUCIBLE_NOINLINE ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_lldp_text_(TextView input, DefaultDiscoverySnapshot& snapshot) noexcept {
    if (text::trim(input).size() == 0) {
        return ::fixy::err(DiscoveryError::EmptyInput);
    }
    if (snapshot.node_count() == 0) {
        return ::fixy::err(DiscoveryError::InvalidNodeIndex);
    }

    std::uint16_t records = 0;
    std::uint16_t admitted = 0;
    TextView iface{};
    TextView sys_name{};
    TextView port_id{};
    TextView line_rate{};
    // A record with a text that a fact does not keep counts as seen and not as
    // admitted.
    using Flushed = ::fixy::Result<::fixy::Unit, DiscoveryError>;
    auto flush = [&]() noexcept -> Flushed {
        if (iface.size() == 0 && sys_name.size() == 0 && port_id.size() == 0) {
            return ::fixy::Unit{};
        }
        ++records;
        return node_fact_of(cog::CogKind::NicPort, NodeTexts{.vendor = "lldp", .model = sys_name, .bus_info = port_id})
            .match(
                [&](DiscoveryNodeFact peer) noexcept -> Flushed {
                    CRUCIBLE_TRY(idx, snapshot.add_node(peer));
                    CRUCIBLE_TRY(_, snapshot.add_edge(DiscoveryEdgeFact{
                                        .from_node = 0,
                                        .to_node = idx,
                                        .kind = LinkKind::Ethernet,
                                        .bandwidth_bytes_per_sec = text::parse_line_rate(line_rate),
                                    }));
                    ++admitted;
                    return ::fixy::Unit{};
                },
                []() noexcept -> Flushed { return ::fixy::Unit{}; });
    };

    while (input.size() != 0) {
        TextView const line = text::trim(text::take_line(input));
        if (line.size() == 0) {
            CRUCIBLE_TRY(_, flush());
            iface = sys_name = port_id = line_rate = TextView{};
            continue;
        }
        text::Field const field = split_key_value(line);
        if (field.key == "Interface") {
            iface = field.value;
        } else if (field.key == "LineRate") {
            line_rate = field.value;
        } else if (field.key == "SysName" || field.key == "SysName:") {
            sys_name = field.value;
        } else if (field.key == "PortID" || field.key == "PortID:") {
            port_id = field.value;
        }
    }
    CRUCIBLE_TRY(_, flush());

    DiscoveryOutcome outcome = DiscoveryOutcome::Complete;
    DiscoveryError error = DiscoveryError::EmptyInput;
    if (admitted == 0) {
        outcome = DiscoveryOutcome::Failed;
        error = DiscoveryError::MissingRequiredField;
    } else if (admitted != records) {
        outcome = DiscoveryOutcome::Partial;
        error = DiscoveryError::MalformedRecord;
    }
    DiscoverySourceStatus status{
        .source = DiscoverySource::Lldp,
        .outcome = outcome,
        .records_seen = records,
        .records_admitted = admitted,
        .error = error,
    };
    static_cast<void>(snapshot.record(status));
    return status;
}

// The four parsers as the validators of the text of a tool.  A text comes
// from a tool or a peer, never from this process, so a parser reads it only
// as the check of its validator.  Each parser body stays out of line
// (CRUCIBLE_NOINLINE): a copy inlined through validate gives a false
// maybe-uninitialized warning in the ThreadSanitizer build of GCC 16.
struct LspciTreeText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
    check(TextView input, DefaultDiscoverySnapshot& snapshot) noexcept {
        return parse_lspci_text_(input, snapshot);
    }
};

struct EthtoolInfoText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
    check(TextView input, DefaultDiscoverySnapshot& snapshot, std::uint16_t node_index) noexcept {
        return parse_ethtool_info_text_(input, snapshot, node_index);
    }
};

struct EthtoolFeaturesText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<::fixy::Bits<cog::NicFeature>, DiscoveryError> check(TextView input) noexcept {
        return parse_ethtool_features_text_(input);
    }
};

struct LldpNeighborsText {
    using earned_tag = ::fixy::tags::source::Sanitized;
    [[nodiscard]] static ::fixy::Result<DiscoverySourceStatus, DiscoveryError>
    check(TextView input, DefaultDiscoverySnapshot& snapshot) noexcept {
        return parse_lldp_text_(input, snapshot);
    }
};

}  // namespace

::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_lspci_vmm_tree(ExternalDiscoveryText text, DefaultDiscoverySnapshot& snapshot) noexcept {
    return admitted_(::fixy::validate<LspciTreeText>(std::move(text), snapshot));
}

::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_ethtool_info(ExternalDiscoveryText text, DefaultDiscoverySnapshot& snapshot, std::uint16_t node_index) noexcept {
    return admitted_(::fixy::validate<EthtoolInfoText>(std::move(text), snapshot, node_index));
}

::fixy::Result<::fixy::Bits<cog::NicFeature>, DiscoveryError>
parse_ethtool_features(ExternalDiscoveryText text) noexcept {
    return admitted_(::fixy::validate<EthtoolFeaturesText>(std::move(text)));
}

::fixy::Result<DiscoverySourceStatus, DiscoveryError>
parse_lldp_neighbors(ExternalDiscoveryText text, DefaultDiscoverySnapshot& snapshot) noexcept {
    return admitted_(::fixy::validate<LldpNeighborsText>(std::move(text), snapshot));
}

}  // namespace crucible::topology
