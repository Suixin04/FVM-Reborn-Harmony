#pragma once

namespace fvm {

// Explicit linker anchor ensuring all 31 Phase 4 Slice-B cards (Floating Island,
// Undersea Vortex, Volcanic Ruins, Explore Camp, Desert Trip & Festival Specials)
// and their p4b_bullet_* projectiles are registered in BehaviorRegistry even when
// linked from a static library with --gc-sections.
void RegisterPhase4CardsB();

} // namespace fvm
