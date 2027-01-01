// The dialog of two threads: a question, some work, its answer, some work, and so on.
//
// Rows
//   estimate  two loads of a line and the work of both sides.  The load is the mean of loads
//             of lines that the other core wrote, each after the one before it.  It is the
//             time of a dialog whose sides load each message right after its store.  It is
//             no bound: a look that is on its way at the time of the store pays only the way
//             back, so a row can be less than the estimate.  The load also differs from
//             start to start of the program, by 10 % on one pair of cores of an EPYC 9754
//   poll      one line for each direction.  The sender stores the message, and the reader
//             reads the line and pauses until the message is there
//   looks     fixy/concurrent/TurnWire.h with no word about the work of the other side
//   knows     the same wire, and each side states the work of its own message, as a cost
//             function of a handler can do
//   session   the dialog as a session over the channel of its protocol
//             (fixy/session/ProtocolChannel.h), whose lines are the wire.  Its questions
//             also carry the branch that ends the dialog.  It compares with the row looks
//
// Work
//   A side works for 0 to N - 1 chained multiplies.  The count and the result come from the
//   message that it heard, so no core can work ahead.  Each row starts from a value of its
//   own, so the branch predictor cannot learn the counts of an earlier row.  N is 1, 40,
//   100, 200, 300, 600 and 1000.
//   Two more rows have a work that changes at once: each side works for 2000 multiplies in
//   each message and then for none, and the other way.  They show how fast a side forgets and
//   learns the time of its answers.  They give the mean trip before the change and in five
//   windows after it.
//
// Places
//   Each row runs two times: with the partner in the L3 group of the measuring thread, and
//   with the partner in a different one.  A spread with no CPU outside the group gives no
//   row of the second place.
//
// Times
//   One sample is one trip: the send of the question, the wait, the answer and the work of
//   the measuring side.  The report gives p50, p99 and the maximum.  The clock steps by 10
//   to 20 ns, and the estimate is a mean, so the table also gives the mean.  A side can find a
//   speed and keep it for its life, so the row of each form runs kRounds times, in turns
//   with the other forms.  The table gives the median of the rounds and their spread.
//   A side finds each message by looks or by polls (fixy/concurrent/ArrivalGuess.h).  The rows
//   of the bare wire give the part of the messages of both sides that came by polls.
//
// Command
//   python3 utils/bin/loop bench --cores 9 bench_dialog

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/TurnWire.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/session/ProtocolChannel.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/WorkChain.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include "bench_harness.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::core::WorkChain;
using ::foundation::core::WorkSteps;

// The context of the raw probe door.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::Alloc kAlloc = eff::testing::test().alloc;
constexpr std::size_t kRounds = 5;
constexpr std::size_t kSamples = 40000;
constexpr std::size_t kWarmup = 4000;
constexpr std::size_t kMostMs = 400;

struct WorkRangeTag final {};
// The work of a side is 0 to this many multiplies less one.
using WorkRange = ::fixy::Id<WorkRangeTag, std::uint32_t>;
constexpr ::fixy::FixedArray<WorkRange, 7> kRanges{WorkRange{1},   WorkRange{40},  WorkRange{100}, WorkRange{200},
                                                   WorkRange{300}, WorkRange{600}, WorkRange{1000}};

enum class Form : std::uint8_t {
    Poll,
    Looks,
    Knows,
    Session,
};
constexpr std::size_t kForms = 4;

[[nodiscard]] ::fixy::TextView name_of(Form form) noexcept {
    if (form == Form::Poll) return ::fixy::TextView{"poll"};
    if (form == Form::Looks) return ::fixy::TextView{"looks"};
    if (form == Form::Knows) return ::fixy::TextView{"knows"};
    return ::fixy::TextView{"session"};
}

// The message that ends the dialog of a row.
constexpr std::uint64_t kLastMessage = 0;

// ── The work of a side ───────────────────────────────────────────────

