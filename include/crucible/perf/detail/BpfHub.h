#pragma once

// The load sequence and the mapped-map plumbing that the BPF facades of
// the perf layer share.  A facade names its object, its maps and its
// minimum attach count in one spec, and the code here does the rest, so a
// fix to the sequence reaches every facade at once.

#include <crucible/perf/SchedSwitch.h>  // TimelineHeader, TIMELINE_CAPACITY
#include <crucible/perf/detail/BpfLoader.h>

#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/Refined.h>
#include <fixy/os/Mmap.h>
#include <foundation/Lifetime.h>
#include <foundation/Pinned.h>
#include <foundation/Quarantine.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace crucible::perf::detail {

// One line on stderr about a facade that did not come up, unless the reports
// of the load are none.  what names the step or the map, and why says what
// went wrong and what to do.  A nonzero error is the error number of the
// kernel.
inline void report_unavailable(LoadReports reports, ::fixy::TextView facade, ::fixy::TextView what,
                               ::fixy::TextView why, int error = 0) noexcept {
    if (!reports_failures(reports)) return;
    if (error != 0) {
        ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} unavailable: {} {} (error {})\n", facade, what, why,
                       error);
    } else {
        ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} unavailable: {} {}\n", facade, what, why);
    }
}

// The line of report_unavailable, and then the empty Option of a facade that
// did not come up, for the early value of CRUCIBLE_LET_ELSE.
[[nodiscard]] inline ::fixy::NoValue refuse_unavailable(LoadReports reports, ::fixy::TextView facade,
                                                        ::fixy::TextView what, ::fixy::TextView why) noexcept {
    report_unavailable(reports, facade, what, why);
    return ::fixy::none;
}

// What a facade tells the loader about its BPF object.
struct LoadSpec {
    // The name in every report line, such as "sched_switch".
    ForeignName facade{};
    // The libbpf object name, such as "crucible_sched_switch".
    ForeignName object_name{};
    ForeignBytes bytecode{};
    // The advice printed when bpf_object__load fails.
    ::fixy::TextView load_advice = "(apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; verifier rejected, missing "
                                   "CAP_BPF, or kernel too old)";
    // A facade with fewer attached programs than this is unavailable.
    std::size_t min_attached = 1;
    // The advice printed when fewer than min_attached programs attach.
    ::fixy::TextView attach_advice{};
    // The lines that the load reports, from the options of the load.
    LoadReports reports = LoadReports::failures;
};

// A BPF object opened from embedded bytecode and loaded, with the links of
// the programs that attached.  It owns the object and the links, and its
// destructor detaches the links and closes the object.  Each program
// settles once, as one kept link or as one failure, and settle() refuses
// an outcome past MaxLinks.  attached() and attach_failures() therefore
// stay within the bound that they publish.  MaxLinks is an int because
// the facades publish the bound as bounded_above of an int literal.  libbpf
// gives the object and each link as a raw pointer of C, so the class stands
// in an opt-out region of the class ABI.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[libbpf-objects-maps]: libbpf gives its objects, maps, programs, links and names as raw pointers of C")
template <int MaxLinks>
class BpfObject : ::foundation::NonMovable<BpfObject<MaxLinks>> {
    static_assert(MaxLinks > 0, "A BPF facade needs at least one link slot.");

public:
    BpfObject() noexcept = default;

    ~BpfObject() {
        for (HeldLink const& held : links_) {
            bpf_link__destroy(held.link);
        }
        if (obj_ != nullptr) bpf_object__close(obj_);
    }

    // Loads the object and attaches every program to the target that its
    // section names.  False means that the facade is unavailable, and the
    // reason is already reported.  What a failed load opened is released
    // by the destructor.  The load with roots probes the tracepoints, as
    // the open_and_load with roots does.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool load(Ctx const& ctx, const LoadSpec& spec) noexcept {
        return open_and_load(ctx, spec) && attach_all_(spec);
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool load(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, const LoadSpec& spec) noexcept {
        return open_and_load(ctx, roots, spec) && attach_all_(spec);
    }

