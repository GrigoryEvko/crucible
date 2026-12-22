#pragma once

// The places of the source behind some addresses of the program.
//
//   SourceLines lines{addresses, LineKind::line};
//   for each address: lines.next_site(), then lines.next_line() up to no value
//
// addr2line of the binutils gives the places through a pipe.  The first line of an
// address is the place of the operation, and each next one is the place that inlined
// it.  With LineKind::function_and_line, the name of the function comes before each
// place.  Without addr2line, no address has a line.

#include "Host.h"
#include "Knowledge.h"
#include "Runtime.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

enum class LineKind : std::uint8_t {
    line,
    function_and_line,
};

// The most addresses of one pipe.
inline constexpr std::size_t kMostSites = 512;
using SiteList = ::fixy::FixedList<Site, kMostSites>;

class SourceLines final {
public:
    SourceLines(SiteList const& sites, LineKind kind) noexcept {
        // With no address, addr2line would wait for one on its standard input.
        if (sites.size() == 0) return;
        Command const command = command_of_(sites, kind);
        output_.start(::fixy::mint_c_text(command.view()).expect("the command has its zero at the end"));
        has_line_ = read_line_();
    }

    // Goes to the lines of the next address.  False when addr2line gives none.
    [[nodiscard]] bool next_site() noexcept {
        while (has_line_ && !is_address_())
            has_line_ = read_line_();
        if (!has_line_) return false;
        has_line_ = read_line_();
        return true;
    }

    // The next line of the address, which the next call replaces.  No value at the end
    // of its lines.
    [[nodiscard]] ::fixy::Option<::fixy::TextView> next_line() noexcept {
        if (!has_line_ || is_address_()) return ::fixy::none;
        shown_ = line_;
        has_line_ = read_line_();
        // The number of a branch behind a place says nothing for a person.
        return ::fixy::some(text_before_(shown_.view(), " (discriminator"));
    }

private:
    using Command = ::fixy::FixedText<64 + 24 * kMostSites>;

    // The command, with a zero at its end.  A site is the address after its call, so the
    // call stands one byte before it.
    [[nodiscard]] static Command command_of_(SiteList const& sites, LineKind kind) noexcept {
        Command command{};
        ::fixy::FixedText<64> part{};
        ::fixy::TextView const options =
            kind == LineKind::line ? ::fixy::TextView{"-aise"} : ::fixy::TextView{"-aiCfse"};
        // The shell of the command is a child of this process.
        add_(command, ::fixy::format(part, "exec addr2line {} /proc/$PPID/exe", options).expect("the text has room"));
        for (Site const site : sites) {
            std::uint64_t const offset = ::fixy::wrapping_sub(site.raw(), program_base().raw() + 1);
            add_(command, ::fixy::format(part, " 0x{}", ::fixy::Hex<16>{offset}).expect("the text has room"));
        }
        command.append('\0').expect("the command has room for its zero");
        return command;
    }
    static void add_(Command& command, ::fixy::TextView part) noexcept {
        command.append(part).expect("the command has room for each address");
    }

    [[nodiscard]] static ::fixy::TextView text_before_(::fixy::TextView text, ::fixy::TextView mark) noexcept {
        for (std::size_t place = 0; place < text.size(); ++place)
            if (text.suffix_after(place).prefix_up_to(mark.size()) == mark) return text.prefix_up_to(place);
        return text;
    }

    [[nodiscard]] bool is_address_() const noexcept { return line_.view().prefix_up_to(2) == ::fixy::TextView{"0x"}; }
    // A name of a function can be longer than the buffer.  Its rest then goes away.
    [[nodiscard]] bool read_line_() noexcept {
        line_.clear();
        for (::fixy::Option<char> next = output_.next(); next.is_some(); next = output_.next()) {
            for (char const character : next) {
                if (character == '\n') return true;
                static_cast<void>(line_.append(character));
            }
        }
        return line_.size() != 0;
    }

    CommandOutput output_;
    ::fixy::FixedText<8192> line_{};
    ::fixy::FixedText<8192> shown_{};
    bool has_line_ = false;
};

}  // namespace crucible::test::model
