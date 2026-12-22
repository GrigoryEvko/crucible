#pragma once

// The steps of one execution of the model checker, for a person who reads a
// failure.
//
//   thread 2  load acquire      cell 1  value 0, newest 1    Atomic.h:812 < ring.cpp:40
//
// A step names its thread, its operation, its cell and its value.  A load of an
// old message also names the newest one.  The lines are the place of the
// operation in the source and the places that inlined it, from the innermost one
// (test/model/Lines.h).  Without addr2line the report has the address in their place.

#include "Knowledge.h"
#include "Lines.h"
#include "Runtime.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

[[nodiscard]] constexpr ::fixy::TextView name_of(Order order) noexcept {
    switch (order) {
        case Order::relaxed:
            return "relaxed";
        case Order::acquire:
            return "acquire";
        case Order::release:
            return "release";
        case Order::acq_rel:
            return "acq_rel";
        case Order::seq_cst:
        default:
            return "seq_cst";
    }
}

// One step.  cell is kNoCell for a step without a cell, such as a fence.
struct Step final {
    static constexpr std::uint32_t kNoCell = ~std::uint32_t{0};

    ::fixy::TextView what{};
    Site site{std::uint64_t{0}};
    std::uint64_t value = 0;
    std::uint64_t newest = 0;
    std::uint32_t cell = kNoCell;
    ThreadIndex thread = ::fixy::index<0>();
    Order order = Order::relaxed;
};

class Trace final {
public:
    void clear() noexcept {
        steps_.clear();
        dropped_ = 0;
    }

    // Keeps step.  The first kMostSites steps of an execution stay.
    void append(Step const& step) noexcept {
        if (steps_.append(step).is_err()) ++dropped_;
    }

    // Writes each step to standard error.
    void print() const noexcept {
        SiteList sites{};
        for (Step const& step : steps_)
            keep(sites, step.site);
        SourceLines lines{sites, LineKind::line};
        for (Step const& step : steps_) {
            ::fixy::report(::fixy::Sink::Err, "  thread {}  {}{}", step.thread.raw(),
                           ::fixy::Padded<16, ::fixy::Align::Left>{step.what},
                           ::fixy::Padded<8, ::fixy::Align::Left>{name_of(step.order)});
            if (step.cell != Step::kNoCell)
                ::fixy::report(::fixy::Sink::Err, "  cell {}  value {}", step.cell, step.value);
            if (step.cell != Step::kNoCell && step.newest != step.value)
                ::fixy::report(::fixy::Sink::Err, ", newest {}", step.newest);
            print_lines_(lines, step.site);
        }
        if (dropped_ != 0) ::fixy::report(::fixy::Sink::Err, "  and {} more steps\n", dropped_);
    }

private:
    static void print_lines_(SourceLines& lines, Site site) noexcept {
        if (!lines.next_site()) {
            ::fixy::report(::fixy::Sink::Err, "  at {}\n", ::fixy::Hex<16>{site.raw()});
            return;
        }
        ::fixy::TextView mark{"    "};
        for (auto line = lines.next_line(); line.is_some(); line = lines.next_line()) {
            for (::fixy::TextView const place : line)
                ::fixy::report(::fixy::Sink::Err, "{}{}", mark, place);
            mark = " < ";
        }
        ::fixy::report(::fixy::Sink::Err, "\n");
    }

    ::fixy::FixedList<Step, kMostSites> steps_{};
    std::size_t dropped_ = 0;
};

}  // namespace crucible::test::model