[[nodiscard]] constexpr std::uint64_t mix(std::uint64_t value) noexcept { return value * 0x9E3779B97F4A7C15ULL; }

// The multiplies of the work for a message, from 0 to range - 1.
[[nodiscard]] constexpr WorkSteps count_work(std::uint64_t message, WorkRange range) noexcept {
    return WorkSteps{((mix(message) >> 32) * range.raw()) >> 32};
}

// The next message of a side, after steps multiplies of work for the message that it heard.
// The chain waits for the message, and the result waits for the chain.  The message is odd,
// so it is never kLastMessage.
[[nodiscard, gnu::always_inline]] inline std::uint64_t work_by(std::uint64_t message, WorkSteps steps) noexcept {
    WorkChain chain = WorkChain::after(message);
    chain.wait(steps);
    std::uint64_t const next = mix(message) ^ (message >> 29);
    return chain.with_held(next, [](std::uint64_t const& held) noexcept { return held | 1; });
}
[[nodiscard, gnu::always_inline]] inline std::uint64_t work_for(std::uint64_t message, WorkRange range) noexcept {
    return work_by(message, count_work(message, range));
}

// ── The forms of a dialog ────────────────────────────────────────────

// The maker of the proofs of the two sides.  Each side runs on one thread of a row.
struct DialogOwner final {
    template <class Wire>
    [[nodiscard]] static typename Wire::asker_proof asker() noexcept {
        return typename Wire::asker_proof{};
    }
    template <class Wire>
    [[nodiscard]] static typename Wire::answerer_proof answerer() noexcept {
        return typename Wire::answerer_proof{};
    }
};
using Wire = cc::TurnWire<std::uint64_t, std::uint64_t, DialogOwner>;

// One line for each direction.  A message is the item, and its number stands beside it.
struct alignas(128) PollLine {
    ::fixy::Atomic<std::uint64_t> number{0};
    ::fixy::Atomic<std::uint64_t> item{0};
};
struct PollWire {
    PollLine questions{};
    PollLine answers{};
};

[[gnu::always_inline]] inline void send_by_line(PollLine& line, std::uint64_t number, std::uint64_t item) noexcept {
    line.item.store_release(item);
    line.number.store_release(number);
}
[[nodiscard, gnu::always_inline]] inline std::uint64_t hear_by_line(PollLine const& line,
                                                                    std::uint64_t number) noexcept {
    while (line.number.load_acquire() != number)
        CRUCIBLE_SPIN_PAUSE;
    return line.item.load_acquire();
}

// The two sides of a dialog of one form.  Each side lives in the frame of its thread.
template <Form Kind>
struct Home final {
    Wire wire{cc::single_wire};
    // The messages of each side that came by polls, and the questions.  Each side writes its
    // own counts after its last message.
    alignas(128) std::uint64_t polled_answers = 0;
    alignas(128) std::uint64_t polled_questions = 0;
    std::uint64_t questions = 0;
};
template <>
struct Home<Form::Poll> final {
    PollWire wire{};
};

template <Form Kind>
class Asker final {
    Home<Kind>& home_;
    typename Wire::AskerPosition own_;
    WorkRange range_;

public:
    Asker(Home<Kind>& home, WorkRange range) noexcept
        : home_{home}, own_{home.wire.open_asker(DialogOwner::asker<Wire>())}, range_{range} {}

