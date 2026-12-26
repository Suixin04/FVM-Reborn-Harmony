#include "game/enemies/volcanic/Phase4BossesA2.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Phase 4A-2: BOSSes #10-#18 + 10 sub-entities.
// Implemented 1:1 from FVM-Reborn object Step/Create scripts.
// Strictly -std=c++17 -fno-exceptions -Wall -Wextra clean (exception-free).

namespace fvm {

namespace {

constexpr float kSafeLeftX = 560.0f;
constexpr int kBuzzWindMoveFrames = 90;
constexpr int kBuzzWindIdleFrames = 30;
constexpr int kBuzzWindFadeFrames = 60;

int ClampI(int v, int lo, int hi) {
    if (hi < lo) {
        return lo;
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

float ClampF(float v, float lo, float hi) {
    if (hi < lo) {
        return lo;
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

WorldPos GridPosF(float col, float row) {
    WorldPos p;
    p.x = kGridOffsetX + col * kGridCellSizeX + kGridCellSizeX * 0.5f;
    p.y = kGridOffsetY + row * kGridCellSizeY + kGridCellSizeY * 0.5f;
    return p;
}

void ClearBossControl(EnemyBase& e) {
    e.frozenTimer = 0;
    e.isFrozen = false;
    e.stunTimer = 0;
    e.isStun = false;
    e.scareTimer = 0;
    e.isScare = false;
}

bool TickStatusAndControlled(EnemyBase& e) {
    if (e.iceTimer > 0) {
        --e.iceTimer;
        e.isSlowdown = true;
    } else {
        e.isSlowdown = false;
    }
    if (e.frozenTimer > 0) {
        --e.frozenTimer;
        e.isFrozen = true;
    } else {
        e.isFrozen = false;
    }
    if (e.scareTimer > 0) {
        --e.scareTimer;
        e.isScare = true;
    } else {
        e.isScare = false;
    }
    if (e.stunTimer > 0) {
        --e.stunTimer;
        e.isStun = true;
    } else {
        e.isStun = false;
    }
    return e.isFrozen || e.isScare || e.isStun;
}

bool IsBossCardExempt(const CardBase& c) {
    if (!c.alive || c.hp <= 0.0f) {
        return true;
    }
    if (c.invincible) {
        return true;
    }
    if (c.layer == CardLayer::Floating) {
        return true;
    }
    if (c.cardId == "player" || c.cardId == "cotton_candy") {
        return true;
    }
    return false;
}

void EraseCellCardsByBoss(BattleWorld& world, int col, int row) {
    if (!world.IsInsideGrid(col, row)) {
        return;
    }
    GridCell* cell = world.GetCellMutable(col, row);
    if (cell == nullptr) {
        return;
    }
    EntityId ids[4];
    for (int l = 0; l < 4; ++l) {
        ids[l] = cell->cardLayers[l];
    }
    for (int l = 0; l < 4; ++l) {
        if (ids[l] == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(ids[l]);
        if (c == nullptr || IsBossCardExempt(*c)) {
            continue;
        }
        c->OnDamaged(world, c->hp + 9999.0f);
        if (c->hp <= 0.0f) {
            c->alive = false;
        }
    }
}

bool CellHasAliveCard(BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) {
        return false;
    }
    for (int l = 0; l < 4; ++l) {
        const EntityId id = cell->cardLayers[l];
        if (id == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(id);
        if (c != nullptr && c->alive && c->hp > 0.0f) {
            return true;
        }
    }
    return false;
}

EnemyBase* FindAliveEnemyById(BattleWorld& world, EntityId id) {
    if (id == kInvalidEntityId) {
        return nullptr;
    }
    EnemyBase* e = world.FindEnemy(id);
    if (e != nullptr && e->alive && e->hp > 0.0f) {
        return e;
    }
    return nullptr;
}

EnemyBase* SpawnEnemyExact(BattleWorld& world, const std::string& enemyId, int row,
                           float x, float y) {
    const int rows = std::max(1, world.GetRows());
    const int safeRow = ClampI(row, 0, rows - 1);
    const EntityId eid = world.SpawnEnemy(enemyId, safeRow, x);
    EnemyBase* e = world.FindEnemy(eid);
    if (e != nullptr) {
        e->x = x;
        e->y = y;
        e->gridRow = safeRow;
    }
    return e;
}

void ApplyColdJokeFreeze(BattleWorld& world, int centerCol, int centerRow) {
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (c == nullptr || !c->alive || c->hp <= 0.0f || c->invincible) {
            continue;
        }
        if (std::abs(c->gridCol - centerCol) <= 1 &&
            std::abs(c->gridRow - centerRow) <= 1) {
            c->frozenTimer = std::max(c->frozenTimer, 240);
            c->isFrozen = true;
            c->iceTimer = std::max(c->iceTimer, 600);
            c->isSlowdown = true;
        }
    }
}

struct CellCoord {
    int col = 0;
    int row = 0;
};

bool ContainsCell(const std::vector<CellCoord>& cells, int col, int row) {
    for (const CellCoord& c : cells) {
        if (c.col == col && c.row == row) {
            return true;
        }
    }
    return false;
}

std::vector<CellCoord> PickUniqueCells(BattleWorld& world, int count,
                                       int minCol, int maxCol,
                                       int minRow, int maxRow) {
    const int cols = std::max(1, world.GetCols());
    const int rows = std::max(1, world.GetRows());
    const int loC = ClampI(minCol, 0, cols - 1);
    const int hiC = ClampI(maxCol, 0, cols - 1);
    const int loR = ClampI(minRow, 0, rows - 1);
    const int hiR = ClampI(maxRow, 0, rows - 1);
    const int total = (hiC - loC + 1) * (hiR - loR + 1);
    if (total <= 0 || count <= 0) {
        return {};
    }
    const int want = std::min(count, total);
    std::vector<CellCoord> out;
    for (int guard = 0; guard < 400 && static_cast<int>(out.size()) < want; ++guard) {
        const int c = world.NextRandomInt(loC, hiC);
        const int r = world.NextRandomInt(loR, hiR);
        if (!ContainsCell(out, c, r)) {
            out.push_back({c, r});
        }
    }
    for (int r = loR; r <= hiR && static_cast<int>(out.size()) < want; ++r) {
        for (int c = loC; c <= hiC && static_cast<int>(out.size()) < want; ++c) {
            if (!ContainsCell(out, c, r)) {
                out.push_back({c, r});
            }
        }
    }
    return out;
}

void ShuffleInts(BattleWorld& world, std::vector<int>& v) {
    for (int i = static_cast<int>(v.size()) - 1; i > 0; --i) {
        const int j = world.NextRandomInt(0, i);
        std::swap(v[static_cast<size_t>(i)], v[static_cast<size_t>(j)]);
    }
}

std::vector<std::vector<int>> ConnectOnesToTwos(const std::vector<std::vector<int>>& grid) {
    std::vector<std::vector<int>> result = grid;
    const int rows = static_cast<int>(grid.size());
    if (rows == 0) {
        return result;
    }
    const int cols = static_cast<int>(grid[0].size());
    if (cols == 0) {
        return result;
    }
    std::vector<std::pair<int, int>> ones; // (row, col)
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            if (grid[static_cast<size_t>(r)][static_cast<size_t>(c)] == 1) {
                ones.push_back({r, c});
            }
        }
    }
    const int n = static_cast<int>(ones.size());
    if (n < 2) {
        return result;
    }
    auto bresenham = [](int x0, int y0, int x1, int y1,
                        std::vector<std::pair<int, int>>& pts) {
        const int dx = std::abs(x1 - x0);
        const int dy = std::abs(y1 - y0);
        const int sx = x0 < x1 ? 1 : -1;
        const int sy = y0 < y1 ? 1 : -1;
        int err = dx - dy;
        int xx = x0;
        int yy = y0;
        for (int guard = 0; guard < 4096; ++guard) {
            pts.push_back({xx, yy});
            if (xx == x1 && yy == y1) {
                break;
            }
            const int e2 = 2 * err;
            if (e2 > -dy) {
                err -= dy;
                xx += sx;
            }
            if (e2 < dx) {
                err += dx;
                yy += sy;
            }
        }
    };
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const int y1 = ones[static_cast<size_t>(i)].first;
            const int x1 = ones[static_cast<size_t>(i)].second;
            const int y2 = ones[static_cast<size_t>(j)].first;
            const int x2 = ones[static_cast<size_t>(j)].second;
            std::vector<std::pair<int, int>> line;
            bresenham(x1, y1, x2, y2, line);
            for (const auto& pt : line) {
                const int px = pt.first;
                const int py = pt.second;
                if (py >= 0 && py < rows && px >= 0 && px < cols &&
                    grid[static_cast<size_t>(py)][static_cast<size_t>(px)] == 0) {
                    result[static_cast<size_t>(py)][static_cast<size_t>(px)] = 2;
                }
            }
        }
    }
    return result;
}

// ============================================================================
// Common BOSS base
// ============================================================================
class BossA2Base : public EnemyBase {
public:
    BossA2Base(const char* idStr, float baseHp, const char* appearSprite)
        : defaultId_(idStr), baseHp_(baseHp), appearSprite_(appearSprite) {
        enemyId = defaultId_;
        isBoss = true;
        giantType = true;
        ashProof = true;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = defaultId_;
        isBoss = true;
        giantType = true;
        ashProof = true;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        bossState = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
        spriteName = appearSprite_;
        InitBoss(world);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) {
            return;
        }
        if (world.IsPaused()) {
            return;
        }
        ClearBossControl(*this);
        if (iceTimer > 0) {
            --iceTimer;
        }
        isSlowdown = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            hp = 0.0f;
            alive = false;
            OnDie(world);
            return;
        }
        StepBoss(world);
        if (!alive) {
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        StepBossProjectiles(world);
    }

    void OnDie(BattleWorld& world) override {
        (void)world;
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
    }

protected:
    virtual void InitBoss(BattleWorld& world) = 0;
    virtual void StepBoss(BattleWorld& world) = 0;
    virtual void StepBossProjectiles(BattleWorld& world) { (void)world; }

    void EnterState(BossState st) {
        bossState = st;
        timer = 0;
    }

    std::string defaultId_;
    float baseHp_ = 10000.0f;
    std::string appearSprite_;
};

// ============================================================================
// 10. lieutenant_buzz (50,000 HP)
// ============================================================================
class LieutenantBuzzBoss final : public BossA2Base {
public:
    LieutenantBuzzBoss()
        : BossA2Base("lieutenant_buzz", 50000.0f, "spr_lieutenant_buzz_idle") {}

protected:
    struct BuzzWind {
        uint32_t uid = 0u;
        float x = 0.0f;
        float y = 0.0f;
        float tx = 0.0f;
        float ty = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        int col = 0;
        int row = 0;
        int age = 0;
        float alpha = 1.0f;
    };

