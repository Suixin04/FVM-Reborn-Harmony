#pragma once

#include "game/core/EntityBase.h"

namespace fvm {

// Sea salt shield table (implemented in game/core/EntityBase.cpp).
void GrantSeaSaltShield(EntityId cardEntityId, int durationFrames);
int GetSeaSaltShieldRemaining(EntityId cardEntityId);
void ClearAllSeaSaltShields();

// Explicit linker anchor ensuring Chapter 9 snow cards & bullets are registered
// in BehaviorRegistry. Idempotent overwrite on every call (no early-return guard).
void RegisterSnowCardsAndBullets();

} // namespace fvm