    // Opens the bytecode, writes this process's tgid into target_tgid,
    // loads, and adds the calling thread to our_tids.  A facade whose
    // programs need an attach target that the section cannot name, such as
    // a perf event fd, calls this and then settles each program itself.
    // The form with no roots probes no tracepoint, for a tp_btf object,
    // whose BTF lookup at load time is the check.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool open_and_load(Ctx const& ctx, const LoadSpec& spec) noexcept {
        return open_(ctx, spec) && load_opened_(ctx, spec);
    }

    // The open and the load as above.  One missing tracepoint fails the load
    // of the whole object, so before the load this form turns off each
    // program whose tracepoint the kernel lacks.  The probe reads beneath
    // the sys root of roots.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool open_and_load(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                     const LoadSpec& spec) noexcept {
        if (!open_(ctx, spec)) return false;
        disable_unavailable_programs(ctx, roots, obj_);
        return load_opened_(ctx, spec);
    }

    // Records the outcome of one attach.  A clean link is kept.  Null, or a
    // pointer that encodes a negative errno, counts as one failure and is
    // not destroyed, because destroying the encoded form dereferences the
    // integer.  True means that the link is kept.  The object counts at most
    // MaxLinks outcomes, so a caller that settles once more gets false: the
    // door destroys a clean link and counts no failure, and attached() and
    // attach_failures() stay within their bound.  The links of the counted
    // outcomes are fewer than MaxLinks, so the list has room for a clean one.
    bool settle(bpf_link* link) noexcept {
        bool const is_clean = link != nullptr && libbpf_errno(link) == 0;
        bool const is_counted = links_.size() + attach_failures_.get() < static_cast<std::size_t>(MaxLinks);
        if (is_clean && is_counted && links_.append(HeldLink{.link = link}).is_ok()) return true;
        if (is_clean) bpf_link__destroy(link);
        if (is_counted) attach_failures_.bump();
        return false;
    }

    // A facade with fewer than min_attached kept links is unavailable, and
    // the reason is reported here.
    [[nodiscard]] bool require_attached(const LoadSpec& spec) const noexcept {
        if (links_.size() >= spec.min_attached) return true;
        report_unavailable(spec.reports, spec.facade.text, "attach:", spec.attach_advice);
        return false;
    }

    [[nodiscard]] bpf_map* find_map(const char* name) const noexcept {
        return bpf_object__find_map_by_name(obj_, name);
    }

    // The descriptor of the map of the name, or no value when the object
    // holds no map of that name.
    [[nodiscard]] ::fixy::Option<Fd> find_map_fd(const char* name) const noexcept {
        bpf_map* const map = find_map(name);
        if (map == nullptr) return ::fixy::none;
        return ::fixy::Option<Fd>::some(map_fd(map));
    }

    [[nodiscard]] bpf_program* find_program(const char* name) const noexcept {
        return bpf_object__find_program_by_name(obj_, name);
    }

    [[nodiscard]] ::fixy::MaxBounded<MaxLinks, std::size_t> attached() const noexcept {
        return ::fixy::mint_refined<::fixy::bounded_above<MaxLinks>>(links_.size());
    }

    [[nodiscard]] ::fixy::MaxBounded<MaxLinks, std::size_t> attach_failures() const noexcept {
        return ::fixy::mint_refined<::fixy::bounded_above<MaxLinks>>(attach_failures_.get());
    }

    // A facade calls this once its maps are in place, so a partial attach
    // is reported only for a facade that did come up.  The reports are the
    // reports of the spec of the load.
    void report_partial(LoadReports reports, ::fixy::TextView facade) const noexcept {
        if (!reports_failures(reports) || attach_failures_.get() == 0) return;
        ::fixy::report(::fixy::Sink::Err,
                       "[crucible::perf] {} partial: {} program(s) failed to attach "
                       "(a load with the reports each_step names them)\n",
                       facade, attach_failures_.get());
    }