    void InitBoss(BattleWorld& world) override {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(cols + 1, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        gridRow = row;
        gridCol = cols;
        drawAlpha = 0.0f;
        spriteName = "spr_lieutenant_buzz_idle";
        skillCounter_ = 0;
        timer = 0;
    }

    void BeginNextSkill(BattleWorld& world) {
        (void)world;
        const int idx = skillCounter_ % 4;
        skillCounter_ = (skillCounter_ + 1) % 4;
        drawAlpha = 1.0f;
        if (idx == 0) {
            skill1Timer_ = 0;
            avail_.clear();
            EnterState(BossState::Skill1);
        } else if (idx == 1) {
            subTimer_ = 0;
            rounds_ = 0;
            EnterState(BossState::Skill2);
        } else if (idx == 2) {
            dragRow_ = gridRow;
            jumpTimes_ = 0;
            EnterState(BossState::Skill3);
        } else {
            jumpTimes_ = 0;
            EnterState(BossState::Skill4);
        }
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_lieutenant_buzz_idle";
                drawAlpha = ClampF(static_cast<float>(t) / 50.0f, 0.0f, 1.0f);
                if (t >= 50) {
                    drawAlpha = 1.0f;
                    BeginNextSkill(world);
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_lieutenant_buzz_idle";
                drawAlpha = 1.0f;
                if (t >= 240) {
                    BeginNextSkill(world);
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_lieutenant_buzz_skill_1";
                if (t == 1) {
                    avail_.clear();
                    const int rows = world.GetRows();
                    const int cols = world.GetCols();
                    for (int r = 0; r < rows - 1; ++r) {
                        for (int c = 0; c < cols - 1; ++c) {
                            if (CellHasAliveCard(world, c, r)) {
                                avail_.push_back({c, r});
                            }
                        }
                    }
                }
                if (t % 45 == 35 && !avail_.empty()) {
                    const int pick = world.NextRandomInt(0, static_cast<int>(avail_.size()) - 1);
                    const CellCoord target = avail_[static_cast<size_t>(pick)];
                    avail_.erase(avail_.begin() + pick);
                    const WorldPos tp = world.GridToWorld(target.col, target.row);
                    BuzzWind w;
                    w.x = x - 60.0f;
                    w.y = y - 180.0f;
                    w.tx = tp.x;
                    w.ty = tp.y;
                    w.vx = (w.tx - w.x) / static_cast<float>(kBuzzWindMoveFrames);
                    w.vy = (w.ty - w.y) / static_cast<float>(kBuzzWindMoveFrames);
                    w.col = target.col;
                    w.row = target.row;
                    winds_.push_back(w);
                }
                if (t >= 134) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_lieutenant_buzz_idle";
                    drawAlpha = 1.0f;
                }
                break;
            }
            case BossState::Skill2: {
                if (t <= 49) {
                    spriteName = "spr_lieutenant_buzz_skill_2_ready";
                } else if (t <= 679) {
                    ++subTimer_;
                    if (subTimer_ == 1) {
                        const int rows = std::max(1, world.GetRows());
                        const int cols = std::max(1, world.GetCols());
                        const int tc = world.NextRandomInt(std::min(3, cols - 1), std::min(7, cols - 1));
                        const int tr = world.NextRandomInt(0, rows - 1);
                        const WorldPos tp = world.GridToWorld(tc, tr);
                        targetX_ = tp.x - 80.0f;
                        targetY_ = tp.y + 33.0f;
                        xMove_ = (targetX_ - x) / 90.0f;
                        yMove_ = (targetY_ - y) / 90.0f;
                    }
                    if (subTimer_ >= 2 && subTimer_ <= 90) {
                        x += xMove_;
                        y += yMove_;
                    }
                    if (subTimer_ == 91) {
                        const GridCoord gc = world.WorldToGrid(x + 40.0f, y);
                        const int r = ClampI(gc.row, 0, std::max(0, world.GetRows() - 1));
                        EnemyBase* mob = SpawnEnemyExact(world, "apple_football_fan_mouse", r,
                                                         x + 40.0f, y);
                        if (mob != nullptr) {
                            mob->gridRow = r;
                        }
                        const int rows = std::max(1, world.GetRows());
                        const int cols = std::max(1, world.GetCols());
                        const int tr = world.NextRandomInt(0, rows - 1);
                        const WorldPos tp = world.GridToWorld(cols, tr);
                        targetX_ = tp.x - 80.0f;
                        targetY_ = tp.y + 33.0f;
                        xMove_ = (targetX_ - x) / 90.0f;
                        yMove_ = (targetY_ - y) / 90.0f;
                    }
                    if (subTimer_ > 120 && subTimer_ <= 210) {
                        x += xMove_;
                        y += yMove_;
                    }
                    if (subTimer_ == 210) {
                        subTimer_ = 0;
                        ++rounds_;
                    }
                    if (subTimer_ < 90) {
                        spriteName = "spr_lieutenant_buzz_skill_2_catch";
                    } else {
                        spriteName = "spr_lieutenant_buzz_skill_2";
                    }
                } else {
                    spriteName = "spr_lieutenant_buzz_skill_2_return";
                }
                if (t >= 729) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_lieutenant_buzz_idle";
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = (t <= 120) ? "spr_lieutenant_buzz_skill_3"
                                        : "spr_lieutenant_buzz_idle";
                if (t == 1) {
                    dragRow_ = gridRow;
                    const int rows = std::max(1, world.GetRows());
                    const int r = ClampI(dragRow_, 0, rows - 1);
                    const WorldPos tp = world.GridToWorld(2, r);
                    goalX_ = tp.x - 90.0f;
                    goalY_ = tp.y + 33.0f;
                    xMove_ = (goalX_ - x) / 120.0f;
                    yMove_ = (goalY_ - y) / 120.0f;
                    jumpTimes_ = 0;
                }
                if (t == 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int tr = world.NextRandomInt(0, rows - 1);
                    const WorldPos tp = world.GridToWorld(cols, tr);
                    goalX_ = tp.x - 90.0f;
                    goalY_ = tp.y + 33.0f;
                    xMove_ = (goalX_ - x) / 120.0f;
                    yMove_ = (goalY_ - y) / 120.0f;
                }
                if (t > 1 && t <= 120) {
                    if (t % 23 == 0) {
                        const int eraseCol = 5 - jumpTimes_;
                        EraseCellCardsByBoss(world, eraseCol, dragRow_);
                        const WorldPos ep = world.GridToWorld(6 - jumpTimes_, dragRow_);
                        BattleEventBus::Instance().EmitVfx("spr_buzz_bullet_effect",
                                                           ep.x, ep.y + 10.0f, 1.4f, 60);
                        ++jumpTimes_;
                    }
                    x += xMove_;
                    y += yMove_;
                } else if (t < 240) {
                    y += 8.0f;
                } else if (t > 240) {
                    x = goalX_;
                    y += yMove_;
                }
                if (t >= 360) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_lieutenant_buzz_idle";
                    drawAlpha = 1.0f;
                }
                break;
            }
            case BossState::Skill4: {
                spriteName = "spr_lieutenant_buzz_idle";
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const WorldPos tp = world.GridToWorld(2, ClampI(1, 0, rows - 1));
                    goalX_ = tp.x - 90.0f;
                    goalY_ = tp.y + 33.0f;
                    xMove_ = (goalX_ - x) / 120.0f;
                    yMove_ = (goalY_ - y) / 120.0f;
                }
                if (t == 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int tr = world.NextRandomInt(0, rows - 1);
                    const WorldPos tp = world.GridToWorld(cols, tr);
                    goalX_ = tp.x - 90.0f;
                    goalY_ = tp.y + 33.0f;
                    xMove_ = (goalX_ - x) / 120.0f;
                    yMove_ = (goalY_ - y) / 120.0f;
                }
                if (t > 1 && t <= 120) {
                    if (t % 39 == 0) {
                        const GridCoord gc = world.WorldToGrid(x, y);
                        const int rows = std::max(1, world.GetRows());
                        const int r = ClampI(gc.row, 0, rows - 1);
                        const int c = ClampI(gc.col, 0, std::max(0, world.GetCols() - 1));
                        const WorldPos sp = world.GridToWorld(c, r);
                        SpawnEnemyExact(world, "paratrooper_mouse", r, sp.x, sp.y);
                    }
                    x += xMove_;
                    y += yMove_;
                } else if (t < 240) {
                    y -= 8.0f;
                } else if (t > 240) {
                    x = goalX_;
                    y += yMove_;
                }
                if (t >= 360) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_lieutenant_buzz_idle";
                    drawAlpha = 1.0f;
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        for (size_t i = 0; i < winds_.size();) {
            BuzzWind& w = winds_[i];
            ++w.age;
            if (w.age <= kBuzzWindMoveFrames) {
                w.x += w.vx;
                w.y += w.vy;
                if (w.age == kBuzzWindMoveFrames) {
                    w.x = w.tx;
                    w.y = w.ty;
                }
            } else if (w.age == kBuzzWindMoveFrames + kBuzzWindIdleFrames) {
                EraseCellCardsByBoss(world, w.col, w.row);
            } else if (w.age > kBuzzWindMoveFrames + kBuzzWindIdleFrames) {
                w.alpha = std::max(0.0f, w.alpha - 0.1f);
            }
            const int total = kBuzzWindMoveFrames + kBuzzWindIdleFrames + kBuzzWindFadeFrames;
            if (w.age > total || w.alpha <= 0.05f) {
                winds_.erase(winds_.begin() + static_cast<long>(i));
            } else {
                if (w.uid == 0u) w.uid = SpriteAnimSystem::AllocTransientProjectileKey();
                TransientProjectileVisual vis{};
                vis.trackKey = w.uid;
                vis.spriteName = "spr_buzz_wind";
                vis.frame = (w.age / 4) % 8;
                vis.x = w.x;
                vis.y = w.y;
                vis.gridRow = w.row;
                vis.alpha = w.alpha;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
        if (bossState != BossState::Skill1) {
            avail_.clear();
        }
    }

    void OnDie(BattleWorld& world) override {
        winds_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<BuzzWind> winds_;
    std::vector<CellCoord> avail_;
    int skillCounter_ = 0;
    int skill1Timer_ = 0;
    int subTimer_ = 0;
    int rounds_ = 0;
    int jumpTimes_ = 0;
    int dragRow_ = 0;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
    float goalX_ = 0.0f;
    float goalY_ = 0.0f;
    float targetX_ = 0.0f;
    float targetY_ = 0.0f;
};

// ============================================================================
// Sub-entity: irritable_jack_rock (skill 3 meteor & skill 4 boulder)
// ============================================================================
class IrritableJackRock final : public EnemyBase {
public:
    IrritableJackRock() {
        enemyId = "irritable_jack_rock";
        hp = 1800.0f;
        maxHp = 1800.0f;
        moveSpeed = 1.0f;
        specialAsh = true;
        ashProof = true;
        spriteName = "spr_irritable_jack_body_skill_3";
    }

    void ConfigureSkill3(int targetCol, int targetRow, bool head) {
        skill4Mode_ = false;
        targetCol_ = targetCol;
        targetRow_ = targetRow;
        isHead_ = head;
        prevSprite_ = head ? "spr_irritable_jack_head_skill_3"
                           : "spr_irritable_jack_body_skill_3";
        nextSprite_ = prevSprite_;
        hp = 1800.0f;
        maxHp = 1800.0f;
        ashProof = true;
        specialAsh = true;
        spriteName = prevSprite_;
        timer = 0;
        drawAlpha = 0.0f;
    }

    void ConfigureSkill4(bool head, float scaledHp) {
        skill4Mode_ = true;
        isHead_ = head;
        prevSprite_ = head ? "spr_irritable_jack_head_skill_3"
                           : "spr_irritable_jack_body_skill_3";
        nextSprite_ = head ? "spr_irritable_jack_head_skill_4"
                           : "spr_irritable_jack_body_skill_4";
        hp = scaledHp;
        maxHp = scaledHp;
        ashProof = true;
        specialAsh = true;
        spriteName = prevSprite_;
        timer = 0;
        drawAlpha = 0.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "irritable_jack_rock";
        moveSpeed = 1.0f;
        specialAsh = true;
        ashProof = true;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (x <= kSafeLeftX) {
            hp = 0.0f;
            alive = false;
            return;
        }
        const int t = ++timer;
        if (skill4Mode_) {
            if (t <= 84) {
                spriteName = prevSprite_;
                drawAlpha = ClampF(static_cast<float>(t) / 20.0f, 0.0f, 1.0f);
                if (t <= 20) {
                    y += 15.0f;
                }
            } else {
                spriteName = nextSprite_;
                drawAlpha = 1.0f;
                x -= 1.0f;
                if (x <= kSafeLeftX) {
                    hp = 0.0f;
                    alive = false;
                    return;
                }
            }
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (world.IsInsideGrid(gc.col, gc.row)) {
                EraseCellCardsByBoss(world, gc.col, gc.row);
            }
            if (t >= 700) {
                hp = 0.0f;
                alive = false;
            }
            return;
        }
        // Skill 3 meteor.
        if (t <= 84) {
            spriteName = prevSprite_;
            drawAlpha = ClampF(static_cast<float>(t) / 20.0f, 0.0f, 1.0f);
            if (t <= 20) {
                y += 15.0f;
            }
            if (t == 21) {
                EraseCellCardsByBoss(world, targetCol_, targetRow_);
            }
        } else {
            spriteName = prevSprite_;
            drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
            if (drawAlpha <= 0.05f) {
                alive = false;
                hp = 0.0f;
            }
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

private:
    bool skill4Mode_ = false;
    bool isHead_ = false;
    int targetCol_ = 0;
    int targetRow_ = 0;
    std::string prevSprite_;
    std::string nextSprite_;
};

// ============================================================================
// Sub-entity: irritable_jack_fire_mouse
// ============================================================================
class IrritableJackFireMouse final : public EnemyBase {
public:
    IrritableJackFireMouse() {
        enemyId = "irritable_jack_fire_mouse";
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 1.8f;
        atk = 2000.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        specialAsh = true;
        ashProof = true;
        feature = TargetFeature::Land;
        spriteName = "spr_irritable_jack_fire_mouse";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "irritable_jack_fire_mouse";
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 900.0f;
            maxHp = 900.0f;
            moveSpeed = 1.8f;
            atk = 2000.0f;
            atkCycle = 36;
            attackRange = 90.0f;
            specialAsh = true;
            ashProof = true;
            spriteName = "spr_irritable_jack_fire_mouse";
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        if (TickStatusAndControlled(*this)) {
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        x -= moveSpeed * moveSpeedModify;
        if (x <= kSafeLeftX) {
            alive = false;
            return;
        }
        CardBase* target = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow || c->layer == CardLayer::Floating) {
                continue;
            }
            const float dx = x - c->x;
            if (dx > 0.0f && dx <= attackRange) {
                if (target == nullptr || c->x > target->x ||
                    (c->x == target->x && c->layer > target->layer)) {
                    target = c;
                }
            }
        }
        if (target != nullptr) {
            if (target->cardId == "player") {
                if (target->hp > 10.0f) {
                    target->OnDamaged(world, target->hp - 10.0f);
                }
            } else if (!target->invincible && target->cardId != "cotton_candy") {
                target->OnDamaged(world, atk);
            }
            BattleEventBus::Instance().EmitVfx("spr_julie_incendiary_bomb_effect",
                                               x - 15.0f, y + 15.0f, 1.6f, 45);
            BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.8f);
            alive = false;
        }
    }
};

// ============================================================================
// 11. irritable_jack (60,000 HP)
// ============================================================================
class IrritableJackBoss final : public BossA2Base {
public:
    IrritableJackBoss()
        : BossA2Base("irritable_jack", 60000.0f, "spr_irritable_jack_appear") {}

protected:
    struct JackFire {
        uint32_t uid = 0u;
        float x = 0.0f;
        float y = 0.0f;
        float yMove = 0.0f;
        int row = 0;
        int age = 0;
        int phase = 0; // 0 appear, 1 move, 2 disappear
    };

    void InitBoss(BattleWorld& world) override {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(cols + 1, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        gridRow = row;
        gridCol = cols;
        drawAlpha = 0.0f;
        spriteName = "spr_irritable_jack_appear";
        skillCounter_ = 0;
        timer = 0;
        fires_.clear();
    }

    void StartSkill(int idx) {
        drawAlpha = 1.0f;
        if (idx == 0) {
            EnterState(BossState::Skill1);
        } else if (idx == 1) {
            EnterState(BossState::Skill4);
        } else if (idx == 2) {
            EnterState(BossState::Skill3);
        } else {
            EnterState(BossState::Skill2);
        }
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_irritable_jack_appear";
                drawAlpha = ClampF(static_cast<float>(t) / 50.0f, 0.0f, 1.0f);
                if (t >= 55) {
                    drawAlpha = 1.0f;
                    const int idx = skillCounter_ % 4;
                    skillCounter_ = (skillCounter_ + 1) % 4;
                    StartSkill(idx);
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_irritable_jack_idle";
                drawAlpha = 1.0f;
                if (t >= 240) {
                    timer = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_irritable_jack_appear";
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = (t <= 79) ? "spr_irritable_jack_skill_1_ready"
                                       : "spr_irritable_jack_skill_1";
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int r = ClampI(gridRow, 0, rows - 1);
                    const int tc = world.NextRandomInt(1, std::min(4, cols - 1));
                    const WorldPos tp = world.GridToWorld(tc, r);
                    xMove_ = (tp.x - x) / 60.0f;
                    yMove_ = (tp.y + 33.0f - y) / 60.0f;
                }
                if (t > 15 && t <= 30) {
                    y -= 3.0f;
                }
                if (t > 65 && t <= 80) {
                    y += 3.0f;
                }
                if (t >= 20 && t <= 80) {
                    x += xMove_;
                    y += yMove_;
                }
                if (t == 129) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    for (int c = gc.col - 2; c <= gc.col; ++c) {
                        EraseCellCardsByBoss(world, c, gc.row);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (t >= 174) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_irritable_jack_idle";
                }
                break;
            }
            case BossState::Skill2: {
                if (t <= 29) {
                    spriteName = "spr_irritable_jack_skill_2_ready";
                } else if (t <= 239) {
                    spriteName = "spr_irritable_jack_skill_2";
                } else {
                    spriteName = "spr_irritable_jack_skill_2_ready";
                }
                if (t % 70 == 15) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int tr = world.NextRandomInt(0, rows - 1);
                    const float tgY = world.GridToWorld(cols, tr).y + 33.0f;
                    JackFire f;
                    f.x = x - 80.0f;
                    f.y = y;
                    f.yMove = (tgY - y) / 120.0f;
                    f.row = tr;
                    fires_.push_back(f);
                }
                if (t >= 269) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_irritable_jack_idle";
                }
                break;
            }
            case BossState::Skill4: {
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    headRow_ = world.NextRandomInt(0, rows - 1);
                    for (int guard = 0; guard < 32 && rows > 1 && headRow_ == safeRow_; ++guard) {
                        headRow_ = world.NextRandomInt(0, rows - 1);
                    }
                    if (rows > 1 && headRow_ == safeRow_) {
                        headRow_ = (safeRow_ + 1) % rows;
                    }
                    const float scaledHp = 1800.0f * (1.0f + (maxHp / 30000.0f) * 0.5f);
                    for (int r = 0; r < rows; ++r) {
                        if (r == safeRow_) {
                            continue;
                        }
                        const WorldPos rp = world.GridToWorld(cols + 1, r);
                        EnemyBase* rock = SpawnEnemyExact(world, "irritable_jack_rock", r,
                                                          rp.x - 90.0f,
                                                          rp.y + 33.0f - 300.0f);
                        if (rock != nullptr && rock->enemyId == "irritable_jack_rock") {
                            static_cast<IrritableJackRock*>(rock)->ConfigureSkill4(r == headRow_,
                                                                                   scaledHp);
                            rock->gridRow = r;
                        }
                    }
                }
                if (t <= 84) {
                    spriteName = "spr_irritable_jack_skill_3";
                    drawAlpha = ClampF(static_cast<float>(t) / 20.0f, 0.0f, 1.0f);
                    if (t <= 20) {
                        y += 15.0f;
                    }
                } else {
                    spriteName = "spr_irritable_jack_skill_4";
                    if (t >= 700) {
                        drawAlpha = std::max(0.0f, drawAlpha - 0.05f);
                    } else {
                        drawAlpha = 1.0f;
                    }
                    x -= 1.0f;
                    if (x <= kSafeLeftX) {
                        x = kSafeLeftX;
                        drawAlpha = 0.0f;
                    }
                }
                const GridCoord gc = world.WorldToGrid(x, y);
                if (world.IsInsideGrid(gc.col, gc.row)) {
                    EraseCellCardsByBoss(world, gc.col, gc.row);
                }
                if (t >= 720) {
                    skillCounter_ = (skillCounter_ + 1) % 4;
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int r = world.NextRandomInt(0, rows - 1);
                    const int c = world.NextRandomInt(1, std::max(1, std::min(cols, 9)));
                    const WorldPos p = world.GridToWorld(c, r);
                    x = p.x - 90.0f;
                    y = p.y + 30.0f - 300.0f;
                    drawAlpha = 0.0f;
                    EnterState(BossState::Skill3);
                }
                break;
            }
            case BossState::Skill3: {
                if (t <= 240) {
                    drawAlpha = 0.0f;
                    if (t == 1) {
                        y -= 800.0f;
                        const int cols = std::max(1, world.GetCols());
                        const int rows = std::max(1, world.GetRows());
                        skill3Coords_ = PickUniqueCells(world, 4, 0, cols - 1, 0, rows - 1);
                    }
                    if (t == 5 || t == 65 || t == 125 || t == 185) {
                        const int idx = (t - 5) / 60;
                        if (idx >= 0 && idx < static_cast<int>(skill3Coords_.size())) {
                            const CellCoord cc = skill3Coords_[static_cast<size_t>(idx)];
                            const WorldPos cp = world.GridToWorld(cc.col, cc.row);
                            EnemyBase* rock = SpawnEnemyExact(world, "irritable_jack_rock", cc.row,
                                                              cp.x + 10.0f,
                                                              cp.y + 33.0f - 300.0f);
                            if (rock != nullptr && rock->enemyId == "irritable_jack_rock") {
                                static_cast<IrritableJackRock*>(rock)->ConfigureSkill3(
                                    cc.col, cc.row, idx == 0);
                                rock->gridRow = cc.row;
                            }
                        }
                    }
                    if (t == 238) {
                        y += 800.0f;
                    }
                } else {
                    const int local = t - 240;
                    if (local <= 20) {
                        spriteName = "spr_irritable_jack_skill_3";
                        drawAlpha = ClampF(static_cast<float>(local) / 20.0f, 0.0f, 1.0f);
                        y += 15.0f;
                    } else {
                        spriteName = "spr_irritable_jack_skill_4_return";
                        drawAlpha = 1.0f;
                    }
                    if (local == 21) {
                        const GridCoord gc = world.WorldToGrid(x, y);
                        EraseCellCardsByBoss(world, gc.col, gc.row);
                        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                    }
                    if (t >= 400) {
                        timer = 0;
                        EnterState(BossState::Idle);
                        spriteName = "spr_irritable_jack_idle";
                        drawAlpha = 1.0f;
                        jumpTimes_ = 0;
                    }
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_irritable_jack_appear";
                drawAlpha = ClampF(1.0f - static_cast<float>(t) / 50.0f, 0.0f, 1.0f);
                if (t >= 54) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int enemyRow = world.NextRandomInt(0, rows - 1);
                    const WorldPos p = world.GridToWorld(cols + 1, enemyRow);
                    x = p.x - 90.0f;
                    y = p.y + 33.0f;
                    timer = 0;
                    if (skillCounter_ == 1) {
                        skillCounter_ = (skillCounter_ + 1) % 4;
                        safeRow_ = enemyRow;
                        drawAlpha = 0.0f;
                        y -= 300.0f;
                        EnterState(BossState::Skill4);
                    } else {
                        drawAlpha = 1.0f;
                        EnterState(BossState::Appear);
                        spriteName = "spr_irritable_jack_appear";
                    }
                }
                break;
            }
            default:
                break;
        }
        if (x < kSafeLeftX) {
            x = kSafeLeftX;
            drawAlpha = 0.0f;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        for (size_t i = 0; i < fires_.size();) {
            JackFire& f = fires_[i];
            ++f.age;
            if (f.phase == 0) {
                if (f.age >= 10) {
                    f.phase = 1;
                    f.age = 0;
                }
            } else if (f.phase == 1) {
                f.y += f.yMove;
                if (f.age >= 120) {
                    f.phase = 2;
                    f.age = 0;
                }
            } else {
                if (f.age >= 40) {
                    EnemyBase* mob = SpawnEnemyExact(world, "irritable_jack_fire_mouse",
                                                     f.row, f.x, world.GridToWorld(0, f.row).y);
                    if (mob != nullptr && mob->enemyId == "irritable_jack_fire_mouse") {
                        mob->hp = 900.0f;
                        mob->maxHp = 900.0f;
                        mob->atk = 2000.0f;
                        mob->atkCycle = 36;
                        mob->attackRange = 90.0f;
                        mob->moveSpeed = 1.8f;
                        mob->specialAsh = true;
                        mob->ashProof = true;
                        mob->feature = TargetFeature::Land;
                        mob->spriteName = "spr_irritable_jack_fire_mouse";
                        mob->gridRow = f.row;
                    }
                    fires_.erase(fires_.begin() + static_cast<long>(i));
                    continue;
                }
            }
            if (f.uid == 0u) f.uid = SpriteAnimSystem::AllocTransientProjectileKey();
            TransientProjectileVisual vis{};
            vis.trackKey = f.uid;
            vis.spriteName = "spr_irritable_jack_fire_mouse_appear";
            vis.frame = (f.phase == 0) ? 0
                      : (f.phase == 1) ? ((f.age / 5) % 5)
                                       : (5 + std::min(3, f.age / 5));
            vis.x = f.x;
            vis.y = f.y;
            vis.gridRow = f.row;
            vis.alpha = (f.phase == 0) ? std::clamp(static_cast<float>(f.age) * 0.1f, 0.1f, 1.0f)
                                       : 1.0f;
            SpriteAnimSystem::SubmitTransientProjectile(vis);
            ++i;
        }
    }

    void OnDie(BattleWorld& world) override {
        fires_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<JackFire> fires_;
    std::vector<CellCoord> skill3Coords_;
    int skillCounter_ = 0;
    int jumpTimes_ = 0;
    int safeRow_ = -1;
    int headRow_ = -1;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
};

// ============================================================================
// Sub-entity: hot_vajra_spike
// ============================================================================
class HotVajraSpike final : public EnemyBase {
public:
    HotVajraSpike() {
        enemyId = "hot_vajra_spike";
        hp = 1200.0f;
        maxHp = 1200.0f;
        moveSpeed = 0.0f;
        specialAsh = true;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_vajra_spike";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "hot_vajra_spike";
        moveSpeed = 0.0f;
        specialAsh = true;
        ashProof = false;
        spriteName = "spr_vajra_spike";
        timer = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        const int t = ++timer;
        if (t > 620) {
            alive = false;
            hp = 0.0f;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }
};

// ============================================================================
// 12. hot_vajra (80,000 HP)
// ============================================================================
class HotVajraBoss final : public BossA2Base {
public:
    HotVajraBoss()
        : BossA2Base("hot_vajra", 80000.0f, "spr_hot_vajra_appear") {}

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (hiddenInvuln_) {
            return 0.0f;
        }
        return BossA2Base::OnTakeDamage(world, amount, type);
    }

protected:
    struct LavaBall {
        uint32_t uid = 0u;
        float x = 0.0f;
        float y = 0.0f;
        int col = 0;
        int row = 0;
        int phase = 0;
    };
    struct LavaPool {
        int col = 0;
        int row = 0;
        int age = 0;
    };

    void InitBoss(BattleWorld& world) override {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int row = world.NextRandomInt(0, rows - 1);
        const int col = world.NextRandomInt(std::min(2, cols - 1), std::min(6, cols - 1));
        const WorldPos p = world.GridToWorld(col, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        gridRow = row;
        gridCol = col;
        drawAlpha = 1.0f;
        spriteName = "spr_hot_vajra_appear";
        skillCounter_ = 0;
        timer = 0;
        hiddenInvuln_ = false;
        peteId_ = kInvalidEntityId;
        julieId_ = kInvalidEntityId;
        for (int i = 0; i < 4; ++i) {
            spikeIds_[i] = kInvalidEntityId;
            spikeCells_[i] = {0, 0};
        }
        balls_.clear();
        pools_.clear();
    }

    void BeginSkill(int idx) {
        drawAlpha = 1.0f;
        if (idx == 0) {
            EnterState(BossState::Skill1);
        } else if (idx == 1) {
            EnterState(BossState::Skill2);
        } else if (idx == 2) {
            EnterState(BossState::Skill3);
        } else {
            EnterState(BossState::Skill4);
        }
    }

    bool SpikeAlive(BattleWorld& world, int i) const {
        EnemyBase* e = world.FindEnemy(spikeIds_[i]);
        return e != nullptr && e->alive && e->hp > 0.0f && e->enemyId == "hot_vajra_spike";
    }

    void SpawnSpikes(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        spikeStyle_ = world.NextRandomInt(0, 1);
        CellCoord cells[4];
        if (spikeStyle_ == 0) {
            cells[0] = {0, 0};
            cells[1] = {0, rows - 1};
            cells[2] = {cols - 1, 0};
            cells[3] = {cols - 1, rows - 1};
        } else {
            cells[0] = {std::min(4, cols - 1), 0};
            cells[1] = {0, std::min(3, rows - 1)};
            cells[2] = {cols - 1, std::min(3, rows - 1)};
            cells[3] = {std::min(4, cols - 1), rows - 1};
        }
        const float scaledHp = 1200.0f * (1.0f + ((maxHp - 80000.0f) / 80000.0f) * 0.5f);
        for (int i = 0; i < 4; ++i) {
            spikeCells_[i] = cells[i];
            const WorldPos p = world.GridToWorld(cells[i].col, cells[i].row);
            EnemyBase* spike = SpawnEnemyExact(world, "hot_vajra_spike", cells[i].row,
                                               p.x, p.y + 25.0f);
            if (spike != nullptr) {
                spike->hp = scaledHp;
                spike->maxHp = scaledHp;
                spike->ashProof = false;
                spike->specialAsh = true;
                spike->moveSpeed = 0.0f;
                spike->feature = TargetFeature::Land;
                spike->spriteName = "spr_vajra_spike";
                spike->gridRow = cells[i].row;
                spikeIds_[i] = spike->id;
            } else {
                spikeIds_[i] = kInvalidEntityId;
            }
        }
    }

    void TriggerLightning(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        std::vector<std::vector<int>> grid(static_cast<size_t>(rows),
                                           std::vector<int>(static_cast<size_t>(cols), 0));
        bool alive[4];
        for (int i = 0; i < 4; ++i) {
            alive[i] = SpikeAlive(world, i);
            if (alive[i]) {
                const int c = ClampI(spikeCells_[i].col, 0, cols - 1);
                const int r = ClampI(spikeCells_[i].row, 0, rows - 1);
                grid[static_cast<size_t>(r)][static_cast<size_t>(c)] = 1;
            }
        }
        const std::vector<std::vector<int>> clearList = ConnectOnesToTwos(grid);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                if (clearList[static_cast<size_t>(r)][static_cast<size_t>(c)] != 0) {
                    EraseCellCardsByBoss(world, c, r);
                }
            }
        }
        auto emitLight = [](const char* sprite, float gc, float gr) {
            const WorldPos p = GridPosF(gc, gr);
            BattleEventBus::Instance().EmitVfx(sprite, p.x, p.y - 50.0f, 1.8f, 30);
        };
        if (spikeStyle_ == 0) {
            if (alive[0] && alive[2]) {
                emitLight("spr_vajra_lightning_vertical", 4.0f, 0.0f);
            }
            if (alive[1] && alive[3]) {
                emitLight("spr_vajra_lightning_vertical", 4.0f, static_cast<float>(rows - 1));
            }
            if (alive[0] && alive[1]) {
                emitLight("spr_vajra_lightning_horizontal", 0.0f, 3.0f);
            }
            if (alive[2] && alive[3]) {
                emitLight("spr_vajra_lightning_horizontal", static_cast<float>(cols - 1), 3.0f);
            }
            if (alive[0] && alive[3]) {
                emitLight("spr_vajra_lightning_incline_1", 4.0f, 3.0f);
            }
            if (alive[1] && alive[2]) {
                emitLight("spr_vajra_lightning_incline_2", 4.0f, 3.0f);
            }
        } else {
            if (alive[0] && alive[2]) {
                emitLight("spr_vajra_lightning_incline_1_short", 6.0f, 1.5f);
                emitLight("spr_vajra_lightning_horizontal", 4.0f, 3.0f);
            }
            if (alive[1] && alive[3]) {
                emitLight("spr_vajra_lightning_incline_1_short", 2.0f, 4.5f);
                emitLight("spr_vajra_lightning_vertical", 4.0f, 3.0f);
            }
            if (alive[0] && alive[1]) {
                emitLight("spr_vajra_lightning_incline_2_short", 2.0f, 1.5f);
            }
            if (alive[2] && alive[3]) {
                emitLight("spr_vajra_lightning_incline_2_short", 6.0f, 4.5f);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
    }

    void DestroyAllSpikes(BattleWorld& world) {
        for (int i = 0; i < 4; ++i) {
            EnemyBase* s = FindAliveEnemyById(world, spikeIds_[i]);
            if (s != nullptr && s->enemyId == "hot_vajra_spike") {
                s->hp = 0.0f;
                s->alive = false;
            }
            spikeIds_[i] = kInvalidEntityId;
        }
    }

    void DestroyClones(BattleWorld& world) {
        EnemyBase* p = FindAliveEnemyById(world, peteId_);
        if (p != nullptr) {
            p->hp = 0.0f;
            p->alive = false;
        }
        EnemyBase* j = FindAliveEnemyById(world, julieId_);
        if (j != nullptr) {
            j->hp = 0.0f;
            j->alive = false;
        }
        peteId_ = kInvalidEntityId;
        julieId_ = kInvalidEntityId;
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_hot_vajra_appear";
                drawAlpha = 1.0f;
                if (t == 29) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    EraseCellCardsByBoss(world, gc.col, gc.row);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                    BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode_1",
                                                       x, y, 1.8f, 35);
                }
                if (t >= 60) {
                    const int idx = skillCounter_ % 4;
                    skillCounter_ = (skillCounter_ + 1) % 4;
                    BeginSkill(idx);
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_hot_vajra_idle";
                drawAlpha = 1.0f;
                if (t >= 300) {
                    timer = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_hot_vajra_disappear";
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_hot_vajra_skill_1";
                if (t == 30) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    for (int c = gc.col - 2; c <= gc.col; ++c) {
                        for (int r = gc.row - 1; r <= gc.row + 1; ++r) {
                            EraseCellCardsByBoss(world, c, r);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (t >= 69) {
                    timer = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_hot_vajra_disappear";
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_hot_vajra_skill_2";
                if (t == 29) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    for (int i = 0; i < 5; ++i) {
                        LavaBall b;
                        b.x = x + 275.0f;
                        b.y = y - 50.0f;
                        b.col = world.NextRandomInt(0, cols - 1);
                        b.row = world.NextRandomInt(0, rows - 1);
                        balls_.push_back(b);
                    }
                }
                if (t >= 44) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_hot_vajra_idle";
                }
                break;
            }
            case BossState::Skill3: {
                if (t <= 59) {
                    spriteName = "spr_hot_vajra_skill_3_ready";
                } else if (t >= 540) {
                    spriteName = "spr_hot_vajra_skill_3_ready";
                } else {
                    spriteName = "spr_hot_vajra_skill_3";
                }
                if (t == 24) {
                    SpawnSpikes(world);
                }
                if (t == 539) {
                    TriggerLightning(world);
                }
                if (t >= 599) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_hot_vajra_idle";
                    drawAlpha = 1.0f;
                }
                break;
            }
            case BossState::Skill4: {
                if (t <= 129) {
                    spriteName = "spr_hot_vajra_skill_4";
                    drawAlpha = 1.0f;
                } else if (t <= 3130) {
                    drawAlpha = 0.0f;
                } else {
                    spriteName = "spr_hot_vajra_skill_4_return";
                    drawAlpha = 1.0f;
                }
                if (t == 131) {
                    hiddenInvuln_ = true;
                    feature = TargetFeature::Air;
                    y -= 1920.0f;
                    drawAlpha = 0.0f;
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    int rowA = ClampI(rows / 3, 0, rows - 1);
                    int rowB = ClampI((rows * 2) / 3, 0, rows - 1);
                    if (rowB == rowA) {
                        rowB = ClampI(rowA + 1, 0, rows - 1);
                    }
                    const float cloneX = world.GridToWorld(cols - 1, rowA).x + 54.0f;
                    EnemyBase* band1 = SpawnEnemyExact(world, "pete", rowA, cloneX,
                                                       world.GridToWorld(0, rowA).y);
                    EnemyBase* band2 = SpawnEnemyExact(world, "fog_julie", rowB, cloneX,
                                                       world.GridToWorld(0, rowB).y);
                    if (band1 != nullptr) {
                        band1->maxHp = maxHp * 0.5f;
                        band1->hp = hp * 0.5f;
                        band1->ashProof = true;
                        band1->x = cloneX;
                        band1->gridRow = rowA;
                        peteId_ = band1->id;
                    }
                    if (band2 != nullptr) {
                        band2->maxHp = maxHp * 0.5f;
                        band2->hp = hp * 0.5f;
                        band2->ashProof = true;
                        band2->x = cloneX;
                        band2->gridRow = rowB;
                        julieId_ = band2->id;
                    }
                } else if (t > 131 && t < 3131) {
                    const EnemyBase* p = nullptr;
                    const EnemyBase* j = nullptr;
                    if (peteId_ != kInvalidEntityId) {
                        EnemyBase* e = world.FindEnemy(peteId_);
                        if (e != nullptr && e->alive && e->hp > 0.0f) {
                            p = e;
                        }
                    }
                    if (julieId_ != kInvalidEntityId) {
                        EnemyBase* e = world.FindEnemy(julieId_);
                        if (e != nullptr && e->alive && e->hp > 0.0f) {
                            j = e;
                        }
                    }
                    if (p == nullptr && j == nullptr) {
                        hp = 0.0f;
                        alive = false;
                        OnDie(world);
                        return;
                    }
                } else if (t == 3131) {
                    EnemyBase* p = FindAliveEnemyById(world, peteId_);
                    EnemyBase* j = FindAliveEnemyById(world, julieId_);
                    if (p != nullptr && j != nullptr) {
                        const float combined = p->hp + j->hp;
                        hp = std::min(maxHp, combined);
                        y += 1920.0f;
                        feature = TargetFeature::Land;
                        hiddenInvuln_ = false;
                        drawAlpha = 1.0f;
                        spriteName = "spr_hot_vajra_skill_4_return";
                        p->hp = 0.0f;
                        p->alive = false;
                        j->hp = 0.0f;
                        j->alive = false;
                        peteId_ = kInvalidEntityId;
                        julieId_ = kInvalidEntityId;
                        BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.8f);
                    } else {
                        if (p != nullptr) {
                            p->hp = 0.0f;
                            p->alive = false;
                        }
                        if (j != nullptr) {
                            j->hp = 0.0f;
                            j->alive = false;
                        }
                        hp = 0.0f;
                        alive = false;
                        OnDie(world);
                        return;
                    }
                }
                if (t >= 3354) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_hot_vajra_idle";
                    drawAlpha = 1.0f;
                    feature = TargetFeature::Land;
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_hot_vajra_disappear";
                if (t >= 60) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int enemyRow = world.NextRandomInt(0, rows - 1);
                    int col = 6;
                    if (skillCounter_ == 0) {
                        col = world.NextRandomInt(std::min(2, cols - 1), std::min(6, cols - 1));
                    } else if (skillCounter_ == 2) {
                        col = std::min(6, cols - 1);
                    } else {
                        col = std::min(6, cols - 1);
                    }
                    const WorldPos p = world.GridToWorld(col, enemyRow);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    EnterState(BossState::Appear);
                    spriteName = "spr_hot_vajra_appear";
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        const int cols = std::max(1, world.GetCols());
        const int rows = std::max(1, world.GetRows());
        for (size_t i = 0; i < balls_.size();) {
            LavaBall& b = balls_[i];
            if (b.uid == 0u) b.uid = SpriteAnimSystem::AllocTransientProjectileKey();
            if (b.phase == 0) {
                b.y -= 15.0f;
                if (b.y <= -200.0f) {
                    const WorldPos tp = world.GridToWorld(b.col, b.row);
                    b.x = tp.x;
                    b.y = tp.y - 1200.0f;
                    b.phase = 1;
                }
                TransientProjectileVisual vis{};
                vis.trackKey = b.uid;
                vis.spriteName = "spr_vajra_lava";
                vis.frame = (b.phase == 0) ? 0 : 1;
                vis.x = b.x;
                vis.y = b.y;
                vis.gridRow = b.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            } else {
                const WorldPos tp = world.GridToWorld(b.col, b.row);
                b.y += 15.0f;
                if (b.y >= tp.y) {
                    LavaPool pool;
                    pool.col = b.col;
                    pool.row = b.row;
                    pools_.push_back(pool);
                    BattleEventBus::Instance().EmitVfx("spr_vajra_lava_effect",
                                                       tp.x, tp.y + 18.0f, 1.8f, 30);
                    balls_.erase(balls_.begin() + static_cast<long>(i));
                } else {
                    TransientProjectileVisual vis{};
                    vis.trackKey = b.uid;
                    vis.spriteName = "spr_vajra_lava";
                    vis.frame = 1;
                    vis.x = b.x;
                    vis.y = b.y;
                    vis.gridRow = b.row;
                    SpriteAnimSystem::SubmitTransientProjectile(vis);
                    ++i;
                }
            }
        }
        for (size_t pi = 0; pi < pools_.size();) {
            LavaPool& pool = pools_[pi];
            ++pool.age;
            const int c = ClampI(pool.col, 0, cols - 1);
            const int r = ClampI(pool.row, 0, rows - 1);
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (e == nullptr || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (e->isBoss || e->feature == TargetFeature::Air ||
                    e->enemyId == "pete" || e->enemyId == "fog_julie" ||
                    e->gridCol != c || e->gridRow != r) {
                    continue;
                }
                e->frozenTimer = 0;
                e->isFrozen = false;
                e->iceTimer = 0;
                e->isSlowdown = false;
                if (pool.age % 60 == 0) {
                    e->hp = std::max(0.0f, e->hp - 10.0f);
                }
            }
            if (pool.age % 60 == 0) {
                const GridCell* cell = world.GetCell(c, r);
                if (cell != nullptr) {
                    for (int layer = static_cast<int>(CardLayer::Overlay); layer >= 0; --layer) {
                        const EntityId cid = cell->cardLayers[layer];
                        if (cid == kInvalidEntityId) {
                            continue;
                        }
                        CardBase* card = world.FindCard(cid);
                        if (card == nullptr || !card->alive || card->hp <= 0.0f) {
                            continue;
                        }
                        if (card->invincible || card->layer == CardLayer::Floating ||
                            card->cardId == "cotton_candy") {
                            continue;
                        }
                        if (card->cardId == "player" && card->hp <= 10.0f) {
                            continue;
                        }
                        card->OnDamaged(world, 10.0f);
                        break;
                    }
                }
            }
            if (pool.age > 1800) {
                pools_.erase(pools_.begin() + static_cast<long>(pi));
            } else {
                const WorldPos pp = world.GridToWorld(c, r);
                TransientProjectileVisual vis{};
                vis.spriteName = "spr_vajra_lava_effect";
                vis.frame = 0;
                vis.x = pp.x;
                vis.y = pp.y + 18.0f;
                vis.gridRow = r;
                vis.depthOffset = 14.0f;
                vis.alpha = (pool.age > 1770)
                                ? std::clamp(static_cast<float>(1800 - pool.age) / 30.0f, 0.05f, 1.0f)
                                : 1.0f;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++pi;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        DestroyAllSpikes(world);
        DestroyClones(world);
        balls_.clear();
        pools_.clear();
        hiddenInvuln_ = false;
        BossA2Base::OnDie(world);
    }

private:
    std::vector<LavaBall> balls_;
    std::vector<LavaPool> pools_;
    EntityId spikeIds_[4] = {kInvalidEntityId, kInvalidEntityId, kInvalidEntityId, kInvalidEntityId};
    CellCoord spikeCells_[4];
    EntityId peteId_ = kInvalidEntityId;
    EntityId julieId_ = kInvalidEntityId;
    int spikeStyle_ = 0;
    int skillCounter_ = 0;
    bool hiddenInvuln_ = false;
};

// ============================================================================
// Sub-entity: xiaoming_text
// ============================================================================
class XiaomingText final : public EnemyBase {
public:
    XiaomingText() {
        enemyId = "xiaoming_text";
        hp = 1800.0f;
        maxHp = 1800.0f;
        moveSpeed = 1.8f;
        atk = 2000.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        specialAsh = true;
        ashProof = true;
        feature = TargetFeature::Land;
        spriteName = "spr_xiaoming_text_1";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "xiaoming_text";
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1800.0f;
            maxHp = 1800.0f;
            moveSpeed = 1.8f;
            atk = 2000.0f;
            atkCycle = 36;
            attackRange = 90.0f;
            specialAsh = true;
            ashProof = true;
            spriteName = "spr_xiaoming_text_1";
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        if (TickStatusAndControlled(*this)) {
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        x -= moveSpeed * moveSpeedModify;
        if (x <= kSafeLeftX) {
            alive = false;
            return;
        }
        CardBase* target = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow || c->layer == CardLayer::Floating) {
                continue;
            }
            const float dx = x - c->x;
            if (dx > 0.0f && dx <= attackRange) {
                if (target == nullptr || c->x > target->x ||
                    (c->x == target->x && c->layer > target->layer)) {
                    target = c;
                }
            }
        }
        if (target != nullptr) {
            if (target->cardId == "player") {
                if (target->hp > 10.0f) {
                    target->OnDamaged(world, target->hp - 10.0f);
                }
            } else if (!target->invincible && target->cardId != "cotton_candy") {
                target->OnDamaged(world, atk);
            }
            BattleEventBus::Instance().EmitSfx("snd_hit3", 0.75f);
            alive = false;
        }
    }
};

// ============================================================================
// 13. huang_xiaoming (60,000 HP)
// ============================================================================
class HuangXiaomingBoss final : public BossA2Base {
public:
    HuangXiaomingBoss()
        : BossA2Base("huang_xiaoming", 60000.0f, "spr_huang_xiaoming_appear") {}

protected:
    void InitBoss(BattleWorld& world) override {
        skillPos_ = 0;
        ChooseSkillGroup(world);
        skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
        changeStyle_ = world.NextRandomInt(0, 1);
        PlaceForCurrentSkill(world);
        drawAlpha = 1.0f;
        spriteName = "spr_huang_xiaoming_appear";
        EnterState(BossState::Appear);
        jumpTimes_ = 0;
        subTimer_ = 0;
        xMove_ = 0.0f;
        yMove_ = 0.0f;
    }

    void ChooseSkillGroup(BattleWorld& world) {
        const int which = world.NextRandomInt(0, 1);
        if (which == 0) {
            skillGroup_ = {0, 0, 1, 2};
        } else {
            skillGroup_ = {0, 1, 1, 2};
        }
        ShuffleInts(world, skillGroup_);
    }

    void PlaceForCurrentSkill(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        int row = world.NextRandomInt(0, rows - 1);
        int col = cols;
        if (skillChoose_ == 2) {
            row = (changeStyle_ == 0) ? std::min(5, rows - 1) : std::min(1, rows - 1);
            col = cols;
        } else if (skillChoose_ == 0) {
            row = (changeStyle_ == 0) ? 0 : std::min(1, rows - 1);
            col = cols + 1;
        } else {
            row = (changeStyle_ == 0) ? std::min(5, rows - 1) : std::min(1, rows - 1);
            col = cols - 1;
        }
        const WorldPos p = world.GridToWorld(col, row);
        x = p.x - 90.0f;
        y = p.y + 30.0f;
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_huang_xiaoming_appear";
                if (t >= 24) {
                    EnterState(BossState::Idle);
                    spriteName = "spr_huang_xiaoming_idle";
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_huang_xiaoming_idle";
                if (t >= 240) {
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                    }
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_huang_xiaoming_skill_1";
                if (t == 68 || t == 183 || t == 298) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    const int row = ClampI(gc.row, 0, std::max(0, world.GetRows() - 1));
                    EnemyBase* mob = SpawnEnemyExact(world, "xiaoming_text", row,
                                                     x - 45.0f, y - 30.0f);
                    if (mob != nullptr) {
                        mob->hp = 1800.0f;
                        mob->maxHp = 1800.0f;
                        mob->atk = 2000.0f;
                        mob->atkCycle = 36;
                        mob->attackRange = 90.0f;
                        mob->moveSpeed = 1.8f;
                        mob->specialAsh = true;
                        mob->ashProof = true;
                        mob->spriteName = "spr_xiaoming_text_1";
                        if (jumpTimes_ == 1) {
                            mob->spriteName = "spr_xiaoming_text_2";
                        } else if (jumpTimes_ == 2) {
                            mob->spriteName = "spr_xiaoming_text_3";
                        }
                        mob->gridRow = row;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.75f);
                }
                if ((t == 114 || t == 229) && jumpTimes_ < 2) {
                    y += kGridCellSizeY * 2.0f;
                    ++jumpTimes_;
                }
                if (t >= 344) {
                    EnterState(BossState::Disappear);
                    spriteName = "spr_huang_xiaoming_disappear";
                }
                break;
            }
            case BossState::Skill2: {
                if (jumpTimes_ == 0) {
                    ++subTimer_;
                    if (subTimer_ <= 139) {
                        spriteName = "spr_huang_xiaoming_skill_2_ready";
                    } else if (subTimer_ <= 244) {
                        spriteName = "spr_huang_xiaoming_skill_2";
                    } else if (subTimer_ <= 256) {
                        spriteName = "spr_huang_xiaoming_disappear";
                    } else {
                        drawAlpha = 0.0f;
                    }
                    if (subTimer_ == 184) {
                        const GridCoord gc = world.WorldToGrid(x, y);
                        ApplyColdJokeFreeze(world, gc.col - 1, gc.row);
                        BattleEventBus::Instance().EmitVfx("spr_xiaoming_ice",
                                                           x - 120.0f, y - 30.0f, 1.8f, 270);
                        BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.8f);
                    }
                    if (subTimer_ == 377) {
                        subTimer_ = 0;
                        jumpTimes_ = 1;
                        const int rows = std::max(1, world.GetRows());
                        const int cols = std::max(1, world.GetCols());
                        const int row = (changeStyle_ == 0) ? std::min(1, rows - 1)
                                                            : std::min(5, rows - 1);
                        const int col = std::min(3, cols - 1);
                        const WorldPos p = world.GridToWorld(col, row);
                        x = p.x - 90.0f;
                        y = p.y + 30.0f;
                        drawAlpha = 1.0f;
                        spriteName = "spr_huang_xiaoming_appear";
                    }
                } else if (jumpTimes_ == 1) {
                    ++subTimer_;
                    if (subTimer_ <= 23) {
                        drawAlpha = 1.0f;
                        spriteName = "spr_huang_xiaoming_appear";
                    } else if (subTimer_ <= 163) {
                        spriteName = "spr_huang_xiaoming_skill_2_ready";
                    } else {
                        spriteName = "spr_huang_xiaoming_skill_2";
                    }
                    if (subTimer_ == 208) {
                        const GridCoord gc = world.WorldToGrid(x, y);
                        ApplyColdJokeFreeze(world, gc.col - 1, gc.row);
                        BattleEventBus::Instance().EmitVfx("spr_xiaoming_ice",
                                                           x - 120.0f, y - 30.0f, 1.8f, 270);
                        BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.8f);
                    }
                    if (subTimer_ == 269) {
                        subTimer_ = 0;
                        jumpTimes_ = 2;
                    }
                }
                if (jumpTimes_ >= 2) {
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    drawAlpha = 1.0f;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_huang_xiaoming_disappear";
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = "spr_huang_xiaoming_skill_3";
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    int tc = 3;
                    int tr = 4;
                    if (changeStyle_ == 0) {
                        tc = std::min(3, cols - 1);
                        tr = std::min(4, rows - 1);
                    } else {
                        tc = std::min(3, cols - 1);
                        tr = std::min(2, rows - 1);
                    }
                    const WorldPos p = world.GridToWorld(tc, tr);
                    xMove_ = (p.x - x) / 240.0f;
                    yMove_ = (p.y + 30.0f - y) / 240.0f;
                }
                if (t == 241) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int tc = std::min(5, cols - 1);
                    const int tr = (changeStyle_ == 0) ? std::min(2, rows - 1)
                                                       : std::min(4, rows - 1);
                    const WorldPos p = world.GridToWorld(tc, tr);
                    xMove_ = (p.x - x) / 120.0f;
                    yMove_ = (p.y + 30.0f - y) / 120.0f;
                }
                if (t == 361) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int tc = std::min(1, cols - 1);
                    const int tr = (changeStyle_ == 0) ? 0 : std::min(6, rows - 1);
                    const WorldPos p = world.GridToWorld(tc, tr);
                    xMove_ = (p.x - x) / 240.0f;
                    yMove_ = (p.y + 30.0f - y) / 240.0f;
                }
                x += xMove_;
                y += yMove_;
                const GridCoord gc = world.WorldToGrid(x, y);
                if (world.IsInsideGrid(gc.col, gc.row)) {
                    EraseCellCardsByBoss(world, gc.col, gc.row);
                }
                if (t >= 600) {
                    xMove_ = 0.0f;
                    yMove_ = 0.0f;
                    jumpTimes_ = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_huang_xiaoming_disappear";
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_huang_xiaoming_disappear";
                if (t == 11) {
                    drawAlpha = 0.0f;
                }
                if (t >= 180) {
                    if (skillPos_ >= static_cast<int>(skillGroup_.size())) {
                        ChooseSkillGroup(world);
                        skillPos_ = 0;
                    }
                    skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
                    changeStyle_ = world.NextRandomInt(0, 1);
                    PlaceForCurrentSkill(world);
                    drawAlpha = 1.0f;
                    spriteName = "spr_huang_xiaoming_appear";
                    EnterState(BossState::Appear);
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                }
                break;
            }
            default:
                break;
        }
    }

