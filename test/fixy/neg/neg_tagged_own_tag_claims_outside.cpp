// The catalog of the tags decides which source is outside the process.  This tag
// of the caller copies the statement of source::External, but no edge of the
// catalog takes it into Sanitized, so no sanitizer checks a value under it.  The
// record of a Tagged then says that its bytes are own data, and a door at the
// boundary of the process refuses it.

#include <fixy/Tagged.h>
#include <foundation/core/ByteFacts.h>

#include <cstdint>

struct FromMyPeer {
    using opened_only_by_validator = void;
};

template <::foundation::core::OutsideData Value>
int read_length(Value const& value) noexcept;

inline int read_length_of(::fixy::Tagged<std::uint32_t, FromMyPeer> const& length) noexcept {
    return read_length(length);
}

int main() { return 0; }