    void ask(std::uint64_t message) noexcept { home_.wire.ask_proven(DialogOwner::asker<Wire>(), own_, message); }
    [[nodiscard, gnu::always_inline]] std::uint64_t hear(std::uint64_t asked) noexcept {
        WorkSteps const known = Kind == Form::Knows ? count_work(asked, range_) : ::foundation::core::kNoWork;
        while (true) {
            for (std::uint64_t const answer :
                 home_.wire.try_hear_answer_proven(DialogOwner::asker<Wire>(), own_, known))
                return answer;
            CRUCIBLE_SPIN_PAUSE;
        }
    }
    // Sends the last message, and tells how the answers came.
    void end() noexcept {
        ask(kLastMessage);
        home_.polled_answers = own_.count_polled(kTest);
    }
};
template <>
class Asker<Form::Poll> final {
    Home<Form::Poll>& home_;
    std::uint64_t number_ = 0;

public:
    Asker(Home<Form::Poll>& home, WorkRange /*range*/) noexcept : home_{home} {}

    void ask(std::uint64_t message) noexcept { send_by_line(home_.wire.questions, ++number_, message); }
    [[nodiscard]] std::uint64_t hear(std::uint64_t /*asked*/) noexcept {
        return hear_by_line(home_.wire.answers, number_);
    }
    void end() noexcept { ask(kLastMessage); }
};

// The whole dialog of the partner: it answers each question until the last message.
// work(question, number) gives the answer to the question with that number, from 0 on.
template <Form Kind, class Work>
void answer_all(Home<Kind>& home, WorkRange range, Work const& work) noexcept {
    if constexpr (Kind == Form::Poll) {
        for (std::uint64_t number = 1;; ++number) {
            std::uint64_t const question = hear_by_line(home.wire.questions, number);
            if (question == kLastMessage) return;
            send_by_line(home.wire.answers, number, work(question, number - 1));
        }
    } else {
        typename Wire::AnswererPosition own = home.wire.open_answerer(DialogOwner::answerer<Wire>());
        std::uint64_t said = kLastMessage;
        for (std::uint64_t number = 0;; ++number) {
            // The first question comes after no answer, so its sender did no known work.
            WorkSteps const known =
                Kind == Form::Knows && said != kLastMessage ? count_work(said, range) : ::foundation::core::kNoWork;
            ::fixy::Option<std::uint64_t> question = ::fixy::none;
            while ((question = home.wire.try_hear_question_proven(DialogOwner::answerer<Wire>(), own, known)).is_none())
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const heard = std::move(question).value_or(kLastMessage);
            if (heard == kLastMessage) {
                home.polled_questions = own.count_polled(kTest);
                home.questions = number;
                return;
            }
            said = work(heard, number);
            home.wire.answer_proven(DialogOwner::answerer<Wire>(), own, said);
        }
    }
}

// ── The rows ─────────────────────────────────────────────────────────

enum class Place : std::uint8_t {
    OneGroup,
    TwoGroups,
};
[[nodiscard]] ::fixy::TextView words_of(Place place) noexcept {
    return place == Place::OneGroup ? ::fixy::TextView{"one L3 group"} : ::fixy::TextView{"two L3 groups"};
}

// The first CPU of the spread inside or outside the L3 group of the measuring CPU, or none.
// Complexity: linear in the slots of the spread.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> partner_cpu_of(bench::Spread const& spread, Place place) noexcept {
    CRUCIBLE_LET_ELSE(main_cpu, spread.of_slot(bench::kMeasuringSlot), ::fixy::none);
    ::fixy::AffinityMask const group = bench::read_l3_group(main_cpu);
    if (group.is_empty()) return ::fixy::none;
    for (std::uint32_t slot = 1; slot < spread.count(); ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
            if (group.holds(cpu) == (place == Place::OneGroup)) return ::fixy::some(cpu);
        }
    }
    return ::fixy::none;
}

[[nodiscard]] ::fixy::CpuIndex main_cpu_of(bench::Spread const& spread) noexcept {
    return spread.of_slot(bench::kMeasuringSlot).expect("a spread has the CPU of the measuring thread");
}

// One round of one form: the report of its trips, and the part of the messages of both sides
// that came by polls, for a form that can tell it.
struct FormRound final {
    bench::Report report{};
    ::fixy::Option<double> polled = ::fixy::none;
};