private:
    std::vector<int> skillGroup_;
    int skillPos_ = 0;
    int skillChoose_ = 0;
    int changeStyle_ = 0;
    int jumpTimes_ = 0;
    int subTimer_ = 0;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
};

// ============================================================================
// Sub-entity: angelababy_diamond
// ============================================================================
class AngelababyDiamond final : public EnemyBase {
public:
    AngelababyDiamond() {
        enemyId = "angelababy_diamond";
        hp = 10000.0f;
        maxHp = 10000.0f;
        moveSpeed = 0.0f;
        ashProof = true;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Land;
        spriteName = "spr_angelababy_diamond";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "angelababy_diamond";
        hp = 10000.0f;
        maxHp = 10000.0f;
        moveSpeed = 0.0f;
        ashProof = true;
        specialAsh = true;
        canUseLadder = false;
        spriteName = "spr_angelababy_diamond";
        phase_ = 0;
        phaseTimer_ = 0;
        lifeTimer_ = 0;
        terrainClaimed_ = false;
        restored_ = false;
        claimedCol_ = -1;
        claimedRow_ = -1;
        originalTerrain_ = TerrainType::Normal;
        groundY_ = world.GridToWorld(0, ClampI(gridRow, 0, std::max(0, world.GetRows() - 1))).y + 15.0f;
        drawAlpha = 1.0f;
        state = EnemyState::Appear;
    }

