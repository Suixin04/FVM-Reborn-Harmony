#pragma once

namespace fvm {

// Explicit linker anchor ensuring all 58 regular/elite enemies and 18 BOSSes
// in Phase 4 Slice A (Delicious, Tower Cake, Volcanic Island, and Mouse Train)
// are registered in BehaviorRegistry.
void RegisterPhase4EnemiesA();

} // namespace fvm
