// The compile-time checks of foundation/os/EntryName.h.

#include <foundation/os/EntryName.h>

#include <foundation/os/PathText.h>

#include <type_traits>

namespace foundation::os {

// A name comes only from the door of a listing and from try_from: no
// constructor of it is public, and the seal refuses each byte route.  A name
// copies.
static_assert(!std::is_default_constructible_v<EntryName>);
static_assert(!std::is_constructible_v<EntryName, core::CText>);
static_assert(!std::is_trivially_copyable_v<EntryName>);
static_assert(std::is_nothrow_copy_constructible_v<EntryName>);

// A name is a part of a path.
static_assert(PathPart<EntryName>);

// try_from admits one final name, and refuses an empty text, "." and "..",
// and a text that holds a "/".  The name borrows the characters of the text.
[[nodiscard]] consteval bool is_entry_name(core::CText text) { return EntryName::try_from(text).is_some(); }
[[nodiscard]] consteval bool keeps_the_characters(core::CText text) {
    return EntryName::try_from(text).is_some_and([text](EntryName name) { return name.view() == text.view(); });
}
static_assert(is_entry_name("file") && is_entry_name("a.tmp-00") && is_entry_name("...") && is_entry_name(".hidden"));
static_assert(!is_entry_name("") && !is_entry_name(".") && !is_entry_name(".."));
static_assert(!is_entry_name("a/b") && !is_entry_name("/") && !is_entry_name("file/"));
static_assert(keeps_the_characters("cipher-root"));

}  // namespace foundation::os
