// The compile-time checks of fixy/os/MachineModel.h.

#include <fixy/os/MachineModel.h>

namespace fixy::topology {

// A placement reads a declared, a measured and a stable level, and no
// unconfirmed or contradicted one.
static_assert(is_trusted(LevelConfidence::declared) && is_trusted(LevelConfidence::measured)
              && is_trusted(LevelConfidence::stable));
static_assert(!is_trusted(LevelConfidence::unconfirmed) && !is_trusted(LevelConfidence::contradicted));

// The unconfirmed declaration doubts only the SMT level.
static_assert(!LevelTrust::of_declaration(SmtDeclaration::unconfirmed).is_trusted(TopologyLevel::sibling));
static_assert(LevelTrust::of_declaration(SmtDeclaration::unconfirmed).is_trusted(TopologyLevel::l3_group));
static_assert(LevelTrust::of_declaration(SmtDeclaration::trusted).is_trusted(TopologyLevel::sibling));

// A host with no measure covers no CPU, and keeps the declaration.
static_assert(HostTrust::of_declaration(SmtDeclaration::trusted).measured().covered.is_empty());
static_assert(HostTrust::of_declaration(SmtDeclaration::unconfirmed).declared()
              == LevelTrust::of_declaration(SmtDeclaration::unconfirmed));

// Each level and each confidence has a slot and a name.
static_assert(static_cast<std::size_t>(TopologyLevel::node) + 1 == topology_level_count);
static_assert(static_cast<std::size_t>(LevelConfidence::contradicted) + 1 == level_confidence_count);
static_assert(level_name(TopologyLevel::l3_group) == TextView{"l3-group"});
static_assert(confidence_name(LevelConfidence::contradicted) == TextView{"contradicted"});

// A measure that holds makes a level measured, and stable after a hold.  A
// measure that fails makes it contradicted.  A measure that cannot tell
// keeps the level.
static_assert(observe_confidence(LevelConfidence::declared, LevelConfidence::measured) == LevelConfidence::measured);
static_assert(observe_confidence(LevelConfidence::unconfirmed, LevelConfidence::measured) == LevelConfidence::measured);
static_assert(observe_confidence(LevelConfidence::measured, LevelConfidence::measured) == LevelConfidence::stable);
static_assert(observe_confidence(LevelConfidence::stable, LevelConfidence::measured) == LevelConfidence::stable);
static_assert(observe_confidence(LevelConfidence::contradicted, LevelConfidence::measured)
              == LevelConfidence::measured);
static_assert(observe_confidence(LevelConfidence::stable, LevelConfidence::contradicted)
              == LevelConfidence::contradicted);
static_assert(observe_confidence(LevelConfidence::unconfirmed, LevelConfidence::declared)
              == LevelConfidence::unconfirmed);
static_assert(observe_confidence(LevelConfidence::contradicted, LevelConfidence::declared)
              == LevelConfidence::contradicted);

}  // namespace fixy::topology
