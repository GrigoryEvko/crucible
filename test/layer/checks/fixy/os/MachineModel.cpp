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

// Each level has a slot.
static_assert(static_cast<std::size_t>(TopologyLevel::node) + 1 == topology_level_count);

}  // namespace fixy::topology