// The bare wire has no owner that makes it safe for two threads, so the row runs through the
// door for a bare state.
template <Form Kind>
[[nodiscard]] FormRound run_form(bench::Spread const& spread, ::fixy::CpuIndex partner, Place place, WorkRange range,
                                 std::uint64_t first) {
    ::fixy::CpuIndex const main_cpu = main_cpu_of(spread);
    ::fixy::Box<Home<Kind>> box = ::fixy::mint_box<Home<Kind>>(kAlloc);
    FormRound measured{};
    box = ::fixy::with_mut(
        std::move(box), [main_cpu, partner, place, range, first, &measured](Home<Kind>& home) noexcept {
            auto measure = [&home, &report = measured.report, main_cpu, place, range, first]() noexcept {
                bench::pin_calling_thread_to(main_cpu).expect("the pin of the measuring side");
                Asker<Kind> asker{home, range};
                std::uint64_t message = first;
                report = bench::Run{bench::format_name("dialog {}, work 0 to {}, {}", name_of(Kind), range.raw() - 1,
                                                       words_of(place))}
                             .core(main_cpu)
                             .batch(1)
                             .samples(kSamples)
                             .warmup(kWarmup)
                             .max_wall_ms(kMostMs)
                             .measure([&asker, &message, range] {
                                 asker.ask(message);
                                 message = work_for(asker.hear(message), range);
                             });
                asker.end();
            };
            auto answer = [&home, partner, range]() noexcept {
                bench::pin_calling_thread_to(partner).expect("the pin of the partner");
                answer_all<Kind>(home, range, [range](std::uint64_t question, std::uint64_t /*number*/) noexcept {
                    return work_for(question, range);
                });
            };
            ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, kTest,
                                                 "the bare wire is the state under test",
                                                 ::fixy::thread::ThreadOptions{}, std::move(measure), std::move(answer))
                .expect("the thread door starts the two sides of a row");
            if constexpr (Kind != Form::Poll) {
                measured.polled = ::fixy::some(static_cast<double>(home.polled_answers + home.polled_questions)
                                               / static_cast<double>(2 * home.questions));
            }
        });
    return measured;
}

// ── The dialog as a session ──────────────────────────────────────────

namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;

struct AskingSide;
struct AnsweringSide;
struct DialogSides {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<AskingSide, AnsweringSide>;
};
struct AskingSide {
    using permission_row = eff::Row<>;
    using permission_parent = DialogSides;
};
struct AnsweringSide {
    using permission_row = eff::Row<>;
    using permission_parent = DialogSides;
};
using SidesCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using DialogProto = s::Loop<s::Select<s::Send<std::uint64_t, s::Recv<std::uint64_t, s::Continue>>, s::End>>;

// The report of a row, in the frame of the row.  The asking body fills the slot, and the row takes
// the report after both threads joined.  A body cannot give it back, because it gives back the end
// of its session.
struct AskingBody;
struct RowReportRole;
using RowReport = ::foundation::core::HandoffSlot<bench::Report, AskingBody, RowReportRole>;

struct AskingBody final {
    ::fixy::CpuIndex main_cpu;
    Place place;
    WorkRange range;
    std::uint64_t first;
    RowReport& row_report;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        bench::pin_calling_thread_to(main_cpu).expect("the pin of the measuring side");
        std::uint64_t message = first;
        bench::Report measured = bench::Run{bench::format_name("dialog {}, work 0 to {}, {}", name_of(Form::Session),
                                                               range.raw() - 1, words_of(place))}
                                     .core(main_cpu)
                                     .batch(1)
                                     .samples(kSamples)
                                     .warmup(kWarmup)
                                     .max_wall_ms(kMostMs)
                                     .measure([&head, &message, &ctx, range = range] {
                                         auto [answer, next] =
                                             std::move(head).template select<0>(ctx).send(ctx, message).recv(ctx);
                                         message = work_for(answer, range);
                                         head = std::move(next);
                                     });
        if (row_report.fill(RowReport::proof_type{}, std::move(measured)).is_some())
            ::fixy::fatal("the slot of a row holds a report before the row fills it");
        return std::move(head).template select<1>(ctx);
    }
};