    void RestoreTerrain(BattleWorld& world) {
        if (terrainClaimed_ && !restored_) {
            restored_ = true;
            if (GridCell* cell = world.GetCellMutable(claimedCol_, claimedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = originalTerrain_;
                }
            }
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (hp <= 0.0f) {
            RestoreTerrain(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (state != EnemyState::Appear && phase_ == 0) {
            phase_ = 1;
            phaseTimer_ = 0;
        }
        if (!terrainClaimed_ && state != EnemyState::Appear) {
            const GridCoord gc = world.WorldToGrid(x, y);
            const int col = gc.valid ? gc.col : gridCol;
            const int row = gc.valid ? gc.row : gridRow;
            if (world.IsInsideGrid(col, row)) {
                if (GridCell* cell = world.GetCellMutable(col, row)) {
                    if (cell->terrain != TerrainType::Blocked) {
                        originalTerrain_ = cell->terrain;
                        cell->terrain = TerrainType::Blocked;
                        claimedCol_ = col;
                        claimedRow_ = row;
                        terrainClaimed_ = true;
                    }
                }
                gridCol = col;
                gridRow = row;
            }
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            RestoreTerrain(world);
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++lifeTimer_;
        ++phaseTimer_;
        if (lifeTimer_ >= 2400) {
            RestoreTerrain(world);
            hp = 0.0f;
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        if (phase_ == 0) {
            state = EnemyState::Appear;
            x -= 3.0f;
            y = std::min(y + 15.0f, groundY_);
            if (phaseTimer_ >= 10) {
                const GridCoord gc = world.WorldToGrid(x, y);
                gridCol = gc.col;
                gridRow = gc.row;
                if (world.IsInsideGrid(gc.col, gc.row)) {
                    EraseCellCardsByBoss(world, gc.col, gc.row);
                    if (!terrainClaimed_) {
                        if (GridCell* cell = world.GetCellMutable(gc.col, gc.row)) {
                            if (cell->terrain != TerrainType::Blocked) {
                                originalTerrain_ = cell->terrain;
                                cell->terrain = TerrainType::Blocked;
                                claimedCol_ = gc.col;
                                claimedRow_ = gc.row;
                                terrainClaimed_ = true;
                            }
                        }
                    }
                }
                BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
                phase_ = 1;
                phaseTimer_ = 0;
                state = EnemyState::Idle;
            }
        } else {
            if (phase_ == 1 && phaseTimer_ >= 50) {
                phase_ = 2;
                phaseTimer_ = 0;
            }
            const GridCoord gc = world.WorldToGrid(x, y);
            if (gc.valid) {
                gridCol = gc.col;
                gridRow = gc.row;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    int phase_ = 0;
    int phaseTimer_ = 0;
    int lifeTimer_ = 0;
    float groundY_ = 0.0f;
    int claimedCol_ = -1;
    int claimedRow_ = -1;
    TerrainType originalTerrain_ = TerrainType::Normal;
    bool terrainClaimed_ = false;
    bool restored_ = false;
};

// ============================================================================
// 14. angelababy (60,000 HP)
// ============================================================================
class AngelababyBoss final : public BossA2Base {
public:
    AngelababyBoss()
        : BossA2Base("angelababy", 60000.0f, "spr_angelababy_appear") {}

protected:
    struct StarProj {
        int row = 0;
        int age = 0;
    };
    struct TargetWarn {
        int col = 0;
        int row = 0;
        int age = 0;
    };
    struct SummonProj {
        int col = 0;
        int row = 0;
        int age = 0;
    };

    void InitBoss(BattleWorld& world) override {
        skillPos_ = 0;
        ChooseSkillGroup(world);
        skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
        changeStyle_ = world.NextRandomInt(0, 1);
        PlaceForInitial(world);
        drawAlpha = 1.0f;
        spriteName = "spr_angelababy_appear";
        feature = TargetFeature::Land;
        EnterState(BossState::Appear);
        jumpTimes_ = 0;
        subTimer_ = 0;
        moving_ = false;
        yMove_ = 0.0f;
        xMove_ = 0.0f;
        yMove2_ = 0.0f;
        stars_.clear();
        targets_.clear();
        summons_.clear();
        targetCoords_.clear();
        s3Mode_ = 0;
    }

    void ChooseSkillGroup(BattleWorld& world) {
        const int which = world.NextRandomInt(0, 1);
        if (which == 0) {
            skillGroup_ = {0, 0, 1, 2};
        } else {
            skillGroup_ = {0, 1, 1, 2};
        }
        ShuffleInts(world, skillGroup_);
    }

    void PlaceForInitial(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        int row = world.NextRandomInt(0, rows - 1);
        if (skillChoose_ == 0) {
            row = (changeStyle_ == 0) ? 0 : std::min(1, rows - 1);
        }
        const WorldPos p = world.GridToWorld(cols, row);
        x = p.x - 90.0f;
        y = p.y + 30.0f;
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                feature = TargetFeature::Land;
                spriteName = "spr_angelababy_appear";
                if (t >= 40) {
                    timer = 0;
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    moving_ = false;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                    }
                }
                break;
            }
            case BossState::Idle: {
                feature = TargetFeature::Land;
                spriteName = "spr_angelababy_idle";
                if (t >= 180) {
                    EnterState(BossState::Launch);
                    feature = TargetFeature::Air;
                    spriteName = "spr_angelababy_idle";
                }
                break;
            }
            case BossState::Launch: {
                feature = TargetFeature::Air;
                const int rows = std::max(1, world.GetRows());
                const int cols = std::max(1, world.GetCols());
                int nextSkill = skillChoose_;
                for (int guard = 0; guard < 100; ++guard) {
                    const int cand = world.NextRandomInt(0, 2);
                    if (cand != skillChoose_) {
                        nextSkill = cand;
                        break;
                    }
                }
                skillChoose_ = nextSkill;
                changeStyle_ = world.NextRandomInt(0, 1);
                int row = world.NextRandomInt(0, rows - 1);
                if (skillChoose_ == 0) {
                    row = (changeStyle_ == 0) ? 0 : std::min(1, rows - 1);
                }
                const WorldPos p = world.GridToWorld(cols, row);
                targetX_ = p.x - 90.0f;
                targetY_ = p.y + 30.0f;
                xMove_ = (targetX_ - x) / 180.0f;
                yMove2_ = (targetY_ - y) / 180.0f;
                timer = 0;
                EnterState(BossState::Move);
                break;
            }
            case BossState::Move: {
                feature = TargetFeature::Air;
                spriteName = (xMove_ <= 0.0f) ? "spr_angelababy_move_forward"
                                              : "spr_angelababy_move_backward";
                x += xMove_;
                y += yMove2_;
                if (t >= 180) {
                    timer = 0;
                    feature = TargetFeature::Land;
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    moving_ = false;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                        jumpTimes_ = 0;
                        subTimer_ = 0;
                        s3Mode_ = 0;
                        targetCoords_.clear();
                    }
                }
                break;
            }
            case BossState::Drop: {
                feature = TargetFeature::Air;
                spriteName = "spr_angelababy_idle";
                if (t >= 74) {
                    timer = 0;
                    EnterState(BossState::Idle);
                }
                break;
            }
            case BossState::Skill1: {
                if (!moving_) {
                    feature = TargetFeature::Land;
                    spriteName = "spr_angelababy_skill_1";
                    ++subTimer_;
                    if (subTimer_ == 32) {
                        const GridCoord gc = world.WorldToGrid(x, y);
                        const int row = ClampI(gc.row, 0, std::max(0, world.GetRows() - 1));
                        StarProj s;
                        s.row = row;
                        stars_.push_back(s);
                        BattleEventBus::Instance().EmitVfx("spr_angelababy_star",
                                                           x - 250.0f, y - 150.0f,
                                                           1.8f, 140);
                        BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.7f);
                    }
                    if (subTimer_ >= 59) {
                        const int threshold = (changeStyle_ == 0) ? 4 : 3;
                        if (jumpTimes_ < threshold) {
                            ++jumpTimes_;
                            if (jumpTimes_ >= threshold) {
                                timer = 0;
                                jumpTimes_ = 0;
                                subTimer_ = 0;
                                moving_ = false;
                                feature = TargetFeature::Land;
                                EnterState(BossState::Idle);
                                spriteName = "spr_angelababy_idle";
                            } else {
                                subTimer_ = 0;
                                moving_ = true;
                                yMove_ = (2.0f * kGridCellSizeY) / 120.0f;
                                y += yMove_;
                            }
                        } else {
                            timer = 0;
                            jumpTimes_ = 0;
                            subTimer_ = 0;
                            moving_ = false;
                            feature = TargetFeature::Land;
                            EnterState(BossState::Idle);
                            spriteName = "spr_angelababy_idle";
                        }
                    }
                } else {
                    feature = TargetFeature::Air;
                    spriteName = "spr_angelababy_idle";
                    ++subTimer_;
                    y += yMove_;
                    if (subTimer_ >= 120) {
                        subTimer_ = 0;
                        moving_ = false;
                    }
                }
                break;
            }
            case BossState::Skill2: {
                feature = TargetFeature::Land;
                spriteName = "spr_angelababy_skill_2";
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    targetCoords_ = PickUniqueCells(world, 3, 0, std::min(6, cols - 1),
                                                    0, rows - 1);
                    jumpTimes_ = 0;
                }
                if ((t == 170 || t == 175 || t == 180) && jumpTimes_ <= 2 &&
                    jumpTimes_ < static_cast<int>(targetCoords_.size())) {
                    const CellCoord cc = targetCoords_[static_cast<size_t>(jumpTimes_)];
                    TargetWarn w;
                    w.col = cc.col;
                    w.row = cc.row;
                    w.age = 0;
                    targets_.push_back(w);
                    const WorldPos p = world.GridToWorld(cc.col, cc.row);
                    BattleEventBus::Instance().EmitVfx("spr_angelababy_target",
                                                       p.x, p.y + 15.0f, 1.8f, 50);
                    ++jumpTimes_;
                }
                if (t >= 229) {
                    timer = 0;
                    jumpTimes_ = 0;
                    spriteName = "spr_angelababy_idle";
                    EnterState(BossState::Idle);
                }
                break;
            }
            case BossState::Skill3: {
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    targetCoords_ = PickUniqueCells(world, 4, std::min(2, cols - 1),
                                                    std::min(5, cols - 1), 0, rows - 1);
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    s3Mode_ = 0;
                    if (!targetCoords_.empty()) {
                        const CellCoord cc = targetCoords_[0];
                        const WorldPos p = world.GridToWorld(cc.col, cc.row);
                        targetX_ = p.x;
                        targetY_ = p.y + 30.0f;
                        xMove_ = (targetX_ - x) / 120.0f;
                        yMove2_ = (targetY_ - y) / 120.0f;
                        jumpTimes_ = 1;
                    }
                }
                if (t < 69) {
                    feature = TargetFeature::Land;
                    spriteName = "spr_angelababy_skill_3_ready";
                } else {
                    ++subTimer_;
                    if (s3Mode_ == 0) {
                        feature = TargetFeature::Air;
                        spriteName = (xMove_ <= 0.0f) ? "spr_angelababy_move_forward"
                                                      : "spr_angelababy_move_backward";
                        x += xMove_;
                        y += yMove2_;
                        if (subTimer_ >= 120) {
                            subTimer_ = 0;
                            s3Mode_ = 1;
                        }
                    } else {
                        feature = TargetFeature::Land;
                        spriteName = "spr_angelababy_skill_3";
                        if (subTimer_ == 32) {
                            const GridCoord gc = world.WorldToGrid(x, y);
                            SummonProj s;
                            s.col = gc.col - 1;
                            s.row = gc.row;
                            s.age = 0;
                            summons_.push_back(s);
                            BattleEventBus::Instance().EmitVfx("spr_angelababy_summon",
                                                               x - 100.0f, y - 15.0f,
                                                               1.8f, 110);
                            BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.75f);
                        }
                        if (subTimer_ >= 119) {
                            if (jumpTimes_ < static_cast<int>(targetCoords_.size())) {
                                const CellCoord cc = targetCoords_[static_cast<size_t>(jumpTimes_)];
                                const WorldPos p = world.GridToWorld(cc.col, cc.row);
                                targetX_ = p.x;
                                targetY_ = p.y + 30.0f;
                                xMove_ = (targetX_ - x) / 120.0f;
                                yMove2_ = (targetY_ - y) / 120.0f;
                                ++jumpTimes_;
                                subTimer_ = 0;
                                s3Mode_ = 0;
                            } else {
                                jumpTimes_ = 0;
                                subTimer_ = 0;
                                s3Mode_ = 0;
                                moving_ = false;
                                feature = TargetFeature::Land;
                                spriteName = "spr_angelababy_idle";
                                EnterState(BossState::Idle);
                            }
                        }
                    }
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_angelababy_appear";
                if (t >= 40) {
                    drawAlpha = 0.0f;
                }
                if (t >= 120) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int row = world.NextRandomInt(0, rows - 1);
                    skillChoose_ = world.NextRandomInt(0, 2);
                    changeStyle_ = world.NextRandomInt(0, 1);
                    int finalRow = row;
                    if (skillChoose_ == 0) {
                        finalRow = (changeStyle_ == 0) ? 0 : std::min(1, rows - 1);
                    }
                    const WorldPos p = world.GridToWorld(cols, finalRow);
                    x = p.x - 90.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    spriteName = "spr_angelababy_idle";
                    feature = TargetFeature::Land;
                    EnterState(BossState::Idle);
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        for (size_t i = 0; i < stars_.size();) {
            StarProj& s = stars_[i];
            ++s.age;
            if (s.age == 1 || s.age == 49 || s.age == 119) {
                int eraseCol = 0;
                if (s.age == 1) {
                    eraseCol = 6;
                } else if (s.age == 49) {
                    eraseCol = 3;
                } else {
                    eraseCol = 0;
                }
                if (eraseCol >= 0 && eraseCol < cols) {
                    EraseCellCardsByBoss(world, eraseCol, s.row);
                }
            }
            if (s.age >= 140) {
                stars_.erase(stars_.begin() + static_cast<long>(i));
            } else {
                const WorldPos sp = world.GridToWorld(ClampI(4, 0, cols - 1), ClampI(s.row, 0, rows - 1));
                TransientProjectileVisual vis{};
                vis.spriteName = "spr_angelababy_star";
                vis.frame = std::min(27, s.age / 5);
                vis.x = sp.x;
                vis.y = sp.y + 22.0f;
                vis.gridRow = s.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
        for (size_t i = 0; i < targets_.size();) {
            TargetWarn& w = targets_[i];
            ++w.age;
            if (w.age >= 29) {
                const WorldPos p = world.GridToWorld(w.col, w.row);
                EnemyBase* d = SpawnEnemyExact(world, "angelababy_diamond", w.row,
                                               p.x + 30.0f, p.y + 15.0f - 150.0f);
                if (d != nullptr) {
                    d->hp = 10000.0f;
                    d->maxHp = 10000.0f;
                    d->moveSpeed = 0.0f;
                    d->ashProof = true;
                    d->specialAsh = true;
                    d->feature = TargetFeature::Land;
                    d->spriteName = "spr_angelababy_diamond";
                    d->gridRow = w.row;
                }
                targets_.erase(targets_.begin() + static_cast<long>(i));
            } else {
                const WorldPos wp = world.GridToWorld(ClampI(w.col, 0, cols - 1), ClampI(w.row, 0, rows - 1));
                TransientProjectileVisual vis{};
                vis.spriteName = "spr_angelababy_target";
                vis.frame = std::min(9, w.age / 3);
                vis.x = wp.x;
                vis.y = wp.y + 22.0f;
                vis.gridRow = w.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
        for (size_t i = 0; i < summons_.size();) {
            SummonProj& s = summons_[i];
            ++s.age;
            if (s.age == 64) {
                const int c = ClampI(s.col, 0, cols - 1);
                const int r = ClampI(s.row, 0, rows - 1);
                if (world.IsInsideGrid(c, r)) {
                    EraseCellCardsByBoss(world, c, r);
                }
                const GridCell* cell = world.GetCell(c, r);
                const WorldPos p = world.GridToWorld(c, r);
                const bool isWater = (cell != nullptr && cell->terrain == TerrainType::Water);
                if (isWater) {
                    EnemyBase* mob = SpawnEnemyExact(world, "egg_tropical_fish_mouse", r,
                                                     p.x, p.y);
                    if (mob != nullptr) {
                        mob->hp = 1320.0f;
                        mob->maxHp = 1320.0f;
                        mob->gridRow = r;
                    }
                } else {
                    EnemyBase* mob = SpawnEnemyExact(world, "machine_iron_pan_mouse", r,
                                                     p.x, p.y);
                    if (mob != nullptr) {
                        mob->gridRow = r;
                    }
                }
                BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.8f);
            }
            if (s.age >= 109) {
                summons_.erase(summons_.begin() + static_cast<long>(i));
            } else {
                const WorldPos sp = world.GridToWorld(ClampI(s.col, 0, cols - 1), ClampI(s.row, 0, rows - 1));
                TransientProjectileVisual vis{};
                vis.spriteName = "spr_angelababy_summon";
                vis.frame = std::min(21, s.age / 5);
                vis.x = sp.x;
                vis.y = sp.y + 22.0f;
                vis.gridRow = s.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        stars_.clear();
        targets_.clear();
        summons_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<int> skillGroup_;
    std::vector<StarProj> stars_;
    std::vector<TargetWarn> targets_;
    std::vector<SummonProj> summons_;
    std::vector<CellCoord> targetCoords_;
    int skillPos_ = 0;
    int skillChoose_ = 0;
    int changeStyle_ = 0;
    int jumpTimes_ = 0;
    int subTimer_ = 0;
    bool moving_ = false;
    int s3Mode_ = 0;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
    float yMove2_ = 0.0f;
    float targetX_ = 0.0f;
    float targetY_ = 0.0f;
};

// ============================================================================
// Sub-entity: mouse_train_1_body
// ============================================================================
class MouseTrain1Body final : public EnemyBase {
public:
    MouseTrain1Body() {
        enemyId = "mouse_train_1_body";
        isBoss = true;
        giantType = true;
        ashProof = true;
        hp = 200000.0f;
        maxHp = 200000.0f;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        spriteName = "spr_mouse_train_1_body_idle";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "mouse_train_1_body";
        isBoss = true;
        giantType = true;
        ashProof = true;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 200000.0f;
            maxHp = 200000.0f;
        }
        spriteName = "spr_mouse_train_1_body_idle";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        ClearBossControl(*this);
        if (iceTimer > 0) {
            --iceTimer;
        }
        isSlowdown = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            hp = 0.0f;
            alive = false;
            return;
        }
        EnemyBase* head = FindAliveEnemyById(world, parentId_);
        if (head == nullptr || head->enemyId != "mouse_train_1") {
            alive = false;
            return;
        }
        hp = maxHp;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!alive || amount <= 0.0f) {
            return 0.0f;
        }
        EnemyBase* head = FindAliveEnemyById(world, parentId_);
        if (head == nullptr || head->enemyId != "mouse_train_1") {
            alive = false;
            return 0.0f;
        }
        flashValue = 150.0f;
        const float dealt = head->OnTakeDamage(world, amount, type);
        hp = maxHp;
        return dealt;
    }

    EntityId parentId_ = kInvalidEntityId;
};

// ============================================================================
// 15. mouse_train_1 (200,000 HP)
// ============================================================================
class MouseTrain1Boss final : public BossA2Base {
public:
    MouseTrain1Boss()
        : BossA2Base("mouse_train_1", 200000.0f, "spr_mouse_train_1_head_idle") {}

protected:
    struct BodyLink1 {
        EntityId id = kInvalidEntityId;
        float offsetY = 0.0f;
        bool follow = true;
    };
    struct Bullet1 {
        uint32_t uid = 0u;
        int age = 0;
        float x = 0.0f;
        float y = 0.0f;
        int row = 0;
    };

    void InitBoss(BattleWorld& world) override {
        skillChoose_ = world.NextRandomInt(0, 1);
        changeStyle_ = world.NextRandomInt(0, 1);
        moveTime_ = 250;
        waitTime_ = 120;
        isReversed_ = false;
        bodies_.clear();
        bullets_.clear();
        PlaceForEncounter(world);
    }

    void ClearBodies(BattleWorld& world) {
        for (const BodyLink1& link : bodies_) {
            EnemyBase* b = world.FindEnemy(link.id);
            if (b != nullptr) {
                b->hp = 0.0f;
                b->alive = false;
                if (b->enemyId == "mouse_train_1_body") {
                    static_cast<MouseTrain1Body*>(b)->parentId_ = kInvalidEntityId;
                }
            }
        }
        bodies_.clear();
    }

    void SpawnBodies(BattleWorld& world, int amount, int dir) {
        for (int i = 0; i < amount; ++i) {
            const float offsetY = (dir == 0)
                                      ? (228.0f * static_cast<float>(i + 1))
                                      : (-228.0f * static_cast<float>(i + 1));
            const float bx = x;
            const float by = y + offsetY;
            const GridCoord gc = world.WorldToGrid(bx, by);
            const int row = ClampI(gc.row, 0, std::max(0, world.GetRows() - 1));
            EnemyBase* b = SpawnEnemyExact(world, "mouse_train_1_body", row, bx, by);
            if (b == nullptr) {
                continue;
            }
            b->hp = maxHp;
            b->maxHp = maxHp;
            b->ashProof = true;
            b->moveSpeed = 0.0f;
            b->specialAsh = false;
            b->spriteName = "spr_mouse_train_1_body_idle";
            b->drawAlpha = 1.0f;
            b->gridRow = row;
            if (b->enemyId == "mouse_train_1_body") {
                static_cast<MouseTrain1Body*>(b)->parentId_ = id;
            }
            BodyLink1 link;
            link.id = b->id;
            link.offsetY = offsetY;
            link.follow = true;
            bodies_.push_back(link);
        }
    }

    void PlaceForEncounter(BattleWorld& world) {
        ClearBodies(world);
        const int cols = std::max(1, world.GetCols());
        isReversed_ = false;
        moveTime_ = 250;
        if (skillChoose_ == 0) {
            const WorldPos p = world.GridToWorld(cols, 9);
            x = p.x - 90.0f;
            y = p.y + 30.0f;
            if (changeStyle_ == 0) {
                y -= (kGridCellSizeY - 15.0f);
            } else {
                y -= (kGridCellSizeY * 2.0f - 15.0f);
            }
            SpawnBodies(world, 4, 0);
        } else if (changeStyle_ == 0) {
            const WorldPos p = world.GridToWorld(5, -3);
            x = p.x - 90.0f;
            y = p.y + 30.0f + (kGridCellSizeY * 0.5f + 15.0f);
            SpawnBodies(world, 4, 1);
        } else {
            const WorldPos p = world.GridToWorld(7, 9);
            x = p.x - 90.0f;
            y = p.y + 30.0f - (kGridCellSizeY - 15.0f);
            moveTime_ = 250 + static_cast<int>(std::lround(2.0f * kGridCellSizeY / 4.0f));
            SpawnBodies(world, 4, 0);
        }
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
        spriteName = "spr_mouse_train_1_head_idle";
        EnterState(BossState::Appear);
    }

    void SyncBodies(BattleWorld& world, float deltaY, bool moveAll) {
        for (BodyLink1& link : bodies_) {
            EnemyBase* b = world.FindEnemy(link.id);
            if (b == nullptr || !b->alive) {
                continue;
            }
            if (b->enemyId != "mouse_train_1_body") {
                continue;
            }
            MouseTrain1Body* body = static_cast<MouseTrain1Body*>(b);
            if (link.follow) {
                b->x = x;
                b->y = y + link.offsetY;
            } else if (moveAll) {
                b->y += deltaY;
            }
            b->drawAlpha = drawAlpha;
            if (bossState == BossState::Skill1) {
                b->spriteName = "spr_mouse_train_1_body_skill_1";
            } else if (bossState == BossState::Skill2) {
                b->spriteName = (changeStyle_ == 0) ? "spr_mouse_train_1_body_skill_4"
                                                    : "spr_mouse_train_1_body_skill_2";
            } else {
                b->spriteName = "spr_mouse_train_1_body_idle";
            }
            body->hp = body->maxHp;
        }
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_mouse_train_1_head_idle";
                const bool down = (skillChoose_ == 1 && changeStyle_ == 0) ||
                                  (skillChoose_ == 1 && changeStyle_ == 1 && isReversed_);
                if (down) {
                    y += 4.0f;
                } else {
                    y -= 4.0f;
                }
                SyncBodies(world, 0.0f, false);
                if (t >= moveTime_) {
                    if (skillChoose_ == 1 && changeStyle_ == 1 && !isReversed_) {
                        for (BodyLink1& link : bodies_) {
                            link.follow = false;
                        }
                        timer = 0;
                        moveTime_ = 250;
                        isReversed_ = true;
                        const WorldPos p = world.GridToWorld(2, -3);
                        x = p.x - 90.0f;
                        y = p.y + 30.0f + (kGridCellSizeY * 0.5f + 15.0f);
                        SpawnBodies(world, 4, 1);
                        SyncBodies(world, 0.0f, false);
                    } else {
                        isReversed_ = false;
                        timer = 0;
                        for (BodyLink1& link : bodies_) {
                            link.follow = false;
                        }
                        EnterState(BossState::Idle);
                        spriteName = "spr_mouse_train_1_head_idle";
                    }
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_mouse_train_1_head_idle";
                SyncBodies(world, 0.0f, false);
                if (t >= waitTime_) {
                    for (BodyLink1& link : bodies_) {
                        link.follow = false;
                    }
                    timer = 0;
                    jumpTimes_ = 0;
                    EnterState(skillChoose_ == 0 ? BossState::Skill1 : BossState::Skill2);
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_mouse_train_1_head_idle";
                SyncBodies(world, 0.0f, false);
                if (t == 132) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int col = std::min(8, cols - 1);
                    const int startRow = (changeStyle_ == 0) ? 1 : 0;
                    for (int r = startRow; r < rows; r += 2) {
                        const WorldPos p = world.GridToWorld(col, r);
                        Bullet1 b;
                        b.x = p.x - 80.0f;
                        b.y = p.y - 35.0f;
                        b.row = r;
                        bullets_.push_back(b);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_lobster_cannon", 0.85f);
                }
                if (t >= 209) {
                    timer = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_mouse_train_1_head_idle";
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_mouse_train_1_head_idle";
                SyncBodies(world, 0.0f, false);
                if (t == 77) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    if (changeStyle_ == 0) {
                        for (int r = 0; r < rows; r += 2) {
                            const WorldPos lpos = world.GridToWorld(std::min(3, cols - 1), r);
                            const WorldPos rpos = world.GridToWorld(std::min(5, cols - 1), r);
                            EnemyBase* left = SpawnEnemyExact(world, "machine_iron_pan_mouse", r,
                                                              lpos.x + 25.0f, lpos.y);
                            if (left != nullptr) {
                                left->gridRow = r;
                            }
                            SpawnRev(world, r, rpos.x - 25.0f, rpos.y);
                        }
                    } else {
                        for (int r = 0; r < rows; r += 2) {
                            const WorldPos rpos = world.GridToWorld(std::min(2, cols - 1), r);
                            SpawnRev(world, r, rpos.x - 25.0f, rpos.y);
                        }
                        for (int r = 1; r < rows; r += 2) {
                            const WorldPos lpos = world.GridToWorld(std::min(5, cols - 1), r);
                            EnemyBase* left = SpawnEnemyExact(world, "machine_iron_pan_mouse", r,
                                                              lpos.x + 25.0f, lpos.y);
                            if (left != nullptr) {
                                left->gridRow = r;
                            }
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.8f);
                }
                if (t >= 134) {
                    timer = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_mouse_train_1_head_idle";
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_mouse_train_1_head_idle";
                const float delta = (skillChoose_ == 1) ? 4.0f : -4.0f;
                y += delta;
                SyncBodies(world, delta, true);
                if (t == 250) {
                    drawAlpha = 0.0f;
                }
                if (t >= 430) {
                    ClearBodies(world);
                    int nextStyle = world.NextRandomInt(0, 1);
                    int nextSkill = 1 - skillChoose_;
                    for (int guard = 0; guard < 100; ++guard) {
                        const int cand = world.NextRandomInt(0, 1);
                        if (cand != skillChoose_) {
                            nextSkill = cand;
                            break;
                        }
                    }
                    skillChoose_ = nextSkill;
                    changeStyle_ = nextStyle;
                    PlaceForEncounter(world);
                }
                break;
            }
            default:
                break;
        }
    }

    void SpawnRev(BattleWorld& world, int row, float sx, float sy) {
        EnemyBase* rev = SpawnEnemyExact(world, "machine_iron_pan_mouse_rev", row, sx, sy);
        if (rev == nullptr) {
            return;
        }
        rev->gridRow = row;
        rev->moveSpeed = 0.30f;
        rev->drawScaleX = -1.0f;
    }

    void StepBossProjectiles(BattleWorld& world) override {
        for (size_t i = 0; i < bullets_.size();) {
            Bullet1& b = bullets_[i];
            b.x -= 8.0f;
            bool hit = false;
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (c == nullptr || IsBossCardExempt(*c)) {
                    continue;
                }
                if (c->gridRow != b.row) {
                    continue;
                }
                if (std::fabs(b.x - c->x) <= 50.0f) {
                    EraseCellCardsByBoss(world, c->gridCol, c->gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_mouse_train_1_bullet_effect",
                                                       b.x, b.y, 1.6f, 70);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
                    hit = true;
                    break;
                }
            }
            if (hit || b.x < -200.0f) {
                bullets_.erase(bullets_.begin() + static_cast<long>(i));
            } else {
                if (b.uid == 0u) b.uid = SpriteAnimSystem::AllocTransientProjectileKey();
                ++b.age;
                TransientProjectileVisual vis{};
                vis.trackKey = b.uid;
                vis.spriteName = "spr_mouse_train_1_bullet";
                vis.frame = (b.age / 5) % 4;
                vis.x = b.x;
                vis.y = b.y;
                vis.gridRow = b.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        ClearBodies(world);
        bullets_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<BodyLink1> bodies_;
    std::vector<Bullet1> bullets_;
    int skillChoose_ = 0;
    int changeStyle_ = 0;
    int moveTime_ = 250;
    int waitTime_ = 120;
    int jumpTimes_ = 0;
    bool isReversed_ = false;
};

// ============================================================================
// Sub-entity: machine_iron_pan_mouse_rev
// ============================================================================
class MachineIronPanMouseRev final : public EnemyBase {
public:
    MachineIronPanMouseRev() {
        enemyId = "machine_iron_pan_mouse_rev";
        // Upstream obj_machine_iron_pan_mouse: total 1320 HP, helmet phase 1050 HP,
        // helmet sprite spr_machine_iron_pan_mouse_helmet, bare spr_machine_iron_pan_mouse.
        hp = 270.0f;
        maxHp = 270.0f;
        helmetHp = 1050.0f;
        helmetMaxHp = 1050.0f;
        moveSpeed = 0.30f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 52.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        drawScaleX = -1.0f;
        spriteName = "spr_machine_iron_pan_mouse_helmet";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "machine_iron_pan_mouse_rev";
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 270.0f;
            maxHp = 270.0f;
            helmetHp = 1050.0f;
            helmetMaxHp = 1050.0f;
            moveSpeed = 0.30f;
            atk = 10.0f;
            atkCycle = 36;
            attackRange = 52.0f;
            ashProof = false;
            feature = TargetFeature::Land;
        }
        drawScaleX = -1.0f;
        spriteName = (helmetHp > 0.0f) ? "spr_machine_iron_pan_mouse_helmet"
                                       : "spr_machine_iron_pan_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        spriteName = (helmetHp > 0.0f) ? "spr_machine_iron_pan_mouse_helmet"
                                       : "spr_machine_iron_pan_mouse";
        if (TickStatusAndControlled(*this)) {
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        CardBase* target = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow || c->layer == CardLayer::Floating) {
                continue;
            }
            if (c->x >= x && c->x <= x + 52.0f) {
                if (target == nullptr || c->x < target->x) {
                    target = c;
                }
            }
        }
        if (target != nullptr) {
            state = EnemyState::Attack;
            ++attackTimer;
            const int cycle = std::max(1, isSlowdown ? atkCycle * 2 : atkCycle);
            if (attackTimer >= cycle) {
                attackTimer = 0;
                if (!target->invincible && target->cardId != "cotton_candy") {
                    target->OnDamaged(world, atk);
                }
            }
        } else {
            state = EnemyState::Normal;
            attackTimer = 0;
            x += moveSpeed * moveSpeedModify;
            if (x > 2100.0f || x <= kSafeLeftX) {
                alive = false;
            }
        }
    }
};

// ============================================================================
// Sub-entity: captain_rainbow
// ============================================================================
class CaptainRainbow final : public EnemyBase {
public:
    CaptainRainbow() {
        enemyId = "captain_rainbow";
        hp = 5000.0f;
        maxHp = 5000.0f;
        feature = TargetFeature::Air;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        spriteName = "spr_captain_america_mouse_rainbow";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "captain_rainbow";
        hp = 5000.0f;
        maxHp = 5000.0f;
        feature = TargetFeature::Air;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        spriteName = "spr_captain_america_mouse_rainbow";
        phase_ = 0;
        phaseTimer_ = 0;
        drawAlpha = 1.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        ++phaseTimer_;
        if (phase_ == 0) {
            if (phaseTimer_ >= 355) {
                const int rows = std::max(1, world.GetRows());
                const int cols = std::max(1, world.GetCols());
                const int c = ClampI(gridCol, 0, cols - 1);
                const int r = ClampI(gridRow, 0, rows - 1);
                const WorldPos p = world.GridToWorld(c, r);
                EnemyBase* soldier = SpawnEnemyExact(world, "soldier_mouse", r,
                                                     p.x + 10.0f, p.y);
                if (soldier != nullptr) {
                    soldier->gridRow = r;
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.8f);
                phase_ = 1;
                phaseTimer_ = 0;
                drawAlpha = 1.0f;
            }
        } else {
            drawAlpha = std::max(0.0f, 1.0f - static_cast<float>(phaseTimer_) / 30.0f);
            if (phaseTimer_ >= 30) {
                alive = false;
            }
        }
    }

private:
    int phase_ = 0;
    int phaseTimer_ = 0;
};

// ============================================================================
// 16. captain_america_mouse (90,000 HP)
// ============================================================================
class CaptainAmericaMouseBoss final : public BossA2Base {
public:
    CaptainAmericaMouseBoss()
        : BossA2Base("captain_america_mouse", 90000.0f,
                     "spr_captain_america_mouse_appear1") {}

protected:
    struct ShieldProj {
        uint32_t uid = 0u;
        int age = 0;
        float x = 0.0f;
        float y = 0.0f;
        int phase = 0;
    };

    void InitBoss(BattleWorld& world) override {
        skillGroup_ = {0, 1, 2, 1};
        skillPos_ = 0;
        skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
        changeStyle_ = world.NextRandomInt(0, 1);
        PlaceForCurrentSkill(world);
        drawAlpha = 1.0f;
        spriteName = "spr_captain_america_mouse_appear1";
        EnterState(BossState::Appear);
        jumpTimes_ = 0;
        subTimer_ = 0;
        shields_.clear();
        targetCoords_.clear();
    }

    void PlaceForCurrentSkill(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        int row = 3;
        if (skillChoose_ == 2) {
            row = world.NextRandomInt(0, rows - 1);
        } else if (skillChoose_ == 0) {
            row = rows - 1;
        } else {
            row = std::min(3, rows - 1);
        }
        const WorldPos p = world.GridToWorld(cols, row);
        x = p.x - 90.0f;
        y = p.y + 30.0f;
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                spriteName = "spr_captain_america_mouse_appear1";
                if (t >= 55) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_captain_america_mouse_idle";
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_captain_america_mouse_idle";
                if (t >= 120) {
                    timer = 0;
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                        targetCoords_.clear();
                        cycleTimer_ = 0;
                    }
                }
                break;
            }
            case BossState::Skill1: {
                if (t <= 139) {
                    spriteName = "spr_captain_america_mouse_skill_1_ready";
                } else if (t <= 194) {
                    spriteName = "spr_captain_america_mouse_disappear2";
                } else if (t <= 249) {
                    spriteName = "spr_captain_america_mouse_appear2";
                } else if (t <= 399) {
                    spriteName = "spr_captain_america_mouse_skill_1_idle";
                } else if (t <= 429) {
                    spriteName = "spr_captain_america_mouse_skill_1_return";
                } else {
                    drawAlpha = 0.0f;
                }
                if (t == 117) {
                    ShieldProj s;
                    s.x = x - 90.0f;
                    s.y = y - 15.0f;
                    s.phase = 0;
                    shields_.push_back(s);
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.8f);
                }
                if (t == 194) {
                    const int cols = std::max(1, world.GetCols());
                    const WorldPos p = world.GridToWorld(cols, 0);
                    x = p.x - 90.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                }
                if (t >= 429) {
                    timer = 0;
                    drawAlpha = 1.0f;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_captain_america_mouse_disappear1";
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_captain_america_mouse_skill_2";
                if (t == 49) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int c = std::min(8, cols - 1);
                    const int r1 = std::min(1, rows - 1);
                    const int r2 = std::max(0, rows - 2);
                    const WorldPos p1 = world.GridToWorld(c, r1);
                    EnemyBase* a1 = SpawnEnemyExact(world, "aircraft_carrier", r1, p1.x, p1.y);
                    if (a1 != nullptr) {
                        a1->gridRow = r1;
                    }
                    const WorldPos p2 = world.GridToWorld(c, r2);
                    EnemyBase* a2 = SpawnEnemyExact(world, "aircraft_carrier", r2, p2.x, p2.y);
                    if (a2 != nullptr) {
                        a2->gridRow = r2;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.85f);
                }
                if ((t == 50 || t == 95 || t == 140 || t == 185 || t == 230) &&
                    jumpTimes_ < 5) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int r = ClampI(5 - jumpTimes_, 0, rows - 1);
                    const int c = std::min(6, cols - 1);
                    const WorldPos p = world.GridToWorld(c, r);
                    EnemyBase* rb = SpawnEnemyExact(world, "captain_rainbow", r, p.x, p.y);
                    if (rb != nullptr) {
                        rb->hp = 5000.0f;
                        rb->maxHp = 5000.0f;
                        rb->feature = TargetFeature::Air;
                        rb->ashProof = true;
                        rb->specialAsh = true;
                        rb->moveSpeed = 0.0f;
                        rb->spriteName = "spr_captain_america_mouse_rainbow";
                        rb->gridRow = r;
                    }
                    ++jumpTimes_;
                }
                if (t >= 269) {
                    timer = 0;
                    jumpTimes_ = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_captain_america_mouse_disappear1";
                    drawAlpha = 1.0f;
                }
                break;
            }
            case BossState::Skill3: {
                const int cyc = ((t - 1) % 335) + 1;
                if (cyc <= 54) {
                    spriteName = "spr_captain_america_mouse_disappear1";
                } else if (cyc <= 109) {
                    spriteName = "spr_captain_america_mouse_appear1";
                } else if (cyc <= 214) {
                    spriteName = "spr_captain_america_mouse_skill_3";
                } else {
                    spriteName = "spr_captain_america_mouse_idle";
                }
                drawAlpha = 1.0f;
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    targetCoords_ = PickUniqueCells(world, 3, std::min(2, cols - 1),
                                                    std::min(6, cols - 1), 0, rows - 1);
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    cycleTimer_ = 0;
                }
                ++subTimer_;
                ++cycleTimer_;
                if (t % 335 == 55 && jumpTimes_ < 3 &&
                    jumpTimes_ < static_cast<int>(targetCoords_.size())) {
                    const CellCoord cc = targetCoords_[static_cast<size_t>(jumpTimes_)];
                    const WorldPos p = world.GridToWorld(cc.col, cc.row);
                    x = p.x;
                    y = p.y + 30.0f;
                    ++jumpTimes_;
                }
                if (t % 335 == 0) {
                    subTimer_ = 0;
                    cycleTimer_ = 0;
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
                }
                if (t % 335 == 167) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    EraseCellCardsByBoss(world, gc.col - 2, gc.row);
                    EraseCellCardsByBoss(world, gc.col - 1, gc.row);
                    BattleEventBus::Instance().EmitVfx("spr_captain_america_mouse_effect",
                                                       x - 140.0f, y - 180.0f, 2.0f, 20);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (t >= 3 * 335 - 1) {
                    timer = 0;
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                    cycleTimer_ = 0;
                    EnterState(BossState::Disappear);
                    spriteName = "spr_captain_america_mouse_disappear1";
                    drawAlpha = 1.0f;
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_captain_america_mouse_disappear1";
                if (t == 54) {
                    drawAlpha = 0.0f;
                }
                if (t >= 180) {
                    if (skillPos_ >= static_cast<int>(skillGroup_.size())) {
                        skillPos_ = 0;
                    }
                    skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
                    changeStyle_ = world.NextRandomInt(0, 1);
                    PlaceForCurrentSkill(world);
                    drawAlpha = 1.0f;
                    spriteName = "spr_captain_america_mouse_appear1";
                    EnterState(BossState::Appear);
                    jumpTimes_ = 0;
                    subTimer_ = 0;
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        const float startX = world.GridToWorld(0, 0).x;
        const float topY = world.GridToWorld(0, 0).y;
        const int cols = std::max(1, world.GetCols());
        const float endX = world.GridToWorld(std::min(7, cols - 1), 0).x + 50.0f;
        for (size_t i = 0; i < shields_.size();) {
            ShieldProj& s = shields_[i];
            if (s.phase == 0) {
                s.x -= 8.0f;
                if (s.x <= startX) {
                    s.x = startX;
                    s.phase = 1;
                }
            } else if (s.phase == 1) {
                s.y -= 8.0f;
                if (s.y <= topY) {
                    s.y = topY;
                    s.phase = 2;
                }
            } else {
                s.x += 8.0f;
                if (s.x >= endX) {
                    const GridCoord gc = world.WorldToGrid(s.x, s.y);
                    EraseCellCardsByBoss(world, gc.col, gc.row);
                    shields_.erase(shields_.begin() + static_cast<long>(i));
                    continue;
                }
            }
            const GridCoord gc = world.WorldToGrid(s.x, s.y);
            if (world.IsInsideGrid(gc.col, gc.row)) {
                EraseCellCardsByBoss(world, gc.col, gc.row);
            }
            if (s.uid == 0u) s.uid = SpriteAnimSystem::AllocTransientProjectileKey();
            ++s.age;
            TransientProjectileVisual vis{};
            vis.trackKey = s.uid;
            vis.spriteName = "spr_captain_america_mouse_shield";
            vis.frame = (s.age / 5) % 18;
            vis.x = s.x;
            vis.y = s.y;
            vis.gridRow = std::max(0, gc.row);
            SpriteAnimSystem::SubmitTransientProjectile(vis);
            ++i;
        }
    }

    void OnDie(BattleWorld& world) override {
        shields_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<ShieldProj> shields_;
    std::vector<CellCoord> targetCoords_;
    std::vector<int> skillGroup_;
    int skillPos_ = 0;
    int skillChoose_ = 0;
    int changeStyle_ = 0;
    int jumpTimes_ = 0;
    int subTimer_ = 0;
    int cycleTimer_ = 0;
};

// ============================================================================
// Sub-entity: iron_man (Hulkbuster armor)
// ============================================================================
class IronManArmor final : public EnemyBase {
public:
    IronManArmor() {
        enemyId = "iron_man";
        hp = 90000.0f;
        maxHp = 90000.0f;
        feature = TargetFeature::Air;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        spriteName = "spr_iron_man_mouse_skill_2_iron";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "iron_man";
        hp = 90000.0f;
        maxHp = 90000.0f;
        feature = TargetFeature::Air;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        spriteName = "spr_iron_man_mouse_skill_2_iron";
        erasePos_.clear();
        jumpTimes_ = 0;
        timer = 0;
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int rowHiLo = std::max(0, rows - 1);
        const int colLo = std::min(1, cols - 1);
        const int colHi = std::max(cols - 2, 0);
        CellCoord e0;
        e0.row = std::min(1, rows - 1);
        e0.col = world.NextRandomInt(0, colLo);
        CellCoord e1;
        e1.row = (rows > 3) ? world.NextRandomInt(3, rowHiLo) : world.NextRandomInt(0, rowHiLo);
        e1.col = std::min(3, cols - 1);
        CellCoord e2;
        e2.row = std::min(1, rows - 1);
        e2.col = world.NextRandomInt(colHi, std::min(8, cols - 1));
        CellCoord e3;
        e3.row = (rows > 3) ? world.NextRandomInt(3, rowHiLo) : world.NextRandomInt(0, rowHiLo);
        e3.col = std::min(5, cols - 1);
        erasePos_ = {e0, e1, e2, e3};
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        ClearBossControl(*this);
        if (iceTimer > 0) {
            --iceTimer;
        }
        isSlowdown = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        EnemyBase* head = FindAliveEnemyById(world, parentId_);
        if (head == nullptr || head->enemyId != "iron_man_mouse") {
            alive = false;
            return;
        }
        hp = maxHp;
        const int t = ++timer;
        if (t == 287 || t == 437 || t == 602 || t == 772) {
            if (jumpTimes_ < static_cast<int>(erasePos_.size())) {
                const CellCoord cc = erasePos_[static_cast<size_t>(jumpTimes_)];
                EraseCellCardsByBoss(world, cc.col, cc.row);
                const WorldPos p = world.GridToWorld(cc.col, cc.row);
                BattleEventBus::Instance().EmitVfx("spr_iron_man_mouse_laser",
                                                   p.x, p.y - 30.0f, 1.8f, 65);
                BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
                ++jumpTimes_;
            }
        }
        if (t >= 919) {
            alive = false;
            hp = 0.0f;
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!alive || amount <= 0.0f) {
            return 0.0f;
        }
        EnemyBase* head = FindAliveEnemyById(world, parentId_);
        if (head == nullptr || head->enemyId != "iron_man_mouse") {
            alive = false;
            hp = 0.0f;
            return 0.0f;
        }
        flashValue = 150.0f;
        const float dealt = head->OnTakeDamage(world, amount, type);
        hp = maxHp;
        return dealt;
    }

    EntityId parentId_ = kInvalidEntityId;

private:
    std::vector<CellCoord> erasePos_;
    int jumpTimes_ = 0;
};

// ============================================================================
// 17. iron_man_mouse (90,000 HP)
// ============================================================================
class IronManMouseBoss final : public BossA2Base {
public:
    IronManMouseBoss()
        : BossA2Base("iron_man_mouse", 90000.0f, "spr_iron_man_mouse_drop") {}

protected:
    struct IronMissile {
        uint32_t uid = 0u;
        int age = 0;
        float x = 0.0f;
        float y = 0.0f;
        int col = 0;
        int row = 0;
        int phase = 0;
    };

    void InitBoss(BattleWorld& world) override {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(cols, row);
        x = p.x - 90.0f;
        y = p.y + 30.0f;
        gridRow = row;
        gridCol = cols;
        feature = TargetFeature::Land;
        drawAlpha = 1.0f;
        spriteName = "spr_iron_man_mouse_drop";
        skillGroup_ = {0, 1};
        ShuffleInts(world, skillGroup_);
        skillPos_ = 0;
        appearDone_ = false;
        skillChoose_ = 0;
        waitTime_ = 0;
        jumpTimes_ = 0;
        xMove_ = 0.0f;
        yMove_ = 0.0f;
        ironManId_ = kInvalidEntityId;
        missiles_.clear();
        targetCoords_.clear();
        EnterState(BossState::Appear);
    }

    void PickLaunchSkill(BattleWorld& world) {
        if (!appearDone_) {
            appearDone_ = true;
            if (skillPos_ >= static_cast<int>(skillGroup_.size())) {
                skillGroup_ = {0, 1};
                ShuffleInts(world, skillGroup_);
                skillPos_ = 0;
            }
        } else if (skillPos_ >= static_cast<int>(skillGroup_.size())) {
            skillGroup_ = {0, 1, 1, 2};
            ShuffleInts(world, skillGroup_);
            skillPos_ = 0;
        }
        skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
    }

    void StepBoss(BattleWorld& world) override {
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                feature = TargetFeature::Land;
                spriteName = "spr_iron_man_mouse_drop";
                if (t >= 74) {
                    timer = 0;
                    EnterState(BossState::Idle);
                    spriteName = "spr_iron_man_mouse_idle";
                }
                break;
            }
            case BossState::Idle: {
                feature = TargetFeature::Land;
                spriteName = "spr_iron_man_mouse_idle";
                if (t >= waitTime_) {
                    timer = 0;
                    waitTime_ = 120;
                    EnterState(BossState::Launch);
                    feature = TargetFeature::Air;
                    spriteName = "spr_iron_man_mouse_launch";
                }
                break;
            }
            case BossState::Launch: {
                feature = TargetFeature::Air;
                spriteName = "spr_iron_man_mouse_launch";
                if (t == 49) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    PickLaunchSkill(world);
                    float tx = 0.0f;
                    float ty = 0.0f;
                    if (skillChoose_ == 0) {
                        const int r = rows - 1;
                        const int c = std::min(7, cols - 1);
                        const WorldPos p = world.GridToWorld(c, r);
                        tx = p.x;
                        ty = p.y + 30.0f;
                    } else if (skillChoose_ == 2) {
                        const int r = (rows > 1) ? world.NextRandomInt(1, rows - 1) : 0;
                        const WorldPos p = world.GridToWorld(cols, r);
                        tx = p.x - 90.0f;
                        ty = p.y + 30.0f;
                    } else {
                        const int r = std::min(3, rows - 1);
                        const WorldPos p = world.GridToWorld(cols, r);
                        tx = p.x - 90.0f;
                        ty = p.y + 30.0f;
                    }
                    xMove_ = (tx - x) / 180.0f;
                    yMove_ = (ty - y) / 180.0f;
                    timer = 0;
                    EnterState(BossState::Move);
                }
                break;
            }
            case BossState::Move: {
                feature = TargetFeature::Air;
                spriteName = "spr_iron_man_mouse_move";
                x += xMove_;
                y += yMove_;
                if (t >= 180) {
                    timer = 0;
                    EnterState(BossState::Drop);
                }
                break;
            }
            case BossState::Drop: {
                feature = TargetFeature::Air;
                spriteName = "spr_iron_man_mouse_drop";
                if (t >= 74) {
                    timer = 0;
                    jumpTimes_ = 0;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                    }
                }
                break;
            }
            case BossState::Skill1: {
                feature = TargetFeature::Air;
                const int rows = std::max(1, world.GetRows());
                const int cols = std::max(1, world.GetCols());
                if (t <= 99) {
                    spriteName = "spr_iron_man_mouse_skill_1_ready";
                } else if (t <= 280) {
                    spriteName = "spr_iron_man_mouse_skill_1";
                    y -= 6.0f;
                } else if (t <= 460) {
                    spriteName = "spr_iron_man_mouse_skill_1";
                    y += 6.0f;
                } else {
                    spriteName = "spr_iron_man_mouse_drop";
                }
                const int col6 = std::min(6, cols - 1);
                const int col3 = std::min(3, cols - 1);
                const int col4 = std::min(4, cols - 1);
                if (t >= 100 && t <= 280 && jumpTimes_ < rows) {
                    if ((t - 100) % 20 == 1) {
                        const int r = (rows - 1) - jumpTimes_;
                        if (r >= 0) {
                            EraseCellCardsByBoss(world, col6, r);
                            const WorldPos p = world.GridToWorld(col6, r);
                            BattleEventBus::Instance().EmitVfx("spr_iron_man_mouse_effect",
                                                               p.x, p.y - 30.0f, 1.8f, 30);
                            BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
                        }
                        ++jumpTimes_;
                    }
                }
                if (t == 280) {
                    x = world.GridToWorld(col4, 0).x;
                    jumpTimes_ = 0;
                }
                if (t >= 315 && t <= 460 && jumpTimes_ < rows) {
                    if ((t - 315) % 20 == 1) {
                        const int r = jumpTimes_;
                        if (r >= 0 && r < rows) {
                            EraseCellCardsByBoss(world, col3, r);
                            const WorldPos p = world.GridToWorld(col3, r);
                            BattleEventBus::Instance().EmitVfx("spr_iron_man_mouse_effect",
                                                               p.x, p.y - 30.0f, 1.8f, 30);
                            BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
                        }
                        ++jumpTimes_;
                    }
                }
                if (t >= 534) {
                    timer = 0;
                    jumpTimes_ = 0;
                    feature = TargetFeature::Land;
                    EnterState(BossState::Idle);
                    spriteName = "spr_iron_man_mouse_idle";
                }
                break;
            }
            case BossState::Skill2: {
                feature = TargetFeature::Land;
                if (t <= 234) {
                    spriteName = "spr_iron_man_mouse_skill_2_ready";
                } else if (t <= 1154) {
                    spriteName = "spr_iron_man_mouse_skill_2_human";
                } else {
                    spriteName = "spr_iron_man_mouse_skill_2_return";
                }
                if (t == 235) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const GridCoord gc = world.WorldToGrid(x, y);
                    const int r = ClampI(gc.row, 0, rows - 1);
                    const int c = std::min(4, cols - 1);
                    const WorldPos p = world.GridToWorld(c, r);
                    EnemyBase* armor = SpawnEnemyExact(world, "iron_man", r,
                                                       p.x, p.y + 30.0f);
                    if (armor != nullptr) {
                        armor->hp = maxHp;
                        armor->maxHp = maxHp;
                        armor->feature = TargetFeature::Air;
                        armor->ashProof = true;
                        armor->specialAsh = true;
                        armor->moveSpeed = 0.0f;
                        armor->spriteName = "spr_iron_man_mouse_skill_2_iron";
                        armor->gridRow = r;
                        if (armor->enemyId == "iron_man") {
                            static_cast<IronManArmor*>(armor)->parentId_ = id;
                        }
                        ironManId_ = armor->id;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.85f);
                }
                if (t >= 1304) {
                    timer = 0;
                    jumpTimes_ = 0;
                    feature = TargetFeature::Land;
                    EnterState(BossState::Idle);
                    spriteName = "spr_iron_man_mouse_idle";
                }
                break;
            }
            case BossState::Skill3: {
                feature = TargetFeature::Land;
                if (t <= 114) {
                    spriteName = "spr_iron_man_mouse_skill_3_ready";
                } else if (t <= 189) {
                    spriteName = "spr_iron_man_mouse_skill_3";
                } else {
                    spriteName = "spr_iron_man_mouse_skill_3_return";
                }
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    targetCoords_ = PickUniqueCells(world, 3, std::min(1, cols - 1),
                                                    std::min(7, cols - 1),
                                                    std::min(1, rows - 1),
                                                    std::max(0, std::min(rows - 2, rows - 1)));
                    jumpTimes_ = 0;
                }
                if (t == 85) {
                    for (const CellCoord& cc : targetCoords_) {
                        const WorldPos p = world.GridToWorld(cc.col, cc.row);
                        BattleEventBus::Instance().EmitVfx("spr_angelababy_target",
                                                           p.x, p.y + 15.0f, 1.8f, 50);
                    }
                }
                if (t >= 115 && t <= 190 && jumpTimes_ < 3 &&
                    jumpTimes_ < static_cast<int>(targetCoords_.size())) {
                    if ((t - 115) % 25 == 21) {
                        const CellCoord cc = targetCoords_[static_cast<size_t>(jumpTimes_)];
                        IronMissile m;
                        m.x = x + 35.0f;
                        m.y = y - 420.0f;
                        m.col = cc.col;
                        m.row = cc.row;
                        m.phase = 0;
                        missiles_.push_back(m);
                        ++jumpTimes_;
                        BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.75f);
                    }
                }
                if (t >= 234) {
                    timer = 0;
                    jumpTimes_ = 0;
                    feature = TargetFeature::Land;
                    EnterState(BossState::Idle);
                    spriteName = "spr_iron_man_mouse_idle";
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        for (size_t i = 0; i < missiles_.size();) {
            IronMissile& m = missiles_[i];
            if (m.uid == 0u) m.uid = SpriteAnimSystem::AllocTransientProjectileKey();
            ++m.age;
            if (m.phase == 0) {
                m.y -= 15.0f;
                if (m.y <= -200.0f) {
                    const WorldPos tp = world.GridToWorld(m.col, m.row);
                    m.x = tp.x;
                    m.y = tp.y - 1200.0f;
                    m.phase = 1;
                }
                TransientProjectileVisual vis{};
                vis.trackKey = m.uid;
                vis.spriteName = "spr_iron_man_mouse_bullet";
                vis.frame = ((m.phase == 0) ? 0 : 4) + ((m.age / 5) % 4);
                vis.x = m.x;
                vis.y = m.y;
                vis.gridRow = m.row;
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            } else {
                const WorldPos tp = world.GridToWorld(m.col, m.row);
                m.y += 15.0f;
                if (m.y >= tp.y) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        for (int dr = -1; dr <= 1; ++dr) {
                            EraseCellCardsByBoss(world, m.col + dc, m.row + dr);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_iron_man_mouse_bullet_effect",
                                                       tp.x, tp.y - 8.0f, 2.0f, 45);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                    missiles_.erase(missiles_.begin() + static_cast<long>(i));
                } else {
                    TransientProjectileVisual vis{};
                    vis.trackKey = m.uid;
                    vis.spriteName = "spr_iron_man_mouse_bullet";
                    vis.frame = 4 + ((m.age / 5) % 4);
                    vis.x = m.x;
                    vis.y = m.y;
                    vis.gridRow = m.row;
                    SpriteAnimSystem::SubmitTransientProjectile(vis);
                    ++i;
                }
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        EnemyBase* armor = FindAliveEnemyById(world, ironManId_);
        if (armor != nullptr && armor->enemyId == "iron_man") {
            armor->hp = 0.0f;
            armor->alive = false;
            static_cast<IronManArmor*>(armor)->parentId_ = kInvalidEntityId;
        }
        ironManId_ = kInvalidEntityId;
        missiles_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<IronMissile> missiles_;
    std::vector<CellCoord> targetCoords_;
    std::vector<int> skillGroup_;
    int skillPos_ = 0;
    bool appearDone_ = false;
    int skillChoose_ = 0;
    int waitTime_ = 0;
    int jumpTimes_ = 0;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
    EntityId ironManId_ = kInvalidEntityId;
};

// ============================================================================
// Sub-entity: mouse_train_2_body
// ============================================================================
class MouseTrain2Boss;

class MouseTrain2Body final : public EnemyBase {
public:
    MouseTrain2Body() {
        enemyId = "mouse_train_2_body";
        isBoss = true;
        giantType = true;
        ashProof = true;
        hp = 200000.0f;
        maxHp = 200000.0f;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        spriteName = "spr_mouse_train_2_body_idle1";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "mouse_train_2_body";
        isBoss = true;
        giantType = true;
        ashProof = true;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 200000.0f;
            maxHp = 200000.0f;
        }
        spriteName = "spr_mouse_train_2_body_idle1";
    }

    void OnStep(BattleWorld& world) override;

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override;

    EntityId parentId_ = kInvalidEntityId;
    int carIndex_ = 0;
    int dir_ = 0;
    bool turretStyle_ = false;
};

// ============================================================================
// 18. mouse_train_2 (200,000 HP)
// ============================================================================
class MouseTrain2Boss final : public BossA2Base {
public:
    MouseTrain2Boss()
        : BossA2Base("mouse_train_2", 200000.0f, "spr_mouse_train_2_head_appear1") {}

    void AccumulateSkill1Damage(int carIdx, float dealt) {
        if (bossState == BossState::Skill1 && timer >= 50 && timer <= 230 &&
            carIdx >= 0 && carIdx < 8 && dealt > 0.0f) {
            skill1Damage_[static_cast<size_t>(carIdx)] += dealt;
        }
    }

protected:
    struct BodyLink2 {
        EntityId id = kInvalidEntityId;
        int carIndex = 0;
        int dir = 0;
        int order = 0;
        float offsetX = 0.0f;
        bool follow = true;
        bool retreat = false;
        bool turretStyle = false;
        int retreatFrames = 0;
    };
    struct Bullet2 {
        uint32_t uid = 0u;
        int age = 0;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        int kind = 0;
        int row = 0;
        int col = 0;
        bool dead = false;
    };

    void InitBoss(BattleWorld& world) override {
        skillGroup_ = {0, 1, 1, 2};
        ShuffleInts(world, skillGroup_);
        skillPos_ = 1;
        skillChoose_ = skillGroup_[0];
        changeStyle_ = world.NextRandomInt(0, 1);
        moveTime_ = 250;
        disappearTime_ = 180;
        skill2Times_ = 0;
        isReversed_ = false;
        trainDir_ = 0;
        jumpTimes_ = 0;
        appearOrder_ = 0;
        fogSpawned_ = false;
        for (int i = 0; i < 8; ++i) {
            skill1Damage_[static_cast<size_t>(i)] = 0.0f;
        }
        skill3TurretActive_ = false;
        skill3TurretTimer_ = 0;
        turretBodyId_ = kInvalidEntityId;
        bodies_.clear();
        bullets_.clear();
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
        feature = TargetFeature::Land;
        FinishAppearPlacement(world, true);
    }

    void FinishAppearPlacement(BattleWorld& world, bool initial) {
        (void)initial;
        const int cols = std::max(1, world.GetCols());
        const int rows = std::max(1, world.GetRows());
        if (skillChoose_ == 2) {
            const int row = std::min(3, rows - 1);
            const WorldPos p = world.GridToWorld(cols, row);
            x = p.x - 90.0f;
            y = p.y + 30.0f;
            moveTime_ = 215;
        } else {
            const WorldPos p = world.GridToWorld(cols, 0);
            x = p.x - 90.0f + 20.0f;
            y = p.y + 30.0f;
            moveTime_ = 250;
        }
        trainDir_ = 0;
        drawScaleX = 1.0f;
        drawAlpha = 1.0f;
        spriteName = "spr_mouse_train_2_head_appear1";
        EnterState(BossState::Appear);
    }

    void ClearBodies(BattleWorld& world) {
        for (BodyLink2& link : bodies_) {
            EnemyBase* b = world.FindEnemy(link.id);
            if (b != nullptr) {
                b->hp = 0.0f;
                b->alive = false;
                if (b->enemyId == "mouse_train_2_body") {
                    static_cast<MouseTrain2Body*>(b)->parentId_ = kInvalidEntityId;
                }
            }
        }
        bodies_.clear();
        turretBodyId_ = kInvalidEntityId;
        skill3TurretActive_ = false;
    }

    void SpawnBody(BattleWorld& world, int dir) {
        const int order = appearOrder_++;
        float offsetX = 0.0f;
        if (dir == 0) {
            offsetX = 210.0f * static_cast<float>(order + 1);
        } else {
            offsetX = -210.0f * static_cast<float>(order + 1);
        }
        const float bx = x + offsetX;
        const float by = y;
        const GridCoord gc = world.WorldToGrid(bx, by);
        const int row = ClampI(gc.row, 0, std::max(0, world.GetRows() - 1));
        EnemyBase* b = SpawnEnemyExact(world, "mouse_train_2_body", row, bx, by);
        if (b == nullptr) {
            return;
        }
        const int carIndex = static_cast<int>(bodies_.size());
        b->hp = maxHp;
        b->maxHp = maxHp;
        b->ashProof = true;
        b->moveSpeed = 0.0f;
        b->feature = TargetFeature::Land;
        b->drawScaleX = (dir == 1) ? -1.0f : 1.0f;
        b->drawAlpha = 1.0f;
        b->spriteName = "spr_mouse_train_2_body_idle1";
        b->gridRow = row;
        if (b->enemyId == "mouse_train_2_body") {
            MouseTrain2Body* body = static_cast<MouseTrain2Body*>(b);
            body->parentId_ = id;
            body->carIndex_ = carIndex;
            body->dir_ = dir;
            body->turretStyle_ = false;
        }
        BodyLink2 link;
        link.id = b->id;
        link.carIndex = carIndex;
        link.dir = dir;
        link.order = order;
        link.offsetX = offsetX;
        link.follow = true;
        link.retreat = false;
        link.retreatFrames = 0;
        bodies_.push_back(link);
    }

    void FreezeBodies() {
        for (BodyLink2& link : bodies_) {
            link.follow = false;
        }
    }

    void BeginRetreatAll(int mode) {
        for (BodyLink2& link : bodies_) {
            link.follow = false;
            link.retreat = true;
            if (mode == 0) {
                link.retreatFrames = 45 * (link.order + 2);
            } else if (mode == 1) {
                link.retreatFrames = 95;
            } else {
                link.retreatFrames = 180;
            }
        }
    }

    void SyncBodies(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        for (size_t i = 0; i < bodies_.size();) {
            BodyLink2& link = bodies_[i];
            EnemyBase* b = world.FindEnemy(link.id);
            if (b == nullptr || !b->alive || b->enemyId != "mouse_train_2_body") {
                bodies_.erase(bodies_.begin() + static_cast<long>(i));
                continue;
            }
            if (link.follow) {
                b->x = x + link.offsetX;
                b->y = y;
            }
            if (link.retreat && link.retreatFrames > 0) {
                if (link.dir == 0) {
                    b->x -= 4.0f;
                } else {
                    b->x += 4.0f;
                }
                --link.retreatFrames;
            }
            if (b->x <= kSafeLeftX) {
                b->x = kSafeLeftX;
                b->hp = 0.0f;
                b->alive = false;
                bodies_.erase(bodies_.begin() + static_cast<long>(i));
                continue;
            }
            b->drawScaleX = (link.dir == 1) ? -1.0f : 1.0f;
            b->drawAlpha = drawAlpha;
            const GridCoord bgc = world.WorldToGrid(b->x, b->y);
            const int br = ClampI(bgc.row, 0, rows - 1);
            const int bc = ClampI(bgc.col, 0, cols - 1);
            b->gridRow = br;
            b->gridCol = bc;
            b->hp = b->maxHp;
            if (link.id == turretBodyId_ && skill3TurretActive_) {
                b->spriteName = "spr_mouse_train_2_body_skill_3";
            } else if (bossState == BossState::Skill1) {
                b->spriteName = (br == 0) ? "spr_mouse_train_2_body_skill_1_2"
                                          : "spr_mouse_train_2_body_skill_1_1";
            } else if (bossState == BossState::Skill2) {
                if (br == 0) {
                    b->spriteName = "spr_mouse_train_2_body_skill_2_2";
                } else if (br == rows - 1) {
                    b->spriteName = "spr_mouse_train_2_body_skill_2_1";
                } else {
                    b->spriteName = "spr_mouse_train_2_body_skill_2_3";
                }
            } else if (bossState == BossState::Skill3 && link.id == turretBodyId_) {
                b->spriteName = "spr_mouse_train_2_body_skill_3";
            } else {
                b->spriteName = link.turretStyle ? "spr_mouse_train_2_body_idle2"
                                                 : "spr_mouse_train_2_body_idle1";
            }
            if (link.retreatFrames <= 0 && link.retreat) {
                b->hp = 0.0f;
                b->alive = false;
                bodies_.erase(bodies_.begin() + static_cast<long>(i));
                continue;
            }
            ++i;
        }
    }

    void UpdateTurret(BattleWorld& world) {
        if (!skill3TurretActive_) {
            return;
        }
        ++skill3TurretTimer_;
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        EnemyBase* body = world.FindEnemy(turretBodyId_);
        if (body == nullptr || !body->alive) {
            skill3TurretActive_ = false;
            return;
        }
        const float bx = body->x;
        const float by = body->y;
        const GridCoord bgc = world.WorldToGrid(bx, by);
        const int brow = ClampI(bgc.row, 0, rows - 1);
        const int bcol = ClampI(bgc.col, 0, cols - 1);
        auto spawnBullet = [this](float px, float py, float vx, float vy, int kind,
                                  int row, int col) {
            Bullet2 b;
            b.x = px;
            b.y = py;
            b.vx = vx;
            b.vy = vy;
            b.kind = kind;
            b.row = row;
            b.col = col;
            b.dead = false;
            bullets_.push_back(b);
        };
        const int tt = skill3TurretTimer_;
        if (tt == 137 || tt == 147) {
            spawnBullet(bx + 80.0f, by - 80.0f, 8.0f, 0.0f, 0, brow, bcol);
            spawnBullet(bx - 80.0f, by - 80.0f, -8.0f, 0.0f, 0, brow, bcol);
            spawnBullet(bx, by - 180.0f, 0.0f, -8.0f, 1, brow, bcol);
            spawnBullet(bx, by + 20.0f, 0.0f, 8.0f, 1, brow, bcol);
            BattleEventBus::Instance().EmitSfx("snd_shot", 0.8f);
        } else if (tt == 207 || tt == 217) {
            const float d = 8.0f * 0.70710678f;
            spawnBullet(bx + 80.0f, by - 180.0f, d, -d, 2, brow, bcol);
            spawnBullet(bx - 80.0f, by - 180.0f, -d, -d, 2, brow, bcol);
            spawnBullet(bx - 80.0f, by + 20.0f, -d, d, 2, brow, bcol);
            spawnBullet(bx + 80.0f, by + 20.0f, d, d, 2, brow, bcol);
            BattleEventBus::Instance().EmitSfx("snd_shot", 0.8f);
        }
        if (tt == 314) {
            for (BodyLink2& link : bodies_) {
                if (link.id == turretBodyId_) {
                    link.follow = false;
                    link.retreat = true;
                    link.dir = 0;
                    link.retreatFrames = 180;
                    break;
                }
            }
            skill3TurretActive_ = false;
        }
    }

    void StepBoss(BattleWorld& world) override {
        UpdateTurret(world);
        const int cols = std::max(1, world.GetCols());
        const int rows = std::max(1, world.GetRows());
        const int t = ++timer;
        switch (bossState) {
            case BossState::Appear: {
                if (t <= 45) {
                    spriteName = (trainDir_ == 0) ? "spr_mouse_train_2_head_appear1"
                                                  : "spr_mouse_train_2_head_appear2";
                } else {
                    spriteName = "spr_mouse_train_2_head_idle";
                }
                drawAlpha = 1.0f;
                if (trainDir_ == 0) {
                    x -= 4.0f;
                    if (x <= kSafeLeftX) {
                        x = kSafeLeftX;
                    }
                } else {
                    x += 4.0f;
                }
                if (t % 45 == 44) {
                    if (skillChoose_ == 0 && jumpTimes_ < 4) {
                        SpawnBody(world, trainDir_);
                        ++jumpTimes_;
                    } else if (skillChoose_ == 1 && jumpTimes_ < 4) {
                        SpawnBody(world, trainDir_);
                        ++jumpTimes_;
                    } else if (skillChoose_ == 2 && jumpTimes_ < 3) {
                        SpawnBody(world, 0);
                        if (jumpTimes_ == 1 && bodies_.size() >= 2) {
                            bodies_[1].turretStyle = true;
                            EnemyBase* b = world.FindEnemy(bodies_[1].id);
                            if (b != nullptr && b->enemyId == "mouse_train_2_body") {
                                static_cast<MouseTrain2Body*>(b)->turretStyle_ = true;
                            }
                        }
                        ++jumpTimes_;
                    }
                }
                SyncBodies(world);
                if (t >= moveTime_) {
                    if (skillChoose_ == 0 && !isReversed_) {
                        FreezeBodies();
                        timer = 0;
                        moveTime_ = 250;
                        const WorldPos p = world.GridToWorld(0, rows - 1);
                        x = p.x - 90.0f + 40.0f;
                        y = p.y + 30.0f;
                        isReversed_ = true;
                        trainDir_ = 1;
                        drawScaleX = -1.0f;
                        jumpTimes_ = 0;
                        appearOrder_ = 0;
                    } else if (skillChoose_ == 1 && skill2Times_ < 2) {
                        FreezeBodies();
                        timer = 0;
                        moveTime_ = 250;
                        if (skill2Times_ == 0) {
                            const WorldPos p = world.GridToWorld(0, rows - 1);
                            x = p.x - 90.0f + 20.0f;
                            y = p.y + 30.0f;
                            trainDir_ = 1;
                            isReversed_ = true;
                            skill2Times_ = 1;
                            drawScaleX = -1.0f;
                        } else {
                            const int row3 = std::min(3, rows - 1);
                            const WorldPos p = world.GridToWorld(cols + 1, row3);
                            x = p.x - 90.0f + 20.0f;
                            y = p.y + 30.0f;
                            trainDir_ = 0;
                            isReversed_ = false;
                            skill2Times_ = 2;
                            drawScaleX = 1.0f;
                        }
                        jumpTimes_ = 0;
                        appearOrder_ = 0;
                    } else {
                        skill2Times_ = 0;
                        isReversed_ = false;
                        timer = 0;
                        jumpTimes_ = 0;
                        FreezeBodies();
                        EnterState(BossState::Idle);
                        spriteName = "spr_mouse_train_2_head_idle";
                        SyncBodies(world);
                    }
                }
                break;
            }
            case BossState::Idle: {
                spriteName = "spr_mouse_train_2_head_idle";
                SyncBodies(world);
                if (t >= 120) {
                    timer = 0;
                    jumpTimes_ = 0;
                    if (skillChoose_ == 0) {
                        EnterState(BossState::Skill1);
                    } else if (skillChoose_ == 1) {
                        EnterState(BossState::Skill2);
                    } else {
                        EnterState(BossState::Skill3);
                    }
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_mouse_train_2_head_idle";
                SyncBodies(world);
                if (t == 232) {
                    for (int i = 0; i < 4; ++i) {
                        const float best = std::max(skill1Damage_[static_cast<size_t>(i)],
                                                    skill1Damage_[static_cast<size_t>(7 - i)]);
                        if (best < 0.01f * maxHp) {
                            const int col = 2 * i + 1;
                            const WorldPos p = world.GridToWorld(col, 0);
                            BattleEventBus::Instance().EmitVfx("spr_mouse_train_2_laser",
                                                               p.x, p.y + 90.0f, 1.8f, 170);
                        }
                    }
                }
                if (t == 322) {
                    for (int i = 0; i < 4; ++i) {
                        const float best = std::max(skill1Damage_[static_cast<size_t>(i)],
                                                    skill1Damage_[static_cast<size_t>(7 - i)]);
                        if (best < 0.01f * maxHp) {
                            const int col = 2 * i + 1;
                            const WorldPos p = world.GridToWorld(col, rows - 2);
                            BattleEventBus::Instance().EmitVfx("spr_mouse_train_2_laser_target",
                                                               p.x, p.y - 40.0f, 1.8f, 35);
                        }
                    }
                }
                if (t == 327) {
                    for (int i = 0; i < 4; ++i) {
                        const float best = std::max(skill1Damage_[static_cast<size_t>(i)],
                                                    skill1Damage_[static_cast<size_t>(7 - i)]);
                        if (best < 0.01f * maxHp) {
                            const int col = 2 * i + 1;
                            for (int r = 1; r < rows - 1; ++r) {
                                EraseCellCardsByBoss(world, col, r);
                            }
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
                }
                if (t >= 399) {
                    for (int i = 0; i < 8; ++i) {
                        skill1Damage_[static_cast<size_t>(i)] = 0.0f;
                    }
                    moveTime_ = 50;
                    jumpTimes_ = 0;
                    timer = 0;
                    EnterState(BossState::Disappear);
                    disappearTime_ = 300;
                    BeginRetreatAll(0);
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_mouse_train_2_head_idle";
                SyncBodies(world);
                if (t == 254) {
                    for (int i = 0; i < 3; ++i) {
                        const int col = 2 + i * 2;
                        if (col >= cols) {
                            continue;
                        }
                        for (int j = 0; j < 5; ++j) {
                            if (j == 2) {
                                continue;
                            }
                            const int row = j + 1;
                            if (row >= rows) {
                                continue;
                            }
                            const WorldPos p = world.GridToWorld(col, row);
                            EnemyBase* left = SpawnEnemyExact(world, "machine_iron_pan_mouse", row,
                                                              p.x - 25.0f, p.y);
                            if (left != nullptr) {
                                left->gridRow = row;
                            }
                        }
                    }
                    if (rows > 2) {
                        const WorldPos p = world.GridToWorld(0, 2);
                        SpawnEnemyExact(world, "machine_iron_pan_mouse_rev", 2,
                                        p.x + 25.0f, p.y);
                    }
                    if (rows > 4) {
                        const WorldPos p = world.GridToWorld(0, 4);
                        SpawnEnemyExact(world, "machine_iron_pan_mouse_rev", 4,
                                        p.x + 25.0f, p.y);
                    }
                    if (!fogSpawned_) {
                        for (int r = 0; r < rows; ++r) {
                            for (int c = 1; c < cols; ++c) {
                                world.SpawnMapObject("fog", c, r);
                            }
                        }
                        fogSpawned_ = true;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.9f);
                }
                if (t >= 314) {
                    moveTime_ = 50;
                    jumpTimes_ = 0;
                    timer = 0;
                    EnterState(BossState::Disappear);
                    disappearTime_ = 300;
                    BeginRetreatAll(0);
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = "spr_mouse_train_2_head_idle";
                if (t == 1) {
                    if (!bodies_.empty()) {
                        bodies_[0].follow = false;
                        bodies_[0].retreat = true;
                        bodies_[0].dir = 0;
                        bodies_[0].retreatFrames = 95;
                    }
                    if (bodies_.size() >= 2) {
                        turretBodyId_ = bodies_[1].id;
                        bodies_[1].follow = false;
                        bodies_[1].retreat = false;
                        bodies_[1].turretStyle = true;
                        EnemyBase* tb = world.FindEnemy(turretBodyId_);
                        if (tb != nullptr && tb->enemyId == "mouse_train_2_body") {
                            static_cast<MouseTrain2Body*>(tb)->turretStyle_ = true;
                            tb->spriteName = "spr_mouse_train_2_body_skill_3";
                        }
                        skill3TurretActive_ = true;
                        skill3TurretTimer_ = 1;
                    }
                    if (bodies_.size() >= 3) {
                        bodies_[2].follow = false;
                        bodies_[2].retreat = true;
                        bodies_[2].dir = 1;
                        bodies_[2].retreatFrames = 95;
                    }
                }
                SyncBodies(world);
                if (t >= 10) {
                    moveTime_ = 50;
                    jumpTimes_ = 0;
                    timer = 0;
                    EnterState(BossState::Disappear);
                    disappearTime_ = 660;
                }
                break;
            }
            case BossState::Disappear: {
                if (trainDir_ == 0) {
                    x -= 4.0f;
                    if (x <= kSafeLeftX) {
                        x = kSafeLeftX;
                        drawAlpha = 0.0f;
                    }
                } else {
                    x += 4.0f;
                }
                SyncBodies(world);
                if (t == moveTime_) {
                    drawAlpha = 0.0f;
                    trainDir_ = 0;
                }
                if (t >= moveTime_ + disappearTime_) {
                    ClearBodies(world);
                    if (skillPos_ >= static_cast<int>(skillGroup_.size())) {
                        skillGroup_ = {0, 1, 1, 2};
                        ShuffleInts(world, skillGroup_);
                        skillPos_ = 0;
                    }
                    skillChoose_ = skillGroup_[static_cast<size_t>(skillPos_++)];
                    changeStyle_ = world.NextRandomInt(0, 1);
                    skill2Times_ = 0;
                    isReversed_ = false;
                    jumpTimes_ = 0;
                    appearOrder_ = 0;
                    drawAlpha = 1.0f;
                    FinishAppearPlacement(world, false);
                }
                break;
            }
            default:
                break;
        }
    }

    void StepBossProjectiles(BattleWorld& world) override {
        for (size_t i = 0; i < bullets_.size();) {
            Bullet2& b = bullets_[i];
            b.x += b.vx;
            b.y += b.vy;
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                    continue;
                }
                if (c->layer == CardLayer::Floating || c->cardId == "cotton_candy") {
                    continue;
                }
                bool hit = false;
                if (b.kind == 0) {
                    hit = (c->gridRow == b.row && std::fabs(b.x - c->x) <= 50.0f);
                } else if (b.kind == 1) {
                    hit = (c->gridCol == b.col && std::fabs(b.y - c->y) <= 50.0f);
                } else {
                    hit = (std::fabs(b.x - c->x) <= 50.0f &&
                           std::fabs(b.y - c->y) <= 50.0f);
                }
                if (!hit) {
                    continue;
                }
                BattleEventBus::Instance().EmitVfx("spr_mouse_train_1_bullet_effect",
                                                   b.x, b.y - 35.0f, 1.6f, 70);
                BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
                if (c->cardId != "player" && !c->invincible) {
                    c->OnDamaged(world, 0.5f * c->maxHp);
                }
                b.dead = true;
                break;
            }
            const bool out = (b.x < -200.0f || b.x > 2200.0f ||
                              b.y < -200.0f || b.y > 1200.0f);
            if (b.dead || out) {
                bullets_.erase(bullets_.begin() + static_cast<long>(i));
            } else {
                if (b.uid == 0u) b.uid = SpriteAnimSystem::AllocTransientProjectileKey();
                ++b.age;
                TransientProjectileVisual vis{};
                vis.trackKey = b.uid;
                vis.spriteName = "spr_mouse_train_2_bullet";
                vis.frame = (b.age / 5) % 3;
                vis.x = b.x;
                vis.y = b.y;
                vis.gridRow = std::max(0, b.row);
                vis.rotationRad = std::atan2(b.vy, b.vx);
                SpriteAnimSystem::SubmitTransientProjectile(vis);
                ++i;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        ClearBodies(world);
        bullets_.clear();
        BossA2Base::OnDie(world);
    }

private:
    std::vector<BodyLink2> bodies_;
    std::vector<Bullet2> bullets_;
    std::vector<int> skillGroup_;
    float skill1Damage_[8] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    EntityId turretBodyId_ = kInvalidEntityId;
    int skillPos_ = 0;
    int skillChoose_ = 0;
    int changeStyle_ = 0;
    int moveTime_ = 250;
    int disappearTime_ = 180;
    int skill2Times_ = 0;
    int trainDir_ = 0;
    int jumpTimes_ = 0;
    int appearOrder_ = 0;
    int skill3TurretTimer_ = 0;
    bool isReversed_ = false;
    bool fogSpawned_ = false;
    bool skill3TurretActive_ = false;
};

void MouseTrain2Body::OnStep(BattleWorld& world) {
    if (!alive || world.IsPaused()) {
        return;
    }
    ClearBossControl(*this);
    if (iceTimer > 0) {
        --iceTimer;
    }
    isSlowdown = false;
    if (flashValue > 0.0f) {
        flashValue = std::max(0.0f, flashValue - 10.0f);
    }
    if (hp <= 0.0f) {
        hp = 0.0f;
        alive = false;
        return;
    }
    EnemyBase* head = FindAliveEnemyById(world, parentId_);
    if (head == nullptr || head->enemyId != "mouse_train_2") {
        alive = false;
        return;
    }
    hp = maxHp;
    if (x <= kSafeLeftX) {
        alive = false;
        hp = 0.0f;
        return;
    }
    const GridCoord gc = world.WorldToGrid(x, y);
    gridCol = gc.col;
    gridRow = gc.row;
}

float MouseTrain2Body::OnTakeDamage(BattleWorld& world, float amount, DamageType type) {
    if (!alive || amount <= 0.0f) {
        return 0.0f;
    }
    EnemyBase* head = FindAliveEnemyById(world, parentId_);
    if (head == nullptr || head->enemyId != "mouse_train_2") {
        alive = false;
        return 0.0f;
    }
    flashValue = 150.0f;
    const float dealt = head->OnTakeDamage(world, amount, type);
    hp = maxHp;
    if (dealt > 0.0f) {
        static_cast<MouseTrain2Boss*>(head)->AccumulateSkill1Damage(carIndex_, dealt);
    }
    return dealt;
}

} // namespace

// Static registrations (all 19 enemy entities).
FVM_REGISTER_ENEMY("lieutenant_buzz", LieutenantBuzzBoss);
FVM_REGISTER_ENEMY("irritable_jack", IrritableJackBoss);
FVM_REGISTER_ENEMY("hot_vajra", HotVajraBoss);
FVM_REGISTER_ENEMY("huang_xiaoming", HuangXiaomingBoss);
FVM_REGISTER_ENEMY("angelababy", AngelababyBoss);
FVM_REGISTER_ENEMY("mouse_train_1", MouseTrain1Boss);
FVM_REGISTER_ENEMY("captain_america_mouse", CaptainAmericaMouseBoss);
FVM_REGISTER_ENEMY("iron_man_mouse", IronManMouseBoss);
FVM_REGISTER_ENEMY("mouse_train_2", MouseTrain2Boss);
FVM_REGISTER_ENEMY("irritable_jack_fire_mouse", IrritableJackFireMouse);
FVM_REGISTER_ENEMY("irritable_jack_rock", IrritableJackRock);
FVM_REGISTER_ENEMY("hot_vajra_spike", HotVajraSpike);
FVM_REGISTER_ENEMY("xiaoming_text", XiaomingText);
FVM_REGISTER_ENEMY("angelababy_diamond", AngelababyDiamond);
FVM_REGISTER_ENEMY("mouse_train_1_body", MouseTrain1Body);
FVM_REGISTER_ENEMY("captain_rainbow", CaptainRainbow);
FVM_REGISTER_ENEMY("iron_man", IronManArmor);
FVM_REGISTER_ENEMY("mouse_train_2_body", MouseTrain2Body);
FVM_REGISTER_ENEMY("machine_iron_pan_mouse_rev", MachineIronPanMouseRev);

void RegisterPhase4BossesA2() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterEnemy("lieutenant_buzz", []() { return std::make_unique<LieutenantBuzzBoss>(); });
    reg.RegisterEnemy("irritable_jack", []() { return std::make_unique<IrritableJackBoss>(); });
    reg.RegisterEnemy("hot_vajra", []() { return std::make_unique<HotVajraBoss>(); });
    reg.RegisterEnemy("huang_xiaoming", []() { return std::make_unique<HuangXiaomingBoss>(); });
    reg.RegisterEnemy("angelababy", []() { return std::make_unique<AngelababyBoss>(); });
    reg.RegisterEnemy("mouse_train_1", []() { return std::make_unique<MouseTrain1Boss>(); });
    reg.RegisterEnemy("captain_america_mouse",
                      []() { return std::make_unique<CaptainAmericaMouseBoss>(); });
    reg.RegisterEnemy("iron_man_mouse", []() { return std::make_unique<IronManMouseBoss>(); });
    reg.RegisterEnemy("mouse_train_2", []() { return std::make_unique<MouseTrain2Boss>(); });
    reg.RegisterEnemy("irritable_jack_fire_mouse",
                      []() { return std::make_unique<IrritableJackFireMouse>(); });
    reg.RegisterEnemy("irritable_jack_rock",
                      []() { return std::make_unique<IrritableJackRock>(); });
    reg.RegisterEnemy("hot_vajra_spike", []() { return std::make_unique<HotVajraSpike>(); });
    reg.RegisterEnemy("xiaoming_text", []() { return std::make_unique<XiaomingText>(); });
    reg.RegisterEnemy("angelababy_diamond",
                      []() { return std::make_unique<AngelababyDiamond>(); });
    reg.RegisterEnemy("mouse_train_1_body",
                      []() { return std::make_unique<MouseTrain1Body>(); });
    reg.RegisterEnemy("captain_rainbow", []() { return std::make_unique<CaptainRainbow>(); });
    reg.RegisterEnemy("iron_man", []() { return std::make_unique<IronManArmor>(); });
    reg.RegisterEnemy("mouse_train_2_body",
                      []() { return std::make_unique<MouseTrain2Body>(); });
    reg.RegisterEnemy("machine_iron_pan_mouse_rev",
                      []() { return std::make_unique<MachineIronPanMouseRev>(); });
}

} // namespace fvm
