#pragma once

namespace fvm {

// Explicit linker anchor ensuring all 56 Phase 4B regular/elite enemies and 19 BOSSes
// (Floating Island, Undersea Vortex, Volcanic Ruins, Explore Camp, and Desert Trip)
// are registered in BehaviorRegistry.
void RegisterPhase4EnemiesB();

} // namespace fvm