struct AnsweringBody final {
    ::fixy::CpuIndex partner;
    WorkRange range;

    template <class Proto, class Pole, class Loop, class Policy, class Set, class View, class Ctx>
    [[nodiscard]] s::SessionHandle<s::End, Pole, Loop, Policy, Set>
    operator()(s::SessionHandle<Proto, Pole, Loop, Policy, Set> head, View const& /*view*/, Ctx const& ctx) noexcept {
        using Head = s::SessionHandle<Proto, Pole, Loop, Policy, Set>;
        using Ended = s::SessionHandle<s::End, Pole, Loop, Policy, Set>;
        using Round = ::fixy::OneOf<Head, Ended>;
        bench::pin_calling_thread_to(partner).expect("the pin of the partner");
        while (true) {
            Round round = std::move(head).branch(ctx, [&ctx, range = range](auto entered) noexcept -> Round {
                if constexpr (std::same_as<decltype(entered), Ended>) {
                    return Round{std::move(entered)};
                } else {
                    auto [question, answers] = std::move(entered).recv(ctx);
                    return Round{std::move(answers).send(ctx, work_for(question, range))};
                }
            });
            if (round.template is<Ended>()) return std::move(round).template expect<Ended>("the asker ended the row");
            head = std::move(round).template expect<Head>("the row goes on");
        }
    }
};

// One round of the session form.
[[nodiscard]] bench::Report run_session(bench::Spread const& spread, ::fixy::CpuIndex partner, Place place,
                                        WorkRange range, std::uint64_t first) {
    SidesCtx const ctx{eff::testing::bg()};
    RowReport row_report{};
    auto back = s::mint_forked_channel<DialogProto, AskingSide, AnsweringSide>(
        ctx, perm::mint_permission_root<DialogSides>(),
        AskingBody{
            .main_cpu = main_cpu_of(spread), .place = place, .range = range, .first = first, .row_report = row_report},
        AnsweringBody{.partner = partner, .range = range});
    ::foundation::linear::drop(std::move(back).expect("the mint starts the two sides of a row"));
    return row_report.take().expect("the asking side filled the slot before the join");
}

// The mean time of one load of a line that the other core wrote, in nanoseconds.  Each load
// waits for the one before it, and the lines come in an order that no prefetcher follows.
// Complexity: linear in the rounds and in the lines.
[[nodiscard]] double measure_line_load(::fixy::CpuIndex main_cpu, ::fixy::CpuIndex partner) {
    constexpr std::size_t kLines = 32;
    constexpr std::uint64_t kTurns = 2000;
    struct Lines final {
        ::fixy::FixedArray<PollLine, kLines> lines{};
        PollLine turn{};
    };
    ::fixy::Box<Lines> box = ::fixy::mint_box<Lines>(kAlloc);
    double load_ns = 0;
    box = ::fixy::with_mut(std::move(box), [main_cpu, partner, &load_ns](Lines& shared) noexcept {
        auto write = [&shared, partner]() noexcept {
            bench::pin_calling_thread_to(partner).expect("the pin of the partner");
            for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
                while (shared.turn.number.load_acquire() != 2 * turn)
                    CRUCIBLE_SPIN_PAUSE;
                for (::fixy::Index<kLines> const at : shared.lines.indices())
                    shared.lines.with_element(at, [turn](PollLine& line) noexcept { line.item.store_release(turn); });
                shared.turn.number.store_release(2 * turn + 1);
            }
        };
        auto read = [&shared, main_cpu, &load_ns]() noexcept {
            bench::pin_calling_thread_to(main_cpu).expect("the pin of the measuring side");
            std::uint64_t spent_ns = 0;
            for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
                while (shared.turn.number.load_acquire() != 2 * turn + 1)
                    CRUCIBLE_SPIN_PAUSE;
                std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                WorkChain chain = WorkChain::after(started_ns);
                std::size_t at = turn;
                for (std::size_t step = 0; step < kLines; ++step) {
                    at = at * 5 + 1;
                    PollLine const& line = shared.lines.at(chain.hold(::fixy::Index<kLines>::mask(at)));
                    chain = WorkChain::after(line.item.load_acquire());
                }
                bench::do_not_optimize(chain);
                spent_ns += bench::detail::read_monotonic_ns() - started_ns;
                shared.turn.number.store_release(2 * turn + 2);
            }
            load_ns = static_cast<double>(spent_ns) / static_cast<double>(kTurns * kLines);
        };
        ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, kTest,
                                             "the two threads move bare lines", ::fixy::thread::ThreadOptions{},
                                             std::move(read), std::move(write))
            .expect("the thread door starts the two sides of the trips");
    });
    return load_ns;
}