private:
    // Settles the libbpf log once, opens the bytecode, and writes the tgid.
    // False means that the facade is unavailable, and the reason is already
    // reported.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool open_(Ctx const& ctx, const LoadSpec& spec) noexcept {
        install_libbpf_log_cb_once(ctx, spec.reports);

        bpf_object_open_opts opts{};
        opts.sz = sizeof(opts);
        opts.object_name = spec.object_name.abi;
        bpf_object* const opened = bpf_object__open_mem(spec.bytecode.abi, spec.bytecode.size, &opts);
        // libbpf returns null or a pointer that encodes an errno.  Closing
        // the second would dereference the encoded integer, so it is
        // dropped here and never stored.
        if (opened == nullptr || libbpf_get_error(opened) != 0) {
            report_unavailable(spec.reports, spec.facade.text, "bpf_object__open_mem",
                               "failed (corrupt embedded bytecode; rebuild)", libbpf_errno(opened));
            return false;
        }
        obj_ = opened;

        patch_target_tgid_(::fixy::process::current_process(ctx));
        return true;
    }

    // Loads the opened object and adds the calling thread to our_tids.
    // False means that the facade is unavailable, and the reason is already
    // reported.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsBpfLoad<Ctx>
    [[nodiscard]] bool load_opened_(Ctx const& ctx, const LoadSpec& spec) noexcept {
        if (const int err = bpf_object__load(obj_); err != 0) {
            report_unavailable(spec.reports, spec.facade.text, "bpf_object__load", spec.load_advice, -err);
            return false;
        }
        register_calling_thread_(::fixy::process::current_thread(ctx));
        return true;
    }

    // Every object declares target_tgid as the first variable of its
    // .rodata, so the tgid goes at offset 0.  Before the load, libbpf gives
    // the initial value of a global data map as its own memory, which a
    // write changes in place, as the generated skeletons of libbpf do.
    void patch_target_tgid_(::fixy::process::ProcessId process) noexcept {
        bpf_map* const rodata = find_rodata(obj_);
        if (rodata == nullptr) return;
        std::size_t size = 0;
        void* const current = bpf_map__initial_value(rodata, &size);
        if (current == nullptr || size < sizeof(uint32_t)) return;
        const uint32_t tgid = std::to_underlying(process);
        std::memcpy(current, &tgid, sizeof(tgid));
    }

    // A sched_switch program runs in the context of the task that switches
    // out, so it recognises one of our own threads switching in by its tid
    // in our_tids.  An object without that map needs nothing here.
    void register_calling_thread_(::fixy::process::ThreadId thread) noexcept {
        bpf_map* const our_tids = find_map("our_tids");
        if (our_tids == nullptr) return;
        const uint32_t tid = std::to_underlying(thread);
        const uint8_t present = 1;
        (void)bpf_map_update_elem(map_fd(our_tids).value(), &tid, &present, BPF_ANY);
    }

    // The programs are counted before any attach, so an object with more
    // programs than link slots is refused whole, and settle() never sees
    // an outcome past its bound.
    [[nodiscard]] bool attach_all_(const LoadSpec& spec) noexcept {
        std::size_t programs = 0;
        bpf_program* prog = nullptr;
        bpf_object__for_each_program(prog, obj_) {
            if (bpf_program__autoload(prog)) ++programs;
        }
        if (programs > static_cast<std::size_t>(MaxLinks)) {
            report_unavailable(spec.reports, spec.facade.text, "attach:",
                               "the object has more programs than the facade has link slots (raise its capacity)");
            return false;
        }
        bpf_object__for_each_program(prog, obj_) {
            if (!bpf_program__autoload(prog)) continue;
            bpf_link* const link = bpf_program__attach(prog);
            // The error number is read before settle(), which calls libbpf
            // again and can change errno.
            const int error = libbpf_errno(link);
            if (settle(link) || !reports_each_step(spec.reports)) continue;
            ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} attach failed for {} (error {})\n", spec.facade.text,
                           foreign_name(bpf_program__section_name(prog)), error);
        }
        return require_attached(spec);
    }

    // A link that the object keeps.  The list of the base holds a class of
    // the perf layer, and not the pointer type of libbpf itself.
    struct HeldLink {
        bpf_link* link = nullptr;
    };

    bpf_object* obj_ = nullptr;
    ::fixy::FixedList<HeldLink, static_cast<std::size_t>(MaxLinks)> links_{};
    ::fixy::Monotonic<std::size_t> attach_failures_ = ::fixy::mint_monotonic<std::size_t>(0);
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The region tag of one mapped BPF map.  It carries the tag of the
// facade, so the mapping of one facade does not pass for the mapping of
// another.  Its permission row is empty, because the mapping context, and
// not the permission, carries the effects of the map call.
template <class Tag>
struct bpf_map_region final {
    using permission_row = ::foundation::effects::Row<>;
};

template <class Tag>
using ReadOnlyMapping =
    ::fixy::OwnedMmap<bpf_map_region<Tag>, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared>;

// A facade loads under a context that may map a BPF map read-only and
// shared: one that owns IO and Block.
template <class Ctx>
concept CtxFitsMapArray =
    ::fixy::mmap::CtxFitsRegionMint<Ctx, ::fixy::mmap::prot::ReadOnly, ::fixy::mmap::share::Shared>;

