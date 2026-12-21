#pragma once

// The reader of the bytes of an embedded BPF object, for a test that loads no
// program.
//
// A BPF object is a relocatable ELF64 object of little-endian data, and the
// ELF reader of the base (foundation/os/Elf.h) reads its sections and its
// symbols.  The reader here gives a word at a byte offset of the bytes of a
// section, the image of an object, the bytes of a section by its name, and
// the offset of each function of a section.  The C structs of the programs
// name their padding _pad, so the compare of a name drops one leading
// underscore of the object.

#include <fixy/Core.h>
#include <foundation/os/Elf.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

namespace elf = ::foundation::os::elf;

using ObjectBytes = ::fixy::View<unsigned char const>;

// The bytes of a little-endian object, read at a byte offset.
class LittleEndian {
public:
    explicit constexpr LittleEndian(ObjectBytes bytes) noexcept : bytes_{bytes} {}

    // The word of Width bytes at offset, or no value past the end.
    template <std::size_t Width>
    [[nodiscard]] ::fixy::Option<std::uint64_t> word_at(std::size_t offset) const noexcept {
        return bytes_.window<Width>(offset).map([](::fixy::View<unsigned char const, Width> word) noexcept {
            std::uint64_t value = 0;
            std::size_t shift = 0;
            for (unsigned char const byte : word) {
                value |= std::uint64_t{byte} << shift;
                shift += 8;
            }
            return value;
        });
    }

    // The word of Width bytes at offset.  The walk reads only inside the
    // parts that the headers bound, so a read past the end ends the test.
    template <std::size_t Width>
    [[nodiscard]] std::uint64_t word(std::size_t offset) const noexcept {
        return word_at<Width>(offset).expect("the walk reads inside the bytes of the object");
    }

    [[nodiscard]] constexpr ObjectBytes bytes() const noexcept { return bytes_; }

    // True when the zero-terminated name at offset is name.  A name that
    // starts with an underscore compares without it.
    [[nodiscard]] bool is_named(std::size_t offset, ::fixy::TextView name) const noexcept {
        if (word<1>(offset) == '_') {
            ++offset;
        }
        std::size_t index = 0;
        for (char const character : name) {
            if (word<1>(offset + index) != static_cast<unsigned char>(character)) {
                return false;
            }
            ++index;
        }
        return word<1>(offset + index) == 0;
    }

private:
    ObjectBytes bytes_;
};

// The image of the bytes of an embedded object.  Each embedded object is a
// relocatable BPF object, so an object of another form ends the test.
[[nodiscard]] inline elf::ElfImage object_image(ObjectBytes bytes) noexcept {
    return elf::ElfImage::read(bytes, elf::FileType::relocatable, elf::Machine::bpf)
        .expect("each embedded object is a relocatable BPF object");
}

// The section of index of image.  The index is below the count of the
// sections, so a section past the bytes ends the test.
[[nodiscard]] inline elf::SectionHeader section_at(elf::ElfImage const& image, elf::SectionIndex index) noexcept {
    return image.section(index).expect("the index names a section inside the bytes of the object");
}

// The bytes of the file that section holds.  A section past the bytes ends
// the test.
[[nodiscard]] inline ObjectBytes bytes_of(elf::ElfImage const& image, elf::SectionHeader const& section) noexcept {
    return image.contents(section).expect("the section is inside the bytes of the object");
}

// The bytes of the section of name, or no value when the object has no such
// section.  Complexity: linear in the sections of the object.
[[nodiscard]] inline ::fixy::Option<ObjectBytes> section_named(elf::ElfImage const& image,
                                                               ::fixy::TextView name) noexcept {
    CRUCIBLE_LET_ELSE(index, image.find_section(name), ::fixy::none);
    return ::fixy::some(bytes_of(image, section_at(image, index)));
}

// The byte offset of each function symbol of the section of index, in the
// order of the symbol table.  A section with more than MostFunctions
// functions ends the test.  Complexity: linear in the sections and the
// symbols of the object.
template <std::size_t MostFunctions>
[[nodiscard]] ::fixy::FixedList<std::uint64_t, MostFunctions> function_offsets(elf::ElfImage const& image,
                                                                               elf::SectionIndex index) noexcept {
    ::fixy::FixedList<std::uint64_t, MostFunctions> offsets{};
    for (std::uint32_t table = 0; table < image.section_count(); ++table) {
        elf::SectionHeader const symbols = section_at(image, elf::SectionIndex{table});
        for (std::uint32_t place = 0; place < image.symbol_count(symbols); ++place) {
            elf::Symbol const symbol =
                image.symbol(symbols, elf::SymbolIndex{place}).expect("the symbol is inside its table");
            bool const is_function_of_section =
                elf::has_kind(symbol, elf::SymbolKind::function) && std::uint32_t{symbol.section} == index.raw();
            if (!is_function_of_section) continue;
            if (offsets.append(symbol.value).is_err()) {
                ::fixy::fatal("a section of the object holds more functions than the list of the reader");
            }
        }
    }
    return offsets;
}

}  // namespace crucible::test