// The mean time of the work of one side, in nanoseconds.
[[nodiscard]] double measure_work(WorkRange range, std::uint64_t first) {
    constexpr std::uint64_t kMessages = 200000;
    std::uint64_t message = first;
    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
    for (std::uint64_t each = 0; each < kMessages; ++each)
        message = work_for(message, range);
    bench::do_not_optimize(message);
    return static_cast<double>(bench::detail::read_monotonic_ns() - started_ns) / static_cast<double>(kMessages);
}

// The rounds of one form: its mean, its p50, its p99, its maximum, and the sum of the parts
// of the messages that came by polls.
struct FormTimes final {
    ::fixy::FixedArray<double, kRounds> mean{};
    ::fixy::FixedArray<double, kRounds> p50{};
    ::fixy::FixedArray<double, kRounds> p99{};
    ::fixy::FixedArray<double, kRounds> most{};
    ::fixy::Option<double> polled = ::fixy::none;
};

void print_form(::fixy::TextView name, FormTimes const& times) noexcept {
    bench::WindowSpread const mean = bench::spread_of_windows(times.mean.view());
    bench::WindowSpread const middle = bench::spread_of_windows(times.p50.view());
    bench::WindowSpread const tail = bench::spread_of_windows(times.p99.view());
    bench::WindowSpread const most = bench::spread_of_windows(times.most.view());
    bench::print("    {}  mean {} ns  spread {} %  p50 {}  p99 {}  max {}", ::fixy::Padded<7>{name},
                 ::fixy::Fixed<1, 7>{mean.median}, ::fixy::Fixed<1, 5>{mean.spread * 100},
                 ::fixy::Fixed<0, 6>{middle.median}, ::fixy::Fixed<0, 6>{tail.median},
                 ::fixy::Fixed<0, 8>{most.median});
    for (double const polled : times.polled)
        bench::print("  by polls {} %", ::fixy::Fixed<1, 5>{polled * 100 / static_cast<double>(kRounds)});
    bench::print("\n");
}

using Reports = ::fixy::FixedList<bench::Report, 2 * kRanges.size() * kForms * kRounds>;

template <Form Kind>
void run_round(bench::Spread const& spread, ::fixy::CpuIndex partner, Place place, WorkRange range,
               ::fixy::Index<kRounds> round, FormTimes& times, Reports& reports) {
    std::uint64_t const first = mix((std::uint64_t{range.raw()} << 32) + round.raw() * kForms
                                    + static_cast<std::uint64_t>(Kind) + (place == Place::OneGroup ? 1 : 1000));
    bench::Report report{};
    if constexpr (Kind == Form::Session) {
        report = run_session(spread, partner, place, range, first);
    } else {
        FormRound measured = run_form<Kind>(spread, partner, place, range, first);
        report = std::move(measured.report);
        for (double const polled : measured.polled)
            times.polled = ::fixy::some(polled + std::move(times.polled).value_or(0.0));
    }
    times.mean.set(round, report.pct.mean);
    times.p50.set(round, report.pct.p50);
    times.p99.set(round, report.pct.p99);
    times.most.set(round, report.pct.max);
    bench::add_report(reports, std::move(report));
}

