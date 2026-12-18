// The compile-time checks of foundation/os/File.h.

#include <foundation/os/File.h>

#include <foundation/os/Directory.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::os {

namespace {

// True when TYPE is a path of the doors: an AbsoluteCText, or an
// AbsolutePathText of a capacity.
[[nodiscard]] consteval bool is_path_type(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cvref(type));
    if (bare == ^^AbsoluteCText) return true;
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^AbsolutePathText;
}

// True when a parameter of FUNCTION has the type WANTED.
[[nodiscard]] consteval bool takes_type(std::meta::info function, std::meta::info wanted) {
    return ::foundation::reflect::find_parameter(
               function,
               [wanted](std::meta::info parameter) {
                   return std::meta::dealias(std::meta::remove_cvref(std::meta::type_of(parameter))) == wanted;
               })
        != std::meta::info{};
}

// True when a parameter of FUNCTION is a path of the doors.
[[nodiscard]] consteval bool takes_path(std::meta::info function) {
    return ::foundation::reflect::find_parameter(
               function, [](std::meta::info parameter) { return is_path_type(std::meta::type_of(parameter)); })
        != std::meta::info{};
}

// The walk over the functions of foundation::os that are not templates.  A
// door that opens a path reads outside the process and can wait in the
// kernel, so it takes the tags IO and Block.  The value is the count of the
// doors that take a path, or zero when one of them takes no tag.  A namespace
// has no access control, so the current context reads each of its members.
// The functions of the nested namespace detail, such as the floor with no
// tag, are not members of this namespace.  A template, such as the FixedText
// form of read_file and for_each_entry, has no parameters to read, so the
// fixtures neg_os_read_file_without_tags and
// neg_os_read_file_from_a_context_without_io hold the rule for it.
[[nodiscard]] consteval std::size_t count_tagged_path_doors() {
    std::size_t count = 0;
    bool has_untagged_door = false;
    static_cast<void>(::foundation::reflect::find_member(
        ^^::foundation::os, std::meta::access_context::current(), [&count, &has_untagged_door](std::meta::info member) {
          if (!std::meta::is_function(member) || !takes_path(member)) return false;
          bool const is_tagged =
              takes_type(member, ^^::foundation::core::IO) && takes_type(member, ^^::foundation::core::Block);
          has_untagged_door = has_untagged_door || !is_tagged;
          ++count;
          return false;
        }));
    return has_untagged_door ? 0 : count;
}

// The View form of read_file is a door with a path, so the walk finds at
// least one door.  A walk that finds none reads no door, and it would pass
// with no door gated.
static_assert(count_tagged_path_doors() >= 1, "A function of foundation::os takes an absolute path and no tag IO "
                                              "or no tag Block, or the walk found no door.  Give the door the "
                                              "two tags of foundation/core/IoTag.h, so that only a context "
                                              "reads the file.");

// The word of a regular file only puts kOpenat2Regular above the flags of the
// int, and keeps the flags of the int.  src/foundation/os/Syscall.cpp holds
// kOpenat2Regular to OPENAT2_REGULAR and kOpenCloseOnExec to O_CLOEXEC.
constexpr OpenHowFlags kRegularWord = regular_only_word(
    OpenHowFlags{kOpenCloseOnExec},
    mint_flag_admitted<KernelFlag::open_regular_only>(KernelVersion{7, 2, 0}).expect("Linux 7.2 has OPENAT2_REGULAR"));
static_assert(kRegularWord.raw() == (kOpenat2Regular | std::uint64_t{kOpenCloseOnExec}));
static_assert(kRegularWord.is_regular_only() && kRegularWord.open_flags() == kOpenCloseOnExec);
static_assert(!OpenHowFlags{kOpenCloseOnExec}.is_regular_only());

// The seal of the word refuses each byte route, so no std::bit_cast makes a
// word with kOpenat2Regular.  The copy stays trivial, so the word still goes
// in a register, and the seal adds no byte.
static_assert(!std::is_trivially_copyable_v<OpenHowFlags>);
static_assert(std::is_trivially_copy_constructible_v<OpenHowFlags>);
static_assert(sizeof(OpenHowFlags) == sizeof(std::uint64_t));

}  // namespace

}  // namespace foundation::os
