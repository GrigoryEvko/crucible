// The seats of the spread of a pool, and the walk of a call over them.

#include <fixy/concurrent/SpreadOrder.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace {

using ::fixy::topology::CpuIndex;
using ::fixy::topology::HostTrust;
using ::fixy::topology::LevelTrust;
using ::fixy::topology::Topology;
using ::fixy::topology::TopologyLevel;

// What a unit of the spread is.
enum class UnitKind : std::uint8_t {
    none,
    die,
    l3_group,
};

// The kind of the units of the CPUs (the units).  Complexity: linear in the CPUs.
[[nodiscard]] UnitKind unit_kind_of(Topology const& topology, HostTrust const& trust,
                                    View<CpuIndex const> cpus) noexcept {
    bool has_dies = true;
    bool has_groups = true;
    for (CpuIndex const cpu : cpus) {
        LevelTrust const level = trust.trust_of_core(topology, cpu);
        has_dies = has_dies && level.is_trusted(TopologyLevel::die) && topology.die_of(cpu).is_some();
        has_groups = has_groups && level.is_trusted(TopologyLevel::l3_group);
    }
    if (has_dies) return UnitKind::die;
    return has_groups ? UnitKind::l3_group : UnitKind::none;
}

// The number of a worker, a place or a round, which a seat holds in 16 bits.
[[nodiscard]] std::uint16_t half_of(std::size_t number) noexcept {
    return narrow<std::uint16_t>(number).expect("a plan has at most 1023 workers");
}

// A number for each worker, zero at the start.
[[nodiscard]] HeapArray<std::uint16_t> make_numbers(::foundation::effects::cap::Alloc alloc,
                                                    std::size_t count) noexcept {
    return mint_heap_array(
        alloc, HeapCount<std::uint16_t>::expect_fits(count, "one number for each worker of a plan fits a layout"),
        std::uint16_t{0});
}

[[nodiscard]] std::uint16_t number_at(HeapArray<std::uint16_t> const& numbers, std::size_t worker) noexcept {
    return *numbers.view().get(worker).expect("a number for each worker of the plan");
}

}  // namespace

HeapArray<SpreadSeat> build_spread_seats(::foundation::effects::cap::Alloc alloc, Topology const& topology,
                                         HostTrust const& trust, View<CpuIndex const> cpus,
                                         View<WorkerPlace const> places) noexcept {
    UnitKind const kind = unit_kind_of(topology, trust, cpus);
    std::size_t const count = kind == UnitKind::none ? 0 : places.size();
    HeapArray<SpreadSeat> seats = mint_heap_array(
        alloc, HeapCount<SpreadSeat>::expect_fits(count, "one seat for each worker of a plan fits a layout"),
        SpreadSeat{});
    auto const place_of = [places](std::size_t worker) noexcept {
        return *places.get(worker).expect("a place for each worker of the plan");
    };
    auto const is_same_unit = [&topology, &place_of, cpus, kind](std::size_t left, std::size_t right) noexcept {
        if (place_of(left).node != place_of(right).node) return false;
        if (kind == UnitKind::l3_group) return place_of(left).group == place_of(right).group;
        return topology.die_of(*cpus.get(left).expect("a CPU for each worker of the plan"))
            == topology.die_of(*cpus.get(right).expect("a CPU for each worker of the plan"));
    };

    // The position of each worker in its L3 group, and the first worker of its
    // unit, which names the unit.
    HeapArray<std::uint16_t> laps = make_numbers(alloc, count);
    HeapArray<std::uint16_t> units = make_numbers(alloc, count);
    std::size_t node_low = 0;
    for (std::size_t worker = 0; worker < count; ++worker) {
        if (place_of(worker).node != place_of(node_low).node) node_low = worker;
        bool const is_in_last_group = worker > 0 && place_of(worker - 1).group == place_of(worker).group;
        laps.set(worker, is_in_last_group ? half_of(std::size_t{number_at(laps, worker - 1)} + 1) : std::uint16_t{0});
        std::size_t first = node_low;
        while (!is_same_unit(first, worker))
            ++first;
        units.set(worker, half_of(first));
    }

    HeapArray<std::uint16_t> rounds = make_numbers(alloc, count);
    HeapArray<std::uint16_t> taken = make_numbers(alloc, count);
    std::size_t low = 0;
    while (low < count) {
        std::size_t end = low;
        while (end < count && place_of(end).node == place_of(low).node)
            ++end;
        // The rounds of the workers of each unit: the first worker of each L3
        // group in turn, then the second ones.
        std::size_t counted = low;
        for (std::size_t lap = 0; counted < end; ++lap) {
            for (std::size_t worker = low; worker < end; ++worker) {
                if (number_at(laps, worker) != lap) continue;
                std::uint16_t const unit = number_at(units, worker);
                std::uint16_t const round = number_at(taken, unit);
                rounds.set(worker, round);
                taken.set(unit, half_of(std::size_t{round} + 1));
                ++counted;
            }
        }
        // The places of the node, round after round.
        std::size_t place = low;
        for (std::size_t round = 0; place < end; ++round) {
            for (std::size_t worker = low; worker < end; ++worker) {
                if (number_at(rounds, worker) != round) continue;
                SpreadSeat at_place = *seats.view().get(place).expect("a seat for each place");
                at_place.member = half_of(worker);
                seats.set(place, at_place);
                SpreadSeat own = *seats.view().get(worker).expect("a seat for each worker");
                own.place = half_of(place);
                own.low = half_of(low);
                own.end = half_of(end);
                seats.set(worker, own);
                ++place;
            }
        }
        low = end;
    }
    return seats;
}

RosterWorker pick_spread_member(View<SpreadSeat const> seats, RosterWorker start, std::uint32_t step) noexcept {
    SpreadSeat const own = *seats.get(start.raw()).expect("the start is a worker of the spread");
    std::size_t const near = std::size_t{own.end} - own.low;
    std::size_t const ahead = std::size_t{step} + 1;
    std::size_t place = own.place;
    if (ahead < near) {
        place = own.low + (std::size_t{own.place} - own.low + ahead) % near;
    } else if (ahead < seats.size()) {
        place = (std::size_t{own.end} + ahead - near) % seats.size();
    }
    return RosterWorker{(*seats.get(place).expect("a place of the spread")).member};
}

}  // namespace fixy::concurrent