// ── The work that changes ────────────────────────────────────────────

constexpr std::uint64_t kBeforeChange = 4000;

// Each side works for `before` multiplies in its first kBeforeChange messages, and for `after`
// in each message after them.
struct WorkChange final {
    ::fixy::TextView name;
    WorkSteps before;
    WorkSteps after;

    [[nodiscard]] WorkSteps at(std::uint64_t number) const noexcept { return number < kBeforeChange ? before : after; }
};

constexpr WorkSteps kSlowWork{std::uint64_t{2000}};
constexpr WorkChange kWorkEnds{::fixy::TextView{"ends"}, kSlowWork, ::foundation::core::kNoWork};
constexpr WorkChange kWorkStarts{::fixy::TextView{"starts"}, ::foundation::core::kNoWork, kSlowWork};

// The messages after the change at which each window ends.
constexpr ::fixy::FixedArray<std::uint64_t, 5> kWindowEnds{std::uint64_t{100}, std::uint64_t{300}, std::uint64_t{1000},
                                                           std::uint64_t{3000}, std::uint64_t{12000}};

// The mean time of a trip before the change, and in each window after it.
struct ChangeTimes final {
    double before_ns = 0;
    ::fixy::FixedArray<double, 5> after_ns{};
};

// One round of one form with a work that changes.
template <Form Kind>
[[nodiscard]] ChangeTimes run_change(bench::Spread const& spread, ::fixy::CpuIndex partner, WorkChange change,
                                     std::uint64_t first) {
    ::fixy::CpuIndex const main_cpu = main_cpu_of(spread);
    ::fixy::Box<Home<Kind>> box = ::fixy::mint_box<Home<Kind>>(kAlloc);
    ChangeTimes times{};
    box = ::fixy::with_mut(std::move(box), [main_cpu, partner, change, first, &times](Home<Kind>& home) noexcept {
        auto measure = [&home, main_cpu, change, first, &times]() noexcept {
            bench::pin_calling_thread_to(main_cpu).expect("the pin of the measuring side");
            Asker<Kind> asker{home, kRanges.at(::fixy::index<0>())};
            std::uint64_t message = first;
            std::uint64_t number = 0;
            auto const time_trips = [&asker, &message, &number, change](std::uint64_t trips) noexcept {
                std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                for (std::uint64_t each = 0; each < trips; ++each) {
                    asker.ask(message);
                    message = work_by(asker.hear(message), change.at(number++));
                }
                return static_cast<double>(bench::detail::read_monotonic_ns() - started_ns)
                     / static_cast<double>(trips);
            };
            static_cast<void>(time_trips(kBeforeChange / 2));
            times.before_ns = time_trips(kBeforeChange / 2);
            std::uint64_t from = 0;
            for (auto const window : kWindowEnds.indices()) {
                times.after_ns.set(window, time_trips(kWindowEnds.at(window) - from));
                from = kWindowEnds.at(window);
            }
            asker.ask(kLastMessage);
        };
        auto answer = [&home, partner, change]() noexcept {
            bench::pin_calling_thread_to(partner).expect("the pin of the partner");
            answer_all<Kind>(home, kRanges.at(::fixy::index<0>()),
                             [change](std::uint64_t question, std::uint64_t number) noexcept {
                                 return work_by(question, change.at(number));
                             });
        };
        ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{eff::testing::bg()}, kTest,
                                             "the bare wire is the state under test", ::fixy::thread::ThreadOptions{},
                                             std::move(measure), std::move(answer))
            .expect("the thread door starts the two sides of a row");
    });
    return times;
}

