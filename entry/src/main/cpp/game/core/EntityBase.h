#pragma once

#include "engine/RenderBackend.h"
#include "game/core/GameDataTypes.h"
#include "game/core/GameEnums.h"

#include <cstdint>
#include <string>
#include <unordered_set>

namespace fvm {

class BattleWorld;

using EntityId = uint32_t;
inline constexpr EntityId kInvalidEntityId = 0;

// Mirrors obj_card_parent (Phase 2 frozen ABI for Swarm Card Workers)
class CardBase {
public:
    virtual ~CardBase() = default;

    EntityId id = kInvalidEntityId;
    std::string cardId;
    std::string name;
    int shape = 0;
    int star = 0;
    int skill = 0;

    float x = 0.0f;
    float y = 0.0f;
    int gridCol = -1;
    int gridRow = -1;
    CardLayer layer = CardLayer::Main;
    float depth = 0.0f;

    float hp = 100.0f;
    float maxHp = 100.0f;
    float atk = 0.0f;
    float range = 0.0f;
    int cost = 50;
    int cooldown = 420;
    int cycle = 90;
    int originCycle = 90;
    AttackType attackType = AttackType::Shooter;

    CardState state = CardState::Idle;
    int timer = 0;
    int attackTimer = 0;
    bool invincible = false;
    bool canShovelRemove = true;
    bool alive = true;

    // Status ailments & visual flash
    int iceTimer = 0;
    bool isSlowdown = false;
    int frozenTimer = 0;
    bool isFrozen = false;
    int medusaStatueTimer = 0;
    bool isMedusaStatue = false;
    int awakeBuffTimer = 0;
    float flashValue = 0.0f;

    // Animation state
    std::string spriteName;
    float animIndex = 0.0f;
    float animSpeed = 0.0f;

    // Stage 1 upstream metadata/rendering hooks
    int flameProduce = 25;
    std::string shapeFeature = "normal";
    float drawAlpha = 1.0f;

    virtual void OnCreate(BattleWorld& world);
    virtual void OnStep(BattleWorld& world);
    virtual void OnAttack(BattleWorld& world) { (void)world; }
    virtual void OnDamaged(BattleWorld& world, float damage);
    virtual void OnDestroy(BattleWorld& world) { (void)world; }
    virtual void OnDraw(IRenderBackend& renderer) const;
};

// Mirrors obj_enemy_parent (Phase 2 frozen ABI for Swarm Enemy & Boss Workers)
class EnemyBase {
public:
    virtual ~EnemyBase() = default;

    EntityId id = kInvalidEntityId;
    std::string enemyId;
    std::string name;
    bool isBoss = false;
    bool giantType = false;
    bool ashProof = false;
    TargetFeature feature = TargetFeature::Land;

    float x = 0.0f;
    float y = 0.0f;
    int gridCol = 9;
    int gridRow = 0;
    float depth = 0.0f;

    float hp = 100.0f;
    float maxHp = 100.0f;
    float helmetHp = 0.0f;
    float helmetMaxHp = 0.0f;
    float shieldHp = 0.0f;
    float shieldMaxHp = 0.0f;

    float moveSpeed = 0.30f;
    float moveSpeedModify = 1.0f;
    float atk = 10.0f;
    int atkCycle = 36;
    float attackRange = 90.0f;
    float hurtRate = 0.5f;

    EnemyState state = EnemyState::Normal;
    BossState bossState = BossState::Idle;
    int timer = 0;
    int attackTimer = 0;
    EntityId targetCardId = kInvalidEntityId;
    bool alive = true;

    // Status ailments
    int iceTimer = 0;
    bool isSlowdown = false;
    int frozenTimer = 0;
    bool isFrozen = false;
    int scareTimer = 0;
    bool isScare = false;
    int stunTimer = 0;
    bool isStun = false;
    float flashValue = 0.0f;

    std::string spriteName;
    float animIndex = 0.0f;

    // Stage 1 map/enemy hooks
    bool canUseLadder = true;
    bool specialAsh = false;
    float drawAlpha = 1.0f;
    float drawScaleX = 1.0f;

    virtual void OnCreate(BattleWorld& world);
    virtual void OnStep(BattleWorld& world);
    virtual float OnTakeDamage(BattleWorld& world, float amount, DamageType type);
    virtual void OnDie(BattleWorld& world) { (void)world; }
    virtual void OnDraw(IRenderBackend& renderer) const;
};

// Mirrors obj_bullet_parent (Phase 2 frozen ABI for Swarm Bullet Workers)
class BulletBase {
public:
    virtual ~BulletBase() = default;

    EntityId id = kInvalidEntityId;
    std::string bulletId;

    float x = 0.0f;
    float y = 0.0f;
    float vx = 8.0f;
    float vy = 0.0f;
    int row = 0;
    float depth = -10.0f;

    float damage = 20.0f;
    float moveSpeed = 8.0f;
    DamageType damageType = DamageType::Normal;
    TargetFeature targetType = TargetFeature::Land;
    int timer = 0;
    int burnt = 0; // 0=normal, 1=charred, 2=burning
    bool bounced = false;
    bool atkModified = false;
    bool alive = true;

    // Collision switches (matching obj_bullet_parent/Create_0.gml)
    bool collidesEnemy = true;
    bool collidesObstacle = false;
    bool collidesBrazier = false;
    bool collidesBounce = false;
    int maxBurn = 1;
    int burnDamageLevel = 1;
    bool usesAtkBonus = false;
    std::unordered_set<EntityId> brazierVisited;

    std::string spriteName;
    float animIndex = 0.0f;

    virtual void OnCreate(BattleWorld& world) { (void)world; }
    virtual void OnStep(BattleWorld& world);
    virtual void OnUpdateMovement(BattleWorld& world);
    virtual void OnHitEnemy(BattleWorld& world, EnemyBase& enemy);
    virtual bool IsOutOfBounds() const;
    virtual void OnDraw(IRenderBackend& renderer) const;
};

// Base class for chapter/map mechanics (mouse holes, water plates, conveyors, fog, tornados, ladders)
class MapObjectBase {
public:
    virtual ~MapObjectBase() = default;

    EntityId id = kInvalidEntityId;
    std::string objectId;
    float x = 0.0f;
    float y = 0.0f;
    int gridCol = -1;
    int gridRow = -1;
    float depth = 20.0f;
    bool alive = true;

    virtual void OnCreate(BattleWorld& world) { (void)world; }
    virtual void OnStep(BattleWorld& world) { (void)world; }
    virtual void OnDraw(IRenderBackend& renderer) const { (void)renderer; }
};

} // namespace fvm
