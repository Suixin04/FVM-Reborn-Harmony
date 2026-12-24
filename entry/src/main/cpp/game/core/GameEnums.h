#pragma once

#include <cstdint>

namespace fvm {

// Mirrors FVM-Reborn scripts/Enum_Init/Enum_Init.gml
enum class CardState : uint8_t {
    Idle = 0,
    Attack,
    Grow,
    Ready,
    Sleep,
    Awake,
    Relax,
};

enum class AttackType : uint8_t {
    Producer = 0,
    Shooter,
    Defense,
    Bomb,
    Support,
};

enum class EnemyState : uint8_t {
    Idle = 0,
    Attack,
    Normal,
    Dead,
    Acting,
    Appear,
    Dig,
};

enum class BossState : uint8_t {
    Appear = 0,
    Idle,
    Skill1,
    Skill2,
    Skill3,
    Skill4,
    Move,
    Launch,
    Drop,
    Disappear,
    Stun,
    Death,
};

enum class TerrainType : uint8_t {
    Normal = 0,
    Water,
    Void,       // Floating island abyss
    Lava,       // Volcanic lava
    Ice,        // Frozen / slippery
    DesertSand, // Sandstorm / quicksand
    CampGround,
    Blocked,
};

enum class CardLayer : uint8_t {
    Base = 0,       // e.g. wooden plate / water carrier / brazier base
    Main = 1,       // Standard defense/attack food card
    Overlay = 2,    // Protective shell / pumpkin / shield overlay
    Floating = 3,   // Aerial / special overlay
};

enum class DamageType : uint8_t {
    Normal = 0,     // Straight bullet (blocked by shields like landlady_mouse)
    Lobbed,         // Catapult / lobber (bypasses front shield, hits divers)
    Pierce,         // Penetrating / laser / spray (bypasses front shield)
    Fire,           // Burns/thaws ice
    Ice,            // Applies chill/slowdown
    Ash,            // Instant explosive (respects ash_proof)
    TrueDamage,     // Ignores shields/armor
};

enum class TargetFeature : uint8_t {
    Land = 0,
    Water,
    Air,
    Underground,
    Underwater,
};

enum class LevelTimeFeature : uint8_t {
    Daytime = 0,
    Night,
    Fog,
    Sandstorm,
};

enum class RoomId : uint8_t {
    Init = 0,
    Menu,
    Map,
    Ready,
    Battle,
    TowerCake,
    Laboratory,
};

enum class BattleOutcome : uint8_t {
    InProgress = 0,
    Victory,
    Defeat,
};

} // namespace fvm
