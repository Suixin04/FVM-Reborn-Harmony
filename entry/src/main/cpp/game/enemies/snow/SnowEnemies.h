#pragma once

namespace fvm {

// Explicit linker anchor ensuring all Chapter 9 Snow Mountain enemies, 3 BOSSes
// and their sub-entities are registered in BehaviorRegistry. Idempotent
// overwrite on every call (no early-return guard).
void RegisterSnowEnemies();

} // namespace fvm
