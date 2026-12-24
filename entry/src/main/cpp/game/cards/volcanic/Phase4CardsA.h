#pragma once

namespace fvm {

// Explicit linker anchor ensuring all 32 Phase 4 Slice-A cards and their custom
// projectiles (p4a_bullet_*) are registered in BehaviorRegistry even when linked
// from a static library with --gc-sections.
void RegisterPhase4CardsA();

} // namespace fvm