// Maps the BPF_F_MMAPABLE array map `map_name` read-only and shared,
// rounded up to whole pages.  Tag keeps one facade's mapping from passing
// for another facade's.  An empty result means that the facade is
// unavailable, and the reason is already reported by the reports of the
// spec of the load.
template <class Tag, int MaxLinks, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx>
[[nodiscard]] ::fixy::Option<ReadOnlyMapping<Tag>> map_array(Ctx const& ctx, const BpfObject<MaxLinks>& object,
                                                             LoadReports reports, ::fixy::TextView facade,
                                                             ForeignName map_name, std::size_t bytes) noexcept {
    CRUCIBLE_LET_ELSE(map_descriptor, object.find_map_fd(map_name.abi),
                      refuse_unavailable(reports, facade, map_name.text,
                                         "map not found in object (bytecode and header out of sync; rebuild)"));
    // The rounding below needs a positive power of two.  The auxiliary
    // vector gives no entry, or the value zero, inside some sandboxes.
    std::size_t const page =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size).value_or(std::uint64_t{0});
    if (!::fixy::has_single_bit(page)) {
        report_unavailable(reports, facade, "page size",
                           "the auxiliary vector gave no usable page size (hardened sandbox?)");
        return ::fixy::none;
    }
    CRUCIBLE_LET_ELSE(length, ::fixy::align_up(bytes, page),
                      refuse_unavailable(reports, facade, map_name.text,
                                         "the bytes of the map, rounded up to whole pages, do not fit in size_t"));
    // The mapping is on the erased identity of its tag, because a facade
    // names the type of its mapping member before the root exists.  So the
    // root is the singleton root of the tag, claimed for the call of the map.
    // The map door only reads it, and the body gives it back right after the
    // map, so two loads of one facade at one time end the process.  Nothing
    // discards the pages of the mapping, and it has no pool, so no door asks
    // for the root later.
    using Owner = ::foundation::permissions::ErasedPermission<bpf_map_region<Tag>>;
    auto const map_with = [&ctx, &map_descriptor, length](Owner&& owner) noexcept {
        // The map door refuses a negative descriptor with ebadf.
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[libbpf-opened-descriptor]: libbpf opened the descriptor of the BPF map, and the map door maps it")
        ::fixy::Result<ReadOnlyMapping<Tag>, ::foundation::os::Errno> map = ReadOnlyMapping<Tag>::map_foreign_region(
            ctx, owner, ::fixy::mmap::ForeignDescriptor{map_descriptor.value()}, ::fixy::ByteCount{length},
            ::fixy::fs::FileOffset{0});
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        return ::foundation::core::Record{std::move(map), std::move(owner)};
    };
    ::fixy::Result<ReadOnlyMapping<Tag>, ::foundation::os::Errno> mapped =
        ::foundation::permissions::with_singleton_root<bpf_map_region<Tag>>(map_with);
    for (::foundation::os::Errno const error : mapped.err()) {
        report_unavailable(reports, facade, map_name.text,
                           "mmap failed (apply CAP_BPF; BPF_F_MMAPABLE needs CAP_BPF or kernel 5.5 or later)",
                           ::foundation::os::error_number(error));
        return ::fixy::none;
    }
    return std::move(mapped).ok();
}

// What a ring facade tells the loader beyond its object: the ring map and
// the one-element counter map beside it.
struct RingSpec {
    LoadSpec load{};
    ForeignName timeline_map{};
    ForeignName counter_map{};
    // What a caller sees when the counter map is missing, such as
    // "preemptions() returns 0".
    ::fixy::TextView counter_fallback{};
};

// The layout of a mapped ring that a BPF program writes: a Header with a
// write_idx, then Capacity records of type Event.
template <class Header, class Event, std::uint32_t Capacity>
struct RingLayout {
    static_assert(sizeof(Header) % alignof(Event) == 0, "The first event must start aligned after the header.");

    static constexpr std::size_t bytes = sizeof(Header) + std::size_t{Capacity} * sizeof(Event);

    // The mapping starts with the header, and the events follow it, so
    // the view covers only the events.  view_at of the mapping checks the
    // bounds and the alignment, and it starts the lifetime of the events
    // over their bytes.  The mapping is shared, so the view is a SharedView
    // of fixy/os/OwnedMmap.h, and each read of an event is atomic.  The word
    // commit of an event holds the ticket of its write (the ring ticket of
    // fixy/os/OwnedMmap.h), so a copy through read_ticket is the record of one
    // ticket and mixes no two writes.
    template <class Tag>
    [[nodiscard]] static ::fixy::mmap::SharedView<const Event>
    events(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return mapping.match(
            [](ReadOnlyMapping<Tag> const& mapped) noexcept {
                for (::fixy::mmap::SharedView<const Event, Capacity> const ring :
                     mapped.template view_at<const Event, Capacity>(sizeof(Header))) {
                    return ::fixy::mmap::SharedView<const Event>{ring};
                }
                return ::fixy::mmap::SharedView<const Event>{};
            },
            []() noexcept { return ::fixy::mmap::SharedView<const Event>{}; });
    }

