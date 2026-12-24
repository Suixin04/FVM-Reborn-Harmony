#pragma once

#include "game/core/EntityBase.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

namespace fvm {

// Zero-conflict static factory registry so Swarm workers implement cards/enemies/bosses/bullets/map_objects
// in completely isolated .cpp files without ever editing a shared central switch statement.
class BehaviorRegistry {
public:
    using CardFactory = std::function<std::unique_ptr<CardBase>()>;
    using EnemyFactory = std::function<std::unique_ptr<EnemyBase>()>;
    using BulletFactory = std::function<std::unique_ptr<BulletBase>()>;
    using MapObjectFactory = std::function<std::unique_ptr<MapObjectBase>()>;

    static BehaviorRegistry& Instance() {
        static BehaviorRegistry inst;
        return inst;
    }

    bool RegisterCard(const std::string& id, CardFactory fn) {
        cards_[id] = std::move(fn);
        return true;
    }

    bool RegisterEnemy(const std::string& id, EnemyFactory fn) {
        enemies_[id] = std::move(fn);
        return true;
    }

    bool RegisterBullet(const std::string& id, BulletFactory fn) {
        bullets_[id] = std::move(fn);
        return true;
    }

    bool RegisterMapObject(const std::string& id, MapObjectFactory fn) {
        mapObjects_[id] = std::move(fn);
        return true;
    }

    std::unique_ptr<CardBase> CreateCard(const std::string& id) const {
        auto it = cards_.find(id);
        return it != cards_.end() ? it->second() : std::make_unique<CardBase>();
    }

    std::unique_ptr<EnemyBase> CreateEnemy(const std::string& id) const {
        auto it = enemies_.find(id);
        return it != enemies_.end() ? it->second() : std::make_unique<EnemyBase>();
    }

    std::unique_ptr<BulletBase> CreateBullet(const std::string& id) const {
        auto it = bullets_.find(id);
        return it != bullets_.end() ? it->second() : std::make_unique<BulletBase>();
    }

    std::unique_ptr<MapObjectBase> CreateMapObject(const std::string& id) const {
        auto it = mapObjects_.find(id);
        return it != mapObjects_.end() ? it->second() : std::make_unique<MapObjectBase>();
    }

    bool HasCard(const std::string& id) const { return cards_.count(id) > 0; }
    bool HasEnemy(const std::string& id) const { return enemies_.count(id) > 0; }
    bool HasBullet(const std::string& id) const { return bullets_.count(id) > 0; }
    bool HasMapObject(const std::string& id) const { return mapObjects_.count(id) > 0; }

    size_t CardCount() const { return cards_.size(); }
    size_t EnemyCount() const { return enemies_.size(); }
    size_t BulletCount() const { return bullets_.size(); }
    size_t MapObjectCount() const { return mapObjects_.size(); }

private:
    std::unordered_map<std::string, CardFactory> cards_;
    std::unordered_map<std::string, EnemyFactory> enemies_;
    std::unordered_map<std::string, BulletFactory> bullets_;
    std::unordered_map<std::string, MapObjectFactory> mapObjects_;
};

#define FVM_CONCAT_IMPL(a, b) a##b
#define FVM_CONCAT(a, b) FVM_CONCAT_IMPL(a, b)

#define FVM_REGISTER_CARD(idStr, ClassName) \
    static const bool FVM_CONCAT(g_reg_card_, __LINE__) = \
        ::fvm::BehaviorRegistry::Instance().RegisterCard((idStr), []() { return std::make_unique<ClassName>(); })

#define FVM_REGISTER_ENEMY(idStr, ClassName) \
    static const bool FVM_CONCAT(g_reg_enemy_, __LINE__) = \
        ::fvm::BehaviorRegistry::Instance().RegisterEnemy((idStr), []() { return std::make_unique<ClassName>(); })

#define FVM_REGISTER_BULLET(idStr, ClassName) \
    static const bool FVM_CONCAT(g_reg_bullet_, __LINE__) = \
        ::fvm::BehaviorRegistry::Instance().RegisterBullet((idStr), []() { return std::make_unique<ClassName>(); })

#define FVM_REGISTER_MAP_OBJECT(idStr, ClassName) \
    static const bool FVM_CONCAT(g_reg_mapobj_, __LINE__) = \
        ::fvm::BehaviorRegistry::Instance().RegisterMapObject((idStr), []() { return std::make_unique<ClassName>(); })

} // namespace fvm
