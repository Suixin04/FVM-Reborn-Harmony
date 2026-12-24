#pragma once

namespace fvm {

// Explicit linker anchor ensuring all Delicious Island cards & bullets are registered
// in BehaviorRegistry even when linked from a static library with --gc-sections.
void RegisterDeliciousCardsAndBullets();

} // namespace fvm