    // The write index of the header, with an acquire load.  The BPF program
    // claims a ticket with a barriered add to write_idx, and the record of a
    // ticket becomes whole after the claim, so a reader gets it through
    // read_ticket or not at all.
    template <class Tag>
    [[nodiscard]] static uint64_t write_index(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return header_word_<&Header::write_idx>(mapping);
    }

    // The count of the claims whose write dropped, with an acquire load.
    template <class Tag>
    [[nodiscard]] static uint64_t dropped(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return header_word_<&Header::dropped>(mapping);
    }

private:
    // The word Word of the header, or zero for no mapping.
    template <auto Word, class Tag>
    [[nodiscard]] static uint64_t header_word_(const ::fixy::Option<ReadOnlyMapping<Tag>>& mapping) noexcept {
        return mapping.match(
            [](ReadOnlyMapping<Tag> const& mapped) noexcept -> uint64_t {
                for (::fixy::mmap::SharedView<const Header, 1> const headers :
                     mapped.template view_at<const Header, 1>(0)) {
                    return headers.template load_acquire<Word>(::fixy::index<0>());
                }
                return 0;
            },
            []() noexcept -> uint64_t { return 0; });
    }
};

// The state of a facade that reads a ring of Event records with a
// TimelineHeader in front, and one counter.  Tag keeps the ring mapping
// of one facade from passing for another's.
template <class Tag, class Event>
struct RingState : ::foundation::NonMovable<RingState<Tag, Event>> {
    using tag_type = Tag;
    using event_type = Event;
    using layout = RingLayout<TimelineHeader, Event, TIMELINE_CAPACITY>;
    static constexpr int kMaxLinks = 8;

    BpfObject<kMaxLinks> object{};
    ::fixy::Option<ReadOnlyMapping<Tag>> timeline{};
    // The counter map is not mmap-able, so every read costs one bpf
    // syscall through this fd.  A missing map leaves it at -1.
    Fd counter = ::fixy::mint_tagged<source::BpfMap>(-1);

    [[nodiscard]] ::fixy::mmap::SharedView<const Event> events() const noexcept { return layout::events(timeline); }

    [[nodiscard]] uint64_t write_index() const noexcept { return layout::write_index(timeline); }

    [[nodiscard]] uint64_t dropped() const noexcept { return layout::dropped(timeline); }

    [[nodiscard]] uint64_t count() const noexcept {
        if (counter.value() < 0) return 0;
        return read_first_counter(counter).value_or(uint64_t{0});
    }
};

// The state that a facade holds on the heap.  A moved-from facade holds
// none, and each read of it gives zero or an empty view.
template <class State>
using HeldState = ::fixy::Option<::fixy::Box<State>>;

// The door to the private state of a facade.  Each facade names this door
// as its one friend, so each load of a facade builds the facade here.
struct FacadeDoor {
    template <class Facade>
    using State = typename Facade::State;

    // Builds the state of a facade with the allocation capability of ctx,
    // and gives the facade when fill(state) is true.  An empty result means
    // that the facade is unavailable, and fill already reported the reason.
    template <class Facade, ::foundation::effects::IsCtx Ctx, class Fill>
    [[nodiscard]] static ::fixy::Option<Facade> load(Ctx const& ctx, Fill fill) noexcept {
        auto [is_filled, state] = ::fixy::with_mut(::fixy::mint_box<State<Facade>>(ctx.cap().alloc),
                                                   [&fill](State<Facade>& held) noexcept { return fill(held); });
        if (!is_filled) return ::fixy::none;
        return ::fixy::Option<Facade>::some(Facade{std::move(state)});
    }
};

// read(state) of the state that a facade holds, in the read frame of its
// Box, or fallback for a moved-from facade.  read gives a value that holds no
// borrow of the state.
template <class State, class Value, class Read>
[[nodiscard]] Value read_held(HeldState<State> const& held, Value fallback, Read read) noexcept {
    return held.match(
        [&read](::fixy::Box<State> const& state) noexcept -> Value {
            return ::foundation::core::with_view(state, read);
        },
        [&fallback] noexcept -> Value { return fallback; });
}