// The median over the rounds of the time that time_of gives for one round.
template <class TimeOf>
[[nodiscard]] double median_of(::fixy::FixedArray<ChangeTimes, kRounds> const& rounds, TimeOf const& time_of) {
    ::fixy::FixedArray<double, kRounds> times{};
    for (auto const round : rounds.indices())
        times.set(round, time_of(rounds.at(round)));
    return bench::spread_of_windows(times.view()).median;
}

// The median of the rounds of one form, before the change and in each window after it.
template <Form Kind>
void print_change(bench::Spread const& spread, ::fixy::CpuIndex partner, WorkChange change) {
    ::fixy::FixedArray<ChangeTimes, kRounds> rounds{};
    for (auto const round : rounds.indices())
        rounds.set(round, run_change<Kind>(spread, partner, change, mix(round.raw() + 7)));
    bench::print("    {}  before {} ns, then up to the message", ::fixy::Padded<6>{name_of(Kind)},
                 ::fixy::Fixed<0, 5>{median_of(rounds, [](ChangeTimes const& times) { return times.before_ns; })});
    for (auto const window : kWindowEnds.indices())
        bench::print("  {}: {}", kWindowEnds.at(window),
                     ::fixy::Fixed<0, 5>{
                         median_of(rounds, [window](ChangeTimes const& times) { return times.after_ns.at(window); })});
    bench::print("\n");
}

void run_row_of_a_change(bench::Spread const& spread, ::fixy::CpuIndex partner, WorkChange change) {
    bench::print("  work of {} multiplies on each side that {} at once\n", kSlowWork.raw(), change.name);
    print_change<Form::Poll>(spread, partner, change);
    print_change<Form::Looks>(spread, partner, change);
}

void run_place(bench::Spread const& spread, Place place, Reports& reports) {
    CRUCIBLE_LET_ELSE(partner, partner_cpu_of(spread, place));
    double const load_ns = measure_line_load(main_cpu_of(spread), partner);
    bench::print("\n=== dialog, {}: cpu{} and cpu{}, one load of a line {} ns ===\n", words_of(place),
                 bench::printed_cpu(::fixy::some(main_cpu_of(spread))), bench::printed_cpu(::fixy::some(partner)),
                 ::fixy::Fixed<1>{load_ns});
    for (WorkRange const range : kRanges) {
        FormTimes poll{};
        FormTimes looks{};
        FormTimes knows{};
        FormTimes session{};
        for (::fixy::Index<kRounds> const round : ::fixy::IndexRange<kRounds>{}) {
            run_round<Form::Poll>(spread, partner, place, range, round, poll, reports);
            run_round<Form::Looks>(spread, partner, place, range, round, looks, reports);
            run_round<Form::Knows>(spread, partner, place, range, round, knows, reports);
            run_round<Form::Session>(spread, partner, place, range, round, session, reports);
        }
        double const estimate_ns = 2 * (load_ns + measure_work(range, mix(range.raw())));
        bench::print("  work 0 to {}: estimate of two loads and the work {} ns\n", range.raw() - 1,
                     ::fixy::Fixed<1>{estimate_ns});
        print_form(name_of(Form::Poll), poll);
        print_form(name_of(Form::Looks), looks);
        print_form(name_of(Form::Knows), knows);
        print_form(name_of(Form::Session), session);
    }
    run_row_of_a_change(spread, partner, kWorkEnds);
    run_row_of_a_change(spread, partner, kWorkStarts);
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    // The list holds 280 reports, too many for the frame of a thread.
    ::fixy::Box<Reports> kept = ::fixy::mint_box<Reports>(kAlloc);
    Reports& reports = *kept;
    run_place(spread, Place::OneGroup, reports);
    run_place(spread, Place::TwoGroups, reports);
    bench::emit_reports_json(reports.view(), json);
    return 0;
}