// read(state) of the state that a facade holds, or fallback for a
// moved-from facade, where read gives a view of the state.  The facade gives
// its key, so the owner door of its Box (borrow_owned of
// foundation/core/Ref.h) reads the state, and the view stays a borrow of the
// facade.  The view door of the facade is bound to the facade.
template <class Owner, class State, class Value, class Read>
[[nodiscard]] Value view_held(::foundation::core::box_owner_key<Owner> const& key, HeldState<State> const& held,
                              Value fallback, Read read) noexcept {
    return held.match(
        [&key, &read](::fixy::Box<State> const& state) noexcept -> Value { return read(borrow_owned(key, state)); },
        [&fallback] noexcept -> Value { return fallback; });
}

// Maps the timeline and finds the counter of a ring facade whose object
// loaded.  False means that the facade is unavailable, and the reason is
// already reported.
template <class State, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx>
[[nodiscard]] bool map_ring_(Ctx const& ctx, State& state, const RingSpec& spec) noexcept {
    state.timeline = map_array<typename State::tag_type>(ctx, state.object, spec.load.reports, spec.load.facade.text,
                                                         spec.timeline_map, State::layout::bytes);
    if (state.timeline.is_none()) return false;
    const ::fixy::Option<Fd> counter = state.object.find_map_fd(spec.counter_map.abi);
    for (const Fd counter_fd : counter) {
        state.counter = counter_fd;
    }
    if (counter.is_none() && reports_each_step(spec.load.reports)) {
        ::fixy::report(::fixy::Sink::Err, "[crucible::perf] {} {} map missing: {}\n", spec.load.facade.text,
                       spec.counter_map.text, spec.counter_fallback);
    }
    state.object.report_partial(spec.load.reports, spec.load.facade.text);
    return true;
}

// Loads a ring facade.  An empty result means that the facade is
// unavailable, and the reason is already reported.  The form with no roots
// probes no tracepoint, for a tp_btf object.  The form with roots turns off
// each program whose tracepoint the kernel lacks, with a probe beneath the
// sys root of roots.
template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsBpfLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load<Facade>(ctx, [&ctx, &spec](State& state) noexcept {
        return state.object.load(ctx, spec.load) && map_ring_(ctx, state, spec);
    });
}

template <class Facade, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsMapArray<Ctx> && CtxFitsBpfLoad<Ctx>
[[nodiscard]] ::fixy::Option<Facade> load_ring(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                               const RingSpec& spec) noexcept {
    using State = FacadeDoor::State<Facade>;
    return FacadeDoor::load<Facade>(ctx, [&ctx, &roots, &spec](State& state) noexcept {
        return state.object.load(ctx, roots, spec.load) && map_ring_(ctx, state, spec);
    });
}

// The four reads of a ring facade.
template <class State>
[[nodiscard]] uint64_t ring_count(HeldState<State> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.count(); });
}

template <class State>
[[nodiscard]] uint64_t ring_write_index(HeldState<State> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.write_index(); });
}

template <class State>
[[nodiscard]] uint64_t ring_dropped(HeldState<State> const& held) noexcept {
    return read_held(held, uint64_t{0}, [](State const& state) noexcept { return state.dropped(); });
}

// The view of the events of the ring, with the key of the facade.
template <class Owner, class State>
[[nodiscard]] ::fixy::mmap::SharedView<const typename State::event_type>
ring_events(::foundation::core::box_owner_key<Owner> const& key, HeldState<State> const& held) noexcept {
    return view_held(key, held, ::fixy::mmap::SharedView<const typename State::event_type>{},
                     [](State const& state) noexcept { return state.events(); });
}

// A moved-from facade reports zero for both attach counts.
template <class State>
[[nodiscard]] ::fixy::MaxBounded<State::kMaxLinks, std::size_t>
attached_programs(HeldState<State> const& held) noexcept {
    return read_held(held, ::fixy::mint_refined<::fixy::bounded_above<State::kMaxLinks>>(std::size_t{0}),
                     [](State const& state) noexcept { return state.object.attached(); });
}

template <class State>
[[nodiscard]] ::fixy::MaxBounded<State::kMaxLinks, std::size_t> attach_failures(HeldState<State> const& held) noexcept {
    return read_held(held, ::fixy::mint_refined<::fixy::bounded_above<State::kMaxLinks>>(std::size_t{0}),
                     [](State const& state) noexcept { return state.object.attach_failures(); });
}

}  // namespace crucible::perf::detail
