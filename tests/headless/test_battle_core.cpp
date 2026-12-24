// Phase 2 headless C++17 unit tests for the frozen FVM battle core.
// Builds with -fno-exceptions -Wall -Wextra on the macOS host and exercises the
// exact same sources that compile for the HarmonyOS NDK. No third-party deps.

#include "engine/AssetPack.h"
#include "engine/AudioAssetManager.h"
#include "engine/AudioMixer.h"
#include "engine/IFileSystem.h"
#include "engine/JsonLite.h"
#include "engine/LevelIntegrity.h"
#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "engine/TextAtlasCache.h"
#include "game/cards/delicious/DeliciousCards.h"
#include "game/cards/snow/SnowCards.h"
#include "game/cards/undersea/Phase4CardsB.h"
#include "game/cards/volcanic/Phase4CardsA.h"
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/core/DataCatalog.h"
#include "game/core/EntityBase.h"
#include "game/core/GameDataTypes.h"
#include "game/core/SaveManager.h"
#include "game/core/UpstreamCardMeta.h"
#include "game/enemies/delicious/DeliciousEnemies.h"
#include "game/enemies/snow/SnowEnemies.h"
#include "game/enemies/undersea/Phase4EnemiesB.h"
#include "game/enemies/volcanic/Phase4EnemiesA.h"
#include "game/map_objects/MapHazardSystem.h"
#include "game/rooms/FvmGameApp.h"
#include "game/rooms/TownPanelsUI.h"
#include "game/systems/BattlePlayerSystem.h"
#include "game/systems/ProgressionSystem.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace fvm;

// --- Tiny test harness -----------------------------------------------------

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failed;                                                          \
            std::fprintf(stderr, "  [FAIL] %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!((a) == (b))) {                                                     \
            ++g_failed;                                                          \
            std::fprintf(stderr, "  [FAIL] %s:%d  %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                        \
    } while (0)

#define CHECK_NEAR(a, b)                                                         \
    do {                                                                         \
        ++g_checks;                                                              \
        double _va = static_cast<double>(a);                                     \
        double _vb = static_cast<double>(b);                                     \
        if (std::fabs(_va - _vb) > 1e-3) {                                       \
            ++g_failed;                                                          \
            std::fprintf(stderr, "  [FAIL] %s:%d  %s ~= %s (%g vs %g)\n",        \
                         __FILE__, __LINE__, #a, #b, _va, _vb);                  \
        }                                                                        \
    } while (0)

// --- POSIX helpers ---------------------------------------------------------

static std::string g_tempDir;

static std::string TempPath(const std::string& name) {
    if (g_tempDir.empty()) {
        const char* base = std::getenv("TMPDIR");
        std::string tmpl = base ? base : "/tmp";
        while (!tmpl.empty() && tmpl.back() == '/') {
            tmpl.pop_back();
        }
        tmpl += "/fvmtest_XXXXXX";
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        char* res = ::mkdtemp(buf.data());
        g_tempDir = res ? res : "/tmp";
    }
    return g_tempDir + "/" + name;
}

static bool WriteBytes(const std::string& path, const void* data, size_t size) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    const char* p = static_cast<const char*>(data);
    size_t done = 0;
    while (done < size) {
        ssize_t n = ::write(fd, p + done, size - done);
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    return true;
}

static bool ReadFileBytes(const std::string& path, std::string& out) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return false;
    }
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
        ssize_t n = ::read(fd, &out[done], out.size() - done);
        if (n <= 0) {
            break;
        }
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    out.resize(done);
    return true;
}

// --- Mock render backend ---------------------------------------------------

class MockRenderer : public IRenderBackend {
public:
    uint32_t drawCalls = 0;
    uint32_t beginCount = 0;
    uint32_t endCount = 0;
    uint32_t destroyedTextures = 0;
    std::vector<SpriteDrawCmd> cmds;

    void BeginFrame(float r, float g, float b, float a) override {
        (void)r; (void)g; (void)b; (void)a;
        ++beginCount;
        cmds.clear();
    }
    void Submit(const SpriteDrawCmd& cmd) override {
        cmds.push_back(cmd);
        ++drawCalls;
    }
    void EndFrame() override { ++endCount; }
    TextureHandle CreateTextureRGBA8(int w, int h, const uint8_t* p, bool lf) override {
        (void)w; (void)h; (void)p; (void)lf;
        return ++texCounter_;
    }
    void UpdateTextureRGBA8(TextureHandle t, int w, int h, const uint8_t* p) override {
        (void)t; (void)w; (void)h; (void)p;
    }
    void DestroyTexture(TextureHandle t) override { (void)t; ++destroyedTextures; }
    const ViewportTransform& GetViewport() const override { return vp_; }
    const GpuCapabilities& GetCapabilities() const override { return caps_; }
    uint32_t GetLastFrameDrawCalls() const override { return drawCalls; }
    uint32_t GetLastFrameQuadCount() const override { return drawCalls; }

private:
    TextureHandle texCounter_ = 0;
    ViewportTransform vp_;
    GpuCapabilities caps_;
};

// --- FVMPAK01 builder ------------------------------------------------------

static void PutLE32(std::vector<uint8_t>& v, size_t pos, uint32_t x) {
    for (int i = 0; i < 4; ++i) {
        v[pos + i] = static_cast<uint8_t>((x >> (8 * i)) & 0xFF);
    }
}
static void PutLE64(std::vector<uint8_t>& v, size_t pos, uint64_t x) {
    for (int i = 0; i < 8; ++i) {
        v[pos + i] = static_cast<uint8_t>((x >> (8 * i)) & 0xFF);
    }
}
static uint64_t GetLE64(const std::vector<uint8_t>& v, size_t pos) {
    uint64_t x = 0;
    for (int i = 0; i < 8; ++i) {
        x |= static_cast<uint64_t>(v[pos + i]) << (8 * i);
    }
    return x;
}
static void AppendLE16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
}
static void AppendLE32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
}
static void AppendLE64(std::vector<uint8_t>& v, uint64_t x) {
    for (int i = 0; i < 8; ++i) v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
}

struct PackEntry {
    std::string name;
    uint16_t flags;
    std::vector<uint8_t> data;
    uint16_t w;
    uint16_t h;
};

static std::vector<uint8_t> BuildPack(const std::vector<PackEntry>& entries) {
    std::vector<uint8_t> buf(32, 0);
    for (int i = 0; i < 8; ++i) buf[i] = static_cast<uint8_t>(kFvmPakMagic[i]);
    PutLE32(buf, 8, kFvmPakVersion);
    PutLE32(buf, 12, static_cast<uint32_t>(entries.size()));
    std::vector<uint64_t> offsets;
    for (const auto& e : entries) {
        while (buf.size() % 8 != 0) buf.push_back(0);
        offsets.push_back(buf.size());
        buf.insert(buf.end(), e.data.begin(), e.data.end());
    }
    const uint64_t indexOffset = buf.size();
    PutLE64(buf, 16, indexOffset);
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        AppendLE16(buf, static_cast<uint16_t>(e.name.size()));
        AppendLE16(buf, e.flags);
        AppendLE64(buf, offsets[i]);
        AppendLE32(buf, static_cast<uint32_t>(e.data.size()));
        AppendLE16(buf, e.w);
        AppendLE16(buf, e.h);
        buf.insert(buf.end(), e.name.begin(), e.name.end());
    }
    return buf;
}

// --- Demo behaviors & def helpers -----------------------------------------

class DemoSmallFire : public CardBase {
public:
    void OnAttack(BattleWorld& world) override {
        world.SpawnFlame(x, y - 30.0f, y + 20.0f, 25);
    }
};

class DemoShooter : public CardBase {
public:
    void OnAttack(BattleWorld& world) override {
        if (world.FindNearestEnemyInRow(gridRow, x, 2000.0f) != nullptr) {
            world.SpawnBullet("demo_pea", x + 40.0f, y, gridRow, atk, DamageType::Normal);
        }
    }
};

static void SetupDemoBehaviors() {
    BehaviorRegistry::Instance().RegisterCard(
        "small_fire", []() { return std::make_unique<DemoSmallFire>(); });
    BehaviorRegistry::Instance().RegisterCard(
        "shooter", []() { return std::make_unique<DemoShooter>(); });
}

static CardDef MakeCardDef(const std::string& id, CardLayer layer, AttackType type,
                           const std::string& feature, float hp, int cost, float atk, int cycle) {
    CardDef d;
    d.id = id;
    d.layer = layer;
    d.attackType = type;
    d.featureType = feature;
    CardShapeStats s;
    s.name = id;
    s.hp.fill(hp);
    s.cost.fill(cost);
    s.atk.fill(atk);
    s.range.fill(2000.0f);
    s.cooldown.fill(60);
    s.cycle.fill(cycle);
    d.shapes.push_back(s);
    return d;
}

static EnemyDef MakeEnemyDef(const std::string& id, float hp, float shield, float speed,
                             float atk, int cycle, float range) {
    EnemyDef d;
    d.id = id;
    d.name = id;
    d.hp = hp;
    d.shield = shield;
    d.speed = speed;
    d.atk = atk;
    d.cycle = cycle;
    d.range = range;
    return d;
}

static LevelConfig MakeLevel(int cols, int rows, int waterRow) {
    LevelConfig lv;
    lv.levelName = "headless_test";
    lv.mapCols = cols;
    lv.mapRows = rows;
    lv.timeFeature = LevelTimeFeature::Daytime;
    lv.startingFlame = 500;
    lv.firstWaveDelaySec = 100000.0f; // no waves unless a test configures them
    lv.totalWaves = 0;
    lv.grid.assign(rows, std::vector<CellInitConfig>(cols));
    if (waterRow >= 0 && waterRow < rows) {
        for (int c = 0; c < cols; ++c) {
            lv.grid[waterRow][c].terrain = TerrainType::Water;
        }
    }
    return lv;
}

// Keep the spawner idle (allWavesSpawned_ == false) without ever spawning.
static void AddPlaceholderWave(LevelConfig& lv) {
    WaveConfig w;
    w.waveIndex = 1;
    SubWaveConfig s;
    s.delayFrames = 1000000;
    w.subwaves.push_back(s);
    lv.waves.push_back(w);
    lv.totalWaves = 1;
}

// --- Test 1: LevelIntegrity ------------------------------------------------

static void TestLevelIntegrity() {
    const std::string path = std::string(FVM_DATAFILES_DIR) + "/level_data/cookie_island.json";
    std::string content;
    CHECK(ReadFileBytes(path, content));
    CHECK(!content.empty());

    const std::string hash = LevelIntegrity::ComputeHash(content);
    CHECK_EQ(hash, std::string("f4510af903ca79fc"));

    // Whitespace immunity: inject spaces / tabs / newlines after separators.
    std::string spaced;
    spaced.reserve(content.size() * 2);
    for (char c : content) {
        spaced.push_back(c);
        if (c == ',' || c == ':' || c == '{' || c == '[') {
            spaced += " \n\t\r";
        }
    }
    CHECK_EQ(LevelIntegrity::ComputeHash(spaced), hash);

    // Trailing NUL immunity.
    std::string withNul = content;
    withNul.append(4, '\0');
    CHECK_EQ(LevelIntegrity::ComputeHash(withNul), hash);

    // A real content change must change the hash.
    std::string mutated = content;
    mutated[10] = (mutated[10] == 'x') ? 'y' : 'x';
    CHECK(LevelIntegrity::ComputeHash(mutated) != hash);
}

// --- Test 2: AssetPack -----------------------------------------------------

static void TestAssetPack() {
    std::vector<PackEntry> entries = {
        {"hello.txt", 0, {'H', 'i'}, 0, 0},
        {"data.json", 2, {'{', '}'}, 0, 0},
        {"atlas.webp", 1, std::vector<uint8_t>(16, 0xAB), 64, 64},
    };
    const std::vector<uint8_t> pack = BuildPack(entries);

    // In-memory open + read.
    AssetPackReader r;
    CHECK(r.OpenMemory(pack));
    CHECK(r.IsOpen());
    CHECK_EQ(r.GetEntryCount(), static_cast<size_t>(3));
    const AssetPackEntry* e = r.FindEntry("hello.txt");
    CHECK(e != nullptr);
    CHECK_EQ(e->size, static_cast<uint32_t>(2));
    std::vector<uint8_t> out;
    CHECK(r.ReadEntryBytes("hello.txt", out));
    CHECK(out == std::vector<uint8_t>({'H', 'i'}));
    CHECK(r.ReadEntryBytes("atlas.webp", out));
    CHECK_EQ(out.size(), static_cast<size_t>(16));
    CHECK(!r.ReadEntryBytes("does_not_exist", out));
    CHECK_EQ(r.ListEntries().size(), static_cast<size_t>(3));
    r.Close();
    CHECK(!r.IsOpen());

    // Filesystem open.
    const std::string path = TempPath("pack.fvmpak");
    CHECK(WriteBytes(path, pack.data(), pack.size()));
    AssetPackReader rf;
    CHECK(rf.OpenFile(path));
    CHECK_EQ(rf.GetEntryCount(), static_cast<size_t>(3));
    CHECK(rf.ReadEntryBytes("data.json", out));
    CHECK(out == std::vector<uint8_t>({'{', '}'}));
    rf.Close();

    // fd + baseOffset, and verify pread does NOT move the fd offset.
    std::vector<uint8_t> prefixed(16, 0xEE);
    prefixed.insert(prefixed.end(), pack.begin(), pack.end());
    const std::string p2 = TempPath("pack_prefix.fvmpak");
    CHECK(WriteBytes(p2, prefixed.data(), prefixed.size()));
    int fd = ::open(p2.c_str(), O_RDONLY);
    CHECK(fd >= 0);
    AssetPackReader rd;
    CHECK(rd.OpenFileDescriptor(fd, 16, pack.size(), false));
    CHECK_EQ(rd.GetEntryCount(), static_cast<size_t>(3));
    ::lseek(fd, 5, SEEK_SET);
    CHECK(rd.ReadEntryBytes("hello.txt", out));
    CHECK(out == std::vector<uint8_t>({'H', 'i'}));
    CHECK_EQ(::lseek(fd, 0, SEEK_CUR), static_cast<off_t>(5)); // offset untouched
    rd.Close();
    ::close(fd);

    // Malformed / hostile packs must be rejected.
    auto badMagic = pack; badMagic[0] = 'X';
    CHECK(!AssetPackReader().OpenMemory(badMagic));
    auto badVersion = pack; PutLE32(badVersion, 8, 2);
    CHECK(!AssetPackReader().OpenMemory(badVersion));
    auto badIndex = pack; PutLE64(badIndex, 16, pack.size() + 1000);
    CHECK(!AssetPackReader().OpenMemory(badIndex));
    auto badCount = pack; PutLE32(badCount, 12, 0xFFFFFFFFu);
    CHECK(!AssetPackReader().OpenMemory(badCount));
    std::vector<uint8_t> truncated(pack.begin(), pack.begin() + 10);
    CHECK(!AssetPackReader().OpenMemory(truncated));
    CHECK(!AssetPackReader().OpenMemory(std::vector<uint8_t>{}));

    // Corrupt an index entry: offset beyond EOF, then size overflow.
    const uint64_t indexOffset = GetLE64(pack, 16);
    auto badOffset = pack; PutLE64(badOffset, static_cast<size_t>(indexOffset) + 4, pack.size() + 500);
    CHECK(!AssetPackReader().OpenMemory(badOffset));
    auto badSize = pack; PutLE32(badSize, static_cast<size_t>(indexOffset) + 12, 0xFFFFFFFFu);
    CHECK(!AssetPackReader().OpenMemory(badSize));
}

// --- Test 3: coordinates + layered placement ------------------------------

static void TestPlacementAndCoords() {
    BattleWorld w;
    w.RegisterCardDef(MakeCardDef("wooden_plate", CardLayer::Base, AttackType::Defense, "water", 100, 25, 0, 0));
    w.RegisterCardDef(MakeCardDef("shooter", CardLayer::Main, AttackType::Shooter, "normal", 100, 100, 20, 60));
    w.RegisterCardDef(MakeCardDef("pumpkin", CardLayer::Overlay, AttackType::Defense, "normal", 200, 75, 0, 0));
    LevelConfig lv = MakeLevel(9, 7, 3);
    w.InitializeLevel(lv, {});

    // Coordinate math matches obj_battle constants.
    WorldPos p = w.GridToWorld(2, 3);
    CHECK_NEAR(p.x, 695.0f + 2 * 107.0f + 53.5f);
    CHECK_NEAR(p.y, 228.0f + 3 * 116.0f + 58.0f);
    GridCoord gc = w.WorldToGrid(p.x, p.y);
    CHECK(gc.valid);
    CHECK_EQ(gc.col, 2);
    CHECK_EQ(gc.row, 3);
    CHECK(!w.WorldToGrid(0.0f, 0.0f).valid);
    CHECK(!w.IsInsideGrid(-1, 0));
    CHECK(!w.IsInsideGrid(9, 0));

    // Water cell requires a base before a main card.
    CHECK_EQ(static_cast<int>(w.GetCell(4, 3)->terrain), static_cast<int>(TerrainType::Water));
    CHECK(!w.CanPlaceCard("shooter", 4, 3));
    CHECK_EQ(w.SpawnCardDirect("shooter", 4, 3), kInvalidEntityId);

    EntityId base = w.SpawnCardDirect("wooden_plate", 4, 3);
    CHECK(base != kInvalidEntityId);
    CHECK(w.CanPlaceCard("shooter", 4, 3));
    EntityId main = w.SpawnCardDirect("shooter", 4, 3);
    CHECK(main != kInvalidEntityId);
    EntityId over = w.SpawnCardDirect("pumpkin", 4, 3);
    CHECK(over != kInvalidEntityId);

    const GridCell* cell = w.GetCell(4, 3);
    CHECK_EQ(cell->cardLayers[0], base);
    CHECK_EQ(cell->cardLayers[1], main);
    CHECK_EQ(cell->cardLayers[2], over);
    CHECK(!w.CanPlaceCard("shooter", 4, 3)); // main slot occupied

    // Shovel peels from the topmost layer down.
    CHECK(w.ShovelCell(4, 3));
    CHECK_EQ(w.GetCell(4, 3)->cardLayers[2], kInvalidEntityId);
    CHECK_EQ(w.GetCell(4, 3)->cardLayers[1], main);
    CHECK(w.ShovelCell(4, 3));
    CHECK_EQ(w.GetCell(4, 3)->cardLayers[1], kInvalidEntityId);
    CHECK_EQ(w.GetCell(4, 3)->cardLayers[0], base);
    CHECK(w.ShovelCell(4, 3));
    CHECK_EQ(w.GetCell(4, 3)->cardLayers[0], kInvalidEntityId);
    CHECK(!w.ShovelCell(4, 3)); // now empty

    // Land cell: main directly, base rejected (water-only).
    CHECK(w.CanPlaceCard("shooter", 1, 1));
    CHECK(!w.CanPlaceCard("wooden_plate", 1, 1));

    // Draw submits commands through the mock backend.
    MockRenderer mr;
    w.Draw(mr);
    CHECK(mr.drawCalls > 0);
    CHECK_EQ(mr.beginCount, static_cast<uint32_t>(1));
    CHECK_EQ(mr.endCount, static_cast<uint32_t>(1));
    CHECK(mr.drawCalls >= static_cast<uint32_t>(9 * 7)); // at least the grid
}

// --- Test 4: paused placement / shovel + frozen simulation ----------------

static void TestPausedActions() {
    BattleWorld w;
    w.RegisterCardDef(MakeCardDef("shooter", CardLayer::Main, AttackType::Shooter, "normal", 100, 100, 20, 60));
    w.RegisterEnemyDef(MakeEnemyDef("mouse", 100, 0, 0.5f, 10, 36, 90));
    LevelConfig lv = MakeLevel(9, 7, -1);
    w.InitializeLevel(lv, {});
    w.SetPaused(true);
    CHECK(w.IsPaused());

    // v3.1.0: planting and shoveling work while paused.
    EntityId id = w.SpawnCardDirect("shooter", 2, 2);
    CHECK(id != kInvalidEntityId);
    CardBase* c = w.FindCard(id);
    CHECK(c != nullptr);
    const float cx0 = c->x;
    const int ct0 = c->attackTimer;

    EntityId eid = w.SpawnEnemy("mouse", 2);
    EnemyBase* e = w.FindEnemy(eid);
    CHECK(e != nullptr);
    const float ex0 = e->x;
    const uint64_t tick0 = w.GetBattleTick();

    for (int i = 0; i < 120; ++i) {
        w.Step();
    }
    CHECK_EQ(w.GetBattleTick(), tick0); // simulation frozen
    CHECK_NEAR(c->x, cx0);
    CHECK_EQ(c->attackTimer, ct0);
    CHECK_NEAR(e->x, ex0);

    CHECK(w.ShovelCell(2, 2)); // shovel while paused
    CHECK(w.FindCard(id) == nullptr);

    // Unpause: the enemy advances and the tick counter moves.
    w.SetPaused(false);
    w.Step();
    CHECK(e->x < ex0);
    CHECK_EQ(w.GetBattleTick(), tick0 + 1);
}

// --- Test 5: battle simulation --------------------------------------------

static void TestBattleSimulation() {
    // Part A: producer generates collectible flames.
    {
        BattleWorld w;
        w.RegisterCardDef(MakeCardDef("small_fire", CardLayer::Main, AttackType::Producer, "normal", 100, 50, 0, 60));
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night; // isolate from sky flames
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const int flame0 = w.GetFlame();
        CHECK(w.SpawnCardDirect("small_fire", 2, 2) != kInvalidEntityId);
        for (int i = 0; i < 125; ++i) {
            w.Step();
        }
        const int before = w.GetFlame();
        const int got = w.CollectAllFlames();
        CHECK_EQ(got, 50); // two productions of 25
        CHECK_EQ(w.GetFlame(), before + got);
        CHECK(w.GetFlame() > flame0);
    }

    // Part B: normal bullet is absorbed by the front shield; lobbed bypasses it.
    {
        BattleWorld w;
        w.RegisterEnemyDef(MakeEnemyDef("landlady", 100, 50, 0.0f, 10, 36, 90));
        LevelConfig lv = MakeLevel(9, 7, -1);
        w.InitializeLevel(lv, {});
        EntityId eid = w.SpawnEnemy("landlady", 2, 1200.0f);
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(e != nullptr);
        const float hp0 = e->hp;
        const float sh0 = e->shieldHp;

        w.SpawnBullet("pea", 1100.0f, e->y, 2, 20.0f, DamageType::Normal);
        for (int i = 0; i < 40; ++i) w.Step();
        CHECK_NEAR(e->shieldHp, sh0 - 20.0f); // shield absorbed
        CHECK_NEAR(e->hp, hp0);               // hp untouched

        const float hp1 = e->hp;
        w.SpawnBullet("lob", 1100.0f, e->y, 2, 20.0f, DamageType::Lobbed);
        for (int i = 0; i < 40; ++i) w.Step();
        CHECK_NEAR(e->hp, hp1 - 20.0f); // lobbed bypasses shield
        CHECK_NEAR(e->shieldHp, sh0 - 20.0f);
    }

    // Part C: ice bullet slows an unshielded enemy, but is blocked by a shield.
    {
        BattleWorld w;
        w.RegisterEnemyDef(MakeEnemyDef("mouse", 100, 0, 1.0f, 10, 36, 90));
        LevelConfig lv = MakeLevel(9, 7, -1);
        w.InitializeLevel(lv, {});
        EntityId eid = w.SpawnEnemy("mouse", 2, 1200.0f);
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(!e->isSlowdown);
        w.SpawnBullet("ice", 1100.0f, e->y, 2, 5.0f, DamageType::Ice);
        for (int i = 0; i < 40; ++i) w.Step();
        CHECK(e->isSlowdown);
        CHECK(e->iceTimer > 0);
        const float xa = e->x;
        w.Step();
        CHECK_NEAR(xa - e->x, 0.5f); // speed 1.0 halved by chill

        BattleWorld w2;
        w2.RegisterEnemyDef(MakeEnemyDef("landlady", 100, 50, 1.0f, 10, 36, 90));
        LevelConfig lv2 = MakeLevel(9, 7, -1);
        w2.InitializeLevel(lv2, {});
        EntityId eid2 = w2.SpawnEnemy("landlady", 2, 1200.0f);
        EnemyBase* e2 = w2.FindEnemy(eid2);
        w2.SpawnBullet("ice", 1100.0f, e2->y, 2, 5.0f, DamageType::Ice);
        for (int i = 0; i < 40; ++i) w2.Step();
        CHECK(!e2->isSlowdown); // shield intercepts the chill
    }

    // Part D: shooters clear every wave -> Victory.
    {
        BattleWorld w;
        w.RegisterCardDef(MakeCardDef("shooter", CardLayer::Main, AttackType::Shooter, "normal", 100, 100, 50, 30));
        w.RegisterEnemyDef(MakeEnemyDef("mouse", 30, 0, 0.5f, 10, 36, 90));
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.firstWaveDelaySec = 0.2f;
        WaveConfig wv;
        wv.waveIndex = 1;
        SubWaveConfig sw;
        sw.delayFrames = 10;
        sw.spawns.push_back({"mouse", 2, 0, 1.0f, false});
        sw.spawns.push_back({"mouse", 4, 0, 1.0f, false});
        wv.subwaves.push_back(sw);
        lv.waves.push_back(wv);
        lv.totalWaves = 1;
        w.InitializeLevel(lv, {});
        CHECK(w.SpawnCardDirect("shooter", 0, 2) != kInvalidEntityId);
        CHECK(w.SpawnCardDirect("shooter", 0, 4) != kInvalidEntityId);
        for (int i = 0; i < 6000 && w.GetOutcome() == BattleOutcome::InProgress; ++i) {
            w.Step();
        }
        CHECK_EQ(static_cast<int>(w.GetOutcome()), static_cast<int>(BattleOutcome::Victory));
        CHECK(w.GetCurrentWave() >= 1);
        CHECK(w.GetEnemies().empty());
    }
}

// --- Test 6: defense breached -> Defeat -----------------------------------

static void TestDefeat() {
    BattleWorld w;
    w.RegisterEnemyDef(MakeEnemyDef("mouse", 100, 0, 2.0f, 10, 36, 90));
    LevelConfig lv = MakeLevel(9, 7, -1);
    lv.firstWaveDelaySec = 0.1f;
    WaveConfig wv;
    wv.waveIndex = 1;
    SubWaveConfig sw;
    sw.delayFrames = 10;
    sw.spawns.push_back({"mouse", 3, 0, 1.0f, false});
    wv.subwaves.push_back(sw);
    lv.waves.push_back(wv);
    lv.totalWaves = 1;
    w.InitializeLevel(lv, {}); // no defenders
    for (int i = 0; i < 6000 && w.GetOutcome() == BattleOutcome::InProgress; ++i) {
        w.Step();
    }
    CHECK_EQ(static_cast<int>(w.GetOutcome()), static_cast<int>(BattleOutcome::Defeat));
}

// --- Test 7: AudioMixer ----------------------------------------------------

static void TestAudioMixer() {
    AudioClip clip;
    clip.sampleRate = AudioMixer::kSampleRate;
    clip.channels = AudioMixer::kChannels;
    clip.pcmInterleaved.assign(4800, 0.1f); // constant stereo amplitude

    AudioMixer m;
    m.RegisterClip("sfx", clip);
    m.SetMasterVolume(0.85f);
    m.PlaySfx("sfx", 1.0f, 35);
    std::vector<int16_t> buf(512 * 2, 0);
    m.MixIntoS16(buf.data(), 512);
    bool nonzero = false;
    for (int16_t v : buf) {
        if (v != 0) nonzero = true;
    }
    CHECK(nonzero);

    // Per-id throttle: two back-to-back plays within the interval -> one voice.
    AudioMixer m2;
    m2.RegisterClip("sfx", clip);
    m2.SetMasterVolume(0.85f);
    m2.PlaySfx("sfx", 1.0f, 35);
    m2.PlaySfx("sfx", 1.0f, 35); // throttled (sample clock has not advanced)
    std::vector<int16_t> buf2(512 * 2, 0);
    m2.MixIntoS16(buf2.data(), 512);
    const float single = std::tanh(0.1f * 0.85f) * 32767.0f;
    CHECK(std::fabs(static_cast<float>(buf2[0]) - single) < 4.0f);
    CHECK(static_cast<float>(buf2[0]) < single * 1.5f); // not two voices

    // Mute forces silence.
    m2.SetMuted(true);
    m2.PlayProceduralChime();
    std::vector<int16_t> buf3(512 * 2, 0x7FFF);
    m2.MixIntoS16(buf3.data(), 512);
    bool allZero = true;
    for (int16_t v : buf3) {
        if (v != 0) allZero = false;
    }
    CHECK(allZero);

    // Procedural chime produces audio when unmuted.
    AudioMixer m3;
    m3.PlayProceduralChime(587.33f, 0.2f, 0.5f);
    std::vector<int16_t> buf4(1024 * 2, 0);
    m3.MixIntoS16(buf4.data(), 1024);
    bool chimeNonzero = false;
    for (int16_t v : buf4) {
        if (v != 0) chimeNonzero = true;
    }
    CHECK(chimeNonzero);

    // Voice cap + soft limiter keep dense SFX bounded (no wrap/overflow).
    AudioMixer m4;
    m4.SetMasterVolume(1.0f);
    for (int i = 0; i < 40; ++i) {
        AudioClip c;
        c.pcmInterleaved.assign(2400, 0.3f);
        const std::string id = "clip" + std::to_string(i);
        m4.RegisterClip(id, c);
        m4.PlaySfx(id, 1.0f, 0);
    }
    std::vector<int16_t> buf5(256 * 2, 0);
    m4.MixIntoS16(buf5.data(), 256);
    bool bounded = true;
    bool saturated = false;
    for (int16_t v : buf5) {
        if (v > 32767 || v < -32767) bounded = false;
        if (v > 30000 || v < -30000) saturated = true;
    }
    CHECK(bounded);
    CHECK(saturated); // limiter pins the dense mix near full scale
}

// --- Test 8: SaveManager ---------------------------------------------------

static bool CompareSaveData(const SaveData& a, const SaveData& b) {
    if (a.version != b.version) return false;
    if (a.playerLevel != b.playerLevel) return false;
    if (a.playerExp != b.playerExp) return false;
    if (a.gold != b.gold) return false;
    if (a.campCurrency != b.campCurrency) return false;
    if (a.equippedWeapon != b.equippedWeapon) return false;
    if (a.cards.size() != b.cards.size()) return false;
    for (size_t i = 0; i < a.cards.size(); ++i) {
        const auto& x = a.cards[i];
        const auto& y = b.cards[i];
        if (x.id != y.id || x.star != y.star || x.shape != y.shape ||
            x.maxShape != y.maxShape || x.gemId != y.gemId || x.attireId != y.attireId) {
            return false;
        }
    }
    if (a.activeDeck != b.activeDeck) return false;
    if (a.clearedLevels != b.clearedLevels) return false;
    if (a.materials != b.materials) return false;
    if (a.equippedCookbook != b.equippedCookbook) return false;
    if (a.settings != b.settings) return false;
    return true;
}

static void TestSaveManager() {
    SaveData d;
    d.version = 1.8;
    d.playerLevel = 7;
    d.playerExp = 1234;
    d.gold = 999;
    d.campCurrency = 55;
    d.equippedWeapon = "long_bao_gun";
    d.cards.push_back({"small_fire", 3, 1, 2, 5, 7});
    d.cards.push_back({"toast_bread", 0, 0, 1, 0, 0});
    d.activeDeck = {"small_fire", "toast_bread", "shooter"};
    d.clearedLevels = {{"cookie_island", 3}, {"cocoa_island_night", 2}};
    d.materials = {{"flour", 120}, {"sugar", 45}};
    d.equippedCookbook[0] = {"recipe_a", "recipe_b"};
    d.equippedCookbook[1] = {"recipe_c"};
    d.equippedCookbook[2] = {};
    d.settings = {{"music", true}, {"sfx", false}, {"auto_collect", true}};

    // In-memory round trip.
    const std::string json = SaveManager::Serialize(d);
    SaveData out;
    CHECK(SaveManager::Deserialize(json, out));
    CHECK(CompareSaveData(d, out));
    CHECK_NEAR(out.version, 1.8);

    // File round trip with write-then-read-back verification.
    const std::string path = TempPath("save1.json");
    std::string err;
    CHECK(SaveManager::SaveToFile(path, d, &err));
    CHECK(err.empty());
    SaveData loaded;
    CHECK(SaveManager::LoadFromFile(path, loaded, &err));
    CHECK(CompareSaveData(d, loaded));

    // The committed file must byte-match the serialized payload (CR normalized).
    std::string onDisk;
    CHECK(ReadFileBytes(path, onDisk));
    CHECK_EQ(onDisk, json);

    // Corrupted / truncated saves are rejected.
    const std::string badPath = TempPath("bad.json");
    CHECK(WriteBytes(badPath, "{\"version\":1.8,\"cards\":[", 24));
    SaveData bad;
    std::string err2;
    CHECK(!SaveManager::LoadFromFile(badPath, bad, &err2));
    CHECK(!err2.empty());
    CHECK(!SaveManager::Deserialize("not json at all", bad));
    CHECK(!SaveManager::Deserialize("{\"version\":\"abc\"}", bad));
    CHECK(!SaveManager::Deserialize("{\"version\":1.8,}", bad));

    // Writing to an impossible location fails with an error message.
    std::string err3;
    CHECK(!SaveManager::SaveToFile("/nonexistent_dir_xyz/save.json", d, &err3));
    CHECK(!err3.empty());
}

// --- 9. Real FVMPAK01 integration (all 15 compiled packs) ------------------

static void TestRealFvmPacks() {
    const std::string packDir =
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile/packs";
    const char* tgPacks[] = {
        "tg_Default.fvmpak",
        "tg_UI.fvmpak",
        "tg_bullet.fvmpak",
        "tg_cards.fvmpak",
        "tg_effects.fvmpak",
        "tg_enemy_delicious.fvmpak",
        "tg_enemy_floating.fvmpak",
        "tg_enemy_tower.fvmpak",
        "tg_enemy_volcanic.fvmpak",
        "tg_maps.fvmpak",
        "tg_pack_desert_trip.fvmpak",
        "tg_pack_explore_camp.fvmpak",
        "tg_pack_snow_mountain.fvmpak",
        "tg_pack_undersea_vortex.fvmpak",
        "tg_player.fvmpak",
    };

    size_t totalAtlasPages = 0;
    for (const char* name : tgPacks) {
        AssetPackReader reader;
        CHECK(reader.OpenFile(packDir + "/" + name));
        CHECK(reader.GetEntryCount() >= 2);

        const AssetPackEntry* metaEntry = reader.FindEntry("meta.json");
        CHECK(metaEntry != nullptr);
        CHECK(metaEntry->flags == AssetEntryFlags::Json);
        std::vector<uint8_t> metaBytes;
        CHECK(reader.ReadEntryBytes("meta.json", metaBytes));
        CHECK(metaBytes.size() > 20 && metaBytes.front() == '{');

        const AssetPackEntry* page0 = reader.FindEntry("page_00.webp");
        CHECK(page0 != nullptr);
        CHECK(page0->flags == AssetEntryFlags::WebpAtlas);
        CHECK(page0->width > 0 && page0->height > 0);
        std::vector<uint8_t> webpBytes;
        CHECK(reader.ReadEntryBytes("page_00.webp", webpBytes));
        CHECK(webpBytes.size() > 16);
        CHECK(std::memcmp(webpBytes.data(), "RIFF", 4) == 0);
        CHECK(std::memcmp(webpBytes.data() + 8, "WEBP", 4) == 0);

        totalAtlasPages += (reader.GetEntryCount() - 1);
    }
    CHECK_EQ(totalAtlasPages, static_cast<size_t>(308));

    AssetPackReader audio;
    CHECK(audio.OpenFile(packDir + "/audio.fvmpak"));
    CHECK_EQ(audio.GetEntryCount(), static_cast<size_t>(81)); // audio_manifest.json + 80 ogg
    std::vector<uint8_t> manifestBytes;
    CHECK(audio.ReadEntryBytes("audio_manifest.json", manifestBytes));
    CHECK(manifestBytes.size() > 100 && manifestBytes.front() == '{');
    bool verifiedOneOgg = false;
    for (const auto& entryName : audio.ListEntries()) {
        if (entryName.size() > 4 && entryName.substr(entryName.size() - 4) == ".ogg") {
            std::vector<uint8_t> ogg;
            CHECK(audio.ReadEntryBytes(entryName, ogg));
            CHECK(ogg.size() > 16 && std::memcmp(ogg.data(), "OggS", 4) == 0);
            verifiedOneOgg = true;
            break;
        }
    }
    CHECK(verifiedOneOgg);
}

// --- 10. Phase 3 Full Delicious Island DataCatalog, OGG Audio & 5-Room App -

class HostRawFileSystem final : public IFileSystem {
public:
    HostRawFileSystem(std::string rawfileRoot, std::string writableDir)
        : root_(std::move(rawfileRoot)), writable_(std::move(writableDir)) {}

    bool ReadRawFile(const std::string& relPath, std::vector<uint8_t>& out) const override {
        std::string s;
        if (!ReadFileBytes(root_ + "/" + relPath, s)) return false;
        out.assign(s.begin(), s.end());
        return true;
    }

    std::unique_ptr<MountedPack> OpenAssetPack(const std::string& relPath) const override {
        auto mp = std::make_unique<MountedPack>();
        if (!mp->reader.OpenFile(root_ + "/" + relPath)) return nullptr;
        return mp;
    }

    std::string GetWritableDir() const override { return writable_; }

private:
    std::string root_;
    std::string writable_;
};

static void TestPhase3DeliciousSlice() {
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("phase3_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);

    // 1. Full DataCatalog loads all compiled Phase 1 JSON tables
    DataCatalog catalog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));
    CHECK_EQ(catalog.GetCards().size(), static_cast<size_t>(86));
    CHECK_EQ(catalog.GetEnemies().size(), static_cast<size_t>(172));
    CHECK_EQ(catalog.GetBosses().size(), static_cast<size_t>(43));
    CHECK_EQ(catalog.GetMaps().size(), static_cast<size_t>(9));
    CHECK_EQ(catalog.GetLevelHashes().size(), static_cast<size_t>(310));

    // 2. Load all 7 Phase 3 Delicious Island levels with strict LevelIntegrity hash check
    const char* levels[] = {
        "cookie_island.json",
        "salad_island_land.json",
        "salad_island_water.json",
        "mousse_island.json",
        "champagne_island_land.json",
        "champagne_island_water.json",
        "temple.json",
    };
    for (const char* lf : levels) {
        LevelConfig cfg{};
        CHECK(catalog.LoadLevel(fs, lf, cfg, true, &err));
        CHECK(cfg.mapCols == 9);
        CHECK(cfg.mapRows == 6 || cfg.mapRows == 7);
        CHECK(!cfg.waves.empty());
    }
    // Verify lenient trailing-comma parser handles upstream tower-19-2.json
    LevelConfig tower19{};
    CHECK(catalog.LoadLevel(fs, "tower/tower-19-2.json", tower19, true, &err));

    // 3. Real OGG Vorbis decode via stb_vorbis from audio.fvmpak
    AudioMixer mixer;
    AudioAssetManager audio(&fs, &mixer);
    CHECK(audio.Initialize());
    CHECK_EQ(audio.GetTrackCount(), static_cast<size_t>(80));
    audio.PlaySfx("snd_shot", 1.0f, 0);
    std::vector<int16_t> pcm(1024 * 2, 0);
    mixer.MixIntoS16(pcm.data(), 1024);
    int nonZero = 0;
    for (int16_t s : pcm) if (s != 0) ++nonZero;
    CHECK(nonZero > 200);

    // 4. Full FvmGameApp 5-room flow (Menu -> Map -> Ready -> Battle) with mock renderer
    MockRenderer mockRenderer;
    SpriteAtlasManager sprites(&fs, &mockRenderer, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
        out.width = 64;
        out.height = 64;
        out.pixels.assign(64 * 64 * 4, 255);
        return true;
    });
    TextAtlasCache text(&mockRenderer, [](const std::string&, double, uint32_t, double) {
        TextBitmap tb{};
        tb.width = 32;
        tb.height = 16;
        tb.rgbaPixels.assign(32 * 16 * 4, 255);
        return tb;
    });

    FvmGameApp app(&fs, &mockRenderer, &sprites, &audio, &text);
    CHECK(app.Initialize());
    CHECK(app.GetCurrentRoom() == RoomId::Menu);
    app.Render();
    CHECK(mockRenderer.GetLastFrameQuadCount() > 0);

    app.EnterMap();
    CHECK(app.GetCurrentRoom() == RoomId::Map);
    app.Render();
    CHECK(mockRenderer.GetLastFrameQuadCount() > 5);

    app.SelectLevel("salad_island_water");
    app.EnterReadyRoom();
    CHECK(app.GetCurrentRoom() == RoomId::Ready);
    app.Render();
    CHECK(mockRenderer.GetLastFrameQuadCount() > 10);

    CHECK(app.StartBattle());
    CHECK(app.GetCurrentRoom() == RoomId::Battle);
    InputState idle{};
    for (int i = 0; i < 120; ++i) {
        app.Tick(idle, 60.0, "headless");
    }
    app.Render();
    CHECK(mockRenderer.GetLastFrameQuadCount() > 5);

    // 5. Verify Press-and-Drag card placement interaction on cookie_island!
    app.SelectLevel("cookie_island");
    app.EnterReadyRoom();
    CHECK(app.GetCurrentRoom() == RoomId::Ready);
    CHECK(app.StartBattle());
    const size_t initialCards = app.GetBattleWorld().GetCards().size();

    // Press down on slot 0 (small_fire, cost 50, starting flame 50) at (535, 90)
    InputState press{};
    press.mouseX = 535.0f;
    press.mouseY = 90.0f;
    press.leftPressed = true;
    press.leftHeld = true;
    press.lastWasTouch = true;
    app.Tick(press, 60.0, "phone");

    // Drag finger onto empty land cell (col=3, row=2)
    const WorldPos targetCell = app.GetBattleWorld().GridToWorld(3, 2);
    InputState drag{};
    drag.mouseX = targetCell.x;
    drag.mouseY = targetCell.y;
    drag.leftHeld = true;
    drag.lastWasTouch = true;
    app.Tick(drag, 60.0, "phone");
    app.Render(); // exercises crosshair, ghost preview & floating follower

    // Release finger on cell -> must plant immediately!
    InputState release{};
    release.mouseX = targetCell.x;
    release.mouseY = targetCell.y;
    release.leftReleased = true;
    release.leftHeld = false;
    release.lastWasTouch = true;
    app.Tick(release, 60.0, "phone");
    CHECK_EQ(app.GetBattleWorld().GetCards().size(), initialCards + 1);
}

// --- 11. Phase 4 Full Content Parity (v3.2.0: 86 Cards, 172 Enemies, 43 Bosses, 310 Levels, 9 Maps) ---

static void TestPhase4FullContentParity() {
    RegisterDeliciousCardsAndBullets();
    RegisterPhase4CardsA();
    RegisterPhase4CardsB();
    RegisterSnowCardsAndBullets();
    RegisterDeliciousEnemies();
    RegisterPhase4EnemiesA();
    RegisterPhase4EnemiesB();
    RegisterSnowEnemies();
    RegisterAllMapObjects();

    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("phase4_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);

    DataCatalog catalog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));
    CHECK_EQ(catalog.GetCards().size(), static_cast<size_t>(86));
    CHECK_EQ(catalog.GetEnemies().size(), static_cast<size_t>(172));
    CHECK_EQ(catalog.GetBosses().size(), static_cast<size_t>(43));
    CHECK_EQ(catalog.GetMaps().size(), static_cast<size_t>(9));
    CHECK_EQ(catalog.GetLevelHashes().size(), static_cast<size_t>(310));

    // 1. Assert BehaviorRegistry has all 86 cards, 172 enemies and 43 bosses
    //    registered & instantiable with zero exemption (v3.2.0 Chapter 9 included).
    auto& reg = BehaviorRegistry::Instance();
    CHECK(reg.CardCount() >= static_cast<size_t>(86));
    for (const auto& c : catalog.GetCards()) {
        CHECK(reg.HasCard(c.id));
        auto inst = reg.CreateCard(c.id);
        CHECK(inst != nullptr);
    }

    CHECK(reg.EnemyCount() >= static_cast<size_t>(172));
    for (const auto& e : catalog.GetEnemies()) {
        CHECK(reg.HasEnemy(e.id));
        auto inst = reg.CreateEnemy(e.id);
        CHECK(inst != nullptr);
    }

    BattleWorld bossCheckWorld;
    catalog.PopulateBattleWorld(bossCheckWorld);
    LevelConfig bossCheckLv = MakeLevel(9, 7, 3);
    AddPlaceholderWave(bossCheckLv);
    bossCheckWorld.InitializeLevel(bossCheckLv, {});
    for (const auto& b : catalog.GetBosses()) {
        CHECK(reg.HasEnemy(b.id));
        EntityId bid = bossCheckWorld.SpawnEnemy(b.id, 2, 1300.0f);
        CHECK(bid != kInvalidEntityId);
        EnemyBase* be = bossCheckWorld.FindEnemy(bid);
        CHECK(be != nullptr);
        if (be) {
            CHECK(be->isBoss);
        }
    }

    CHECK(reg.HasMapObject("lava"));
    CHECK(reg.HasMapObject("obstacle"));
    CHECK(reg.HasMapObject("wind_tunnel"));

    // 2. Load & hash-verify ALL 310 level JSONs via DataCatalog::LoadLevel!
    size_t loadedLevels = 0;
    const std::string prefix = "level_data/";
    for (const auto& kv : catalog.GetLevelHashes()) {
        std::string rel = kv.first;
        if (rel.rfind(prefix, 0) == 0) {
            rel = rel.substr(prefix.size());
        }
        LevelConfig cfg{};
        std::string lvErr;
        const bool ok = catalog.LoadLevel(fs, rel, cfg, true, &lvErr);
        if (!ok) {
            std::fprintf(stderr, "  [LEVEL FAIL] %s: %s\n", rel.c_str(), lvErr.c_str());
        }
        CHECK(ok);
        CHECK(cfg.mapCols >= 1 && cfg.mapRows >= 1);
        ++loadedLevels;
    }
    CHECK_EQ(loadedLevels, static_cast<size_t>(310));

    // Also verify all 163 map nodes (Normal + Hard) in maps.json resolve cleanly!
    size_t totalMapNodes = 0;
    for (const auto& m : catalog.GetMaps()) {
        totalMapNodes += m.levels.size();
        for (const auto& node : m.levels) {
            LevelConfig nCfg{};
            CHECK(catalog.LoadLevel(fs, node.levelFile, nCfg, true, &err));
            if (!node.hardLevelFile.empty()) {
                LevelConfig hCfg{};
                CHECK(catalog.LoadLevel(fs, node.hardLevelFile, hCfg, true, &err));
            }
        }
    }
    CHECK_EQ(totalMapNodes, static_cast<size_t>(163));

    // 3. MapHazardSystem simulation checks across Volcanic, Undersea, Camp & Desert hazards!
    {
        BattleWorld hw;
        catalog.PopulateBattleWorld(hw);
        LevelConfig hlv = MakeLevel(9, 7, -1);
        hlv.timeFeature = LevelTimeFeature::Sandstorm;
        AddPlaceholderWave(hlv);
        hw.InitializeLevel(hlv, {});

        MapHazardSystem hazards;
        hazards.ResetForLevel("desert_trip", "aloe_dune_daytime", hlv, 20261215u);
        hazards.SpawnLavaTile(3, 1);
        hazards.SpawnObstacle(5, 2, 400.0f);
        hazards.SpawnWindTunnel(4, 3);
        hazards.SpawnMouseHole(6, 4);
        hazards.EnableFog(3);
        hazards.EnableSandstorm(0.0f, 3);
        hazards.SpawnTornado(7, 2, -1.5f, 0.0f);
        CHECK(hw.SpawnCardDirect("parsnip_salad", 4, 2, 0, 5) != kInvalidEntityId);
        CHECK(hw.SpawnCardDirect("oil_lamp", 5, 4, 0, 5) != kInvalidEntityId);

        CHECK(hazards.ActiveHazardCount() > 0);
        CHECK(hazards.IsFogActive());
        CHECK(hazards.IsSandstormActive());

        for (int t = 0; t < 180; ++t) {
            hw.Step();
            hazards.Step(hw);
        }

        MockRenderer mr;
        SpriteAtlasManager mockSprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 32;
            out.height = 32;
            out.pixels.assign(32 * 32 * 4, 255);
            return true;
        });
        mockSprites.Initialize();
        mr.BeginFrame(0, 0, 0, 1);
        hazards.Render(&mr, &mockSprites, hw.GetBattleTick());
        mr.EndFrame();
        CHECK(mr.drawCalls > 0);
    }

    // 4. ProgressionSystem simulation checks (tables, star upgrade, shape evolve, shop, cookbook, task, custom level)!
    {
        ProgressionSystem prog;
        CHECK(prog.LoadAll(fs, catalog, &err));
        CHECK_EQ(prog.GetWeapons().size(), static_cast<size_t>(18));
        CHECK_EQ(prog.GetGems().size(), static_cast<size_t>(18));
        CHECK_EQ(prog.GetAttires().size(), static_cast<size_t>(26));
        CHECK_EQ(prog.GetCookbooks().size(), static_cast<size_t>(30));
        CHECK_EQ(prog.GetShopGoods().size(), static_cast<size_t>(77));
        CHECK_EQ(prog.GetTasks().size(), static_cast<size_t>(93));
        CHECK_EQ(prog.GetCardEncyclopedia().size(), static_cast<size_t>(86));
        CHECK_EQ(prog.GetLevelEncyclopedia().size(), static_cast<size_t>(69));
        CHECK_EQ(prog.GetEnemyEncyclopedia().size(), static_cast<size_t>(125));

        SaveData save{};
        prog.EnsureStarterUnlocks(save, catalog);
        save.gold = 250000;
        save.campCurrency = 5000;

        // Star upgrade 0..16 & Shape evolution 0..2
        CHECK(prog.UnlockCard(save, "small_fire", catalog, 1, 0));
        const int starBefore = prog.FindOwnedCard(save, "small_fire")->star;
        CHECK(prog.UpgradeCardStar(save, "small_fire", catalog, false));
        CHECK_EQ(prog.FindOwnedCard(save, "small_fire")->star, starBefore + 1);
        CHECK(prog.EvolveCardShape(save, "small_fire", 2, catalog));
        CHECK_EQ(prog.FindOwnedCard(save, "small_fire")->shape, 2);

        // Shop purchase
        bool boughtOne = false;
        for (const auto& g : prog.GetShopGoods()) {
            if (!g.IsCampShopItem() && !prog.IsShopItemSoldOut(save, g.id)) {
                CHECK(prog.BuyShopItem(save, g.id));
                boughtOne = true;
                break;
            }
        }
        CHECK(boughtOne);

        // Cookbook equip & stat bonus computation
        CHECK(!prog.GetCookbooks().empty());
        const std::string& cbId = prog.GetCookbooks().front().id;
        CHECK(prog.EquipCookbook(save, cbId));
        CHECK(prog.IsCookbookEquipped(save, cbId));
        const CookbookBonuses bonuses = prog.ComputeCookbookBonuses(save);
        CHECK(bonuses.equippedCount >= 1);

        // Battle victory settlement + Main task claim ("main_level_0" requires clearing cookie_island)
        const auto vic = prog.ApplyLevelVictoryRewards(save, "delicious_island", "cookie_island", true);
        CHECK(vic.applied);
        CHECK(vic.goldGranted > 0);
        CHECK(save.clearedLevels["cookie_island"] >= 1);
        CHECK(prog.EvaluateAndClaimTask(save, "main_level_0"));
        CHECK(prog.IsTaskClaimed(save, "main_level_0"));

        // Laboratory custom JSON loader
        LevelConfig customLv{};
        CHECK(prog.LoadCustomLevelFromJson(
            ProgressionSystem::BuildSampleLaboratoryLevelJson(), catalog, customLv, &err));
        CHECK(customLv.mapCols == 9);
        CHECK(!customLv.waves.empty());

        // Full 86-card showcase unlock
        prog.UnlockAllShowcase(save, catalog);
        CHECK_EQ(save.cards.size(), static_cast<size_t>(86));
        CHECK(prog.IsShowcaseUnlocked(save, catalog));
    }

    // 5. Full Phase 4 FvmGameApp 9-Map + Tower Cake + Town Panels + 86-Card Scrollable Ready Room flow!
    {
        AudioMixer mixer;
        AudioAssetManager audio(&fs, &mixer);
        CHECK(audio.Initialize());
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 64;
            out.height = 64;
            out.pixels.assign(64 * 64 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 32;
            tb.height = 16;
            tb.rgbaPixels.assign(32 * 16 * 4, 255);
            return tb;
        });

        FvmGameApp app(&fs, &mr, &sprites, &audio, &text);
        CHECK(app.Initialize());
        app.UnlockAllSandbox();
        CHECK_EQ(app.GetAvailableCardPool().size(), static_cast<size_t>(86));

        // Exercise World Map modal + all 7 Town Panels
        app.OpenWorldMapModal();
        app.Render();
        CHECK(mr.GetLastFrameQuadCount() > 10);
        app.CloseWorldMapModal();

        const TownPanelKind panels[] = {
            TownPanelKind::Package,
            TownPanelKind::Shop,
            TownPanelKind::CampShop,
            TownPanelKind::Craft,
            TownPanelKind::Cookbook,
            TownPanelKind::Task,
            TownPanelKind::InfoIsland,
            TownPanelKind::Laboratory,
        };
        InputState idle{};
        for (TownPanelKind pk : panels) {
            app.GetTownPanels().Open(pk);
            CHECK(app.GetTownPanels().IsOpen());
            app.Tick(idle, 60.0, "headless");
            app.Render();
            CHECK(mr.GetLastFrameQuadCount() > 10);
            app.GetTownPanels().Close();
        }

        // Exercise Magic Tower Cake (Normal + Hard)
        app.SetHardMode(true);
        app.EnterTowerCake();
        CHECK(app.GetCurrentRoom() == RoomId::TowerCake);
        app.SelectTowerNode(14);
        app.Render();
        CHECK(mr.GetLastFrameQuadCount() > 15);
        app.EnterReadyRoom();
        CHECK(app.GetCurrentRoom() == RoomId::Ready);

        // Scroll through 86-card Ready Room pool via wheel
        InputState wheelDown{};
        wheelDown.mouseX = 1100.0f;
        wheelDown.mouseY = 480.0f;
        wheelDown.wheelDeltaY = -3.0f;
        for (int i = 0; i < 8; ++i) {
            app.Tick(wheelDown, 60.0, "2in1");
        }
        app.Render();
        CHECK(app.StartBattle());
        CHECK(app.GetCurrentRoom() == RoomId::Battle);
        for (int i = 0; i < 60; ++i) {
            app.Tick(idle, 60.0, "2in1");
        }
        app.Render();

        // Exercise Undersea Vortex & Desert Trip chapters (both Normal & Hard) and assert
        // authoritative node.levelSprite (NEVER editor-default spr_salad_island_land!)
        app.SetHardMode(false);
        CHECK(app.SelectMap("undersea_vortex"));
        app.EnterMap();
        app.Render();
        app.SelectLevel("tuna_current");
        app.EnterReadyRoom();
        CHECK_EQ(app.GetActiveLevelConfig().mapSprite, std::string("spr_tuna_current"));
        CHECK(app.StartBattle());
        for (int i = 0; i < 60; ++i) {
            app.Tick(idle, 60.0, "phone");
        }
        app.Render();

        app.SetHardMode(true);
        CHECK(app.SelectMap("desert_trip"));
        app.EnterMap();
        app.SelectLevel("aloe_dune_daytime");
        app.EnterReadyRoom();
        CHECK_EQ(app.GetActiveLevelConfig().mapSprite, std::string("spr_aloe_dune_daytime"));
        CHECK(app.StartBattle());
        app.Render();
    }
}

// --- Stage 3B: Extended mechanism regression suites ------------------------

class TestGiantEnemy final : public EnemyBase {
public:
    TestGiantEnemy() {
        giantType = true;
    }
};

static void RegisterAllGameplayBehaviorsForTests() {
    RegisterDeliciousCardsAndBullets();
    RegisterPhase4CardsA();
    RegisterPhase4CardsB();
    RegisterSnowCardsAndBullets();
    RegisterDeliciousEnemies();
    RegisterPhase4EnemiesA();
    RegisterPhase4EnemiesB();
    RegisterSnowEnemies();
    RegisterAllMapObjects();
}

static void TestStage1CoreParity() {
    RegisterAllGameplayBehaviorsForTests();
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("stage1_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);

    DataCatalog catalog;
    ProgressionSystem prog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));
    CHECK(prog.LoadAll(fs, catalog, &err));

    // 1. UpstreamCardMeta.h counts & representative metadata.
    CHECK_EQ(sizeof(upstream::kCards) / sizeof(upstream::kCards[0]), static_cast<size_t>(86));
    CHECK_EQ(sizeof(upstream::kShapes) / sizeof(upstream::kShapes[0]), static_cast<size_t>(219));
    CHECK_EQ(sizeof(upstream::kSkills) / sizeof(upstream::kSkills[0]), static_cast<size_t>(86));
    int plusCount = 0;
    int nocturnalCount = 0;
    int lilypadCount = 0;
    int shieldOuterCount = 0;
    int coffeeCount = 0;
    for (const auto& cm : upstream::kCards) {
        if (cm.plusShapeThreshold > 0) ++plusCount;
        if (cm.nocturnalWakeShape > 0) ++nocturnalCount;
        if (std::strcmp(cm.plantType, "lilypad") == 0) ++lilypadCount;
        if (std::strcmp(cm.plantType, "shield_outer") == 0) ++shieldOuterCount;
        if (std::strcmp(cm.plantType, "coffee") == 0) ++coffeeCount;
    }
    CHECK_EQ(plusCount, 10);
    CHECK_EQ(nocturnalCount, 7);
    CHECK_EQ(lilypadCount, 1);
    CHECK_EQ(shieldOuterCount, 1);
    CHECK_EQ(coffeeCount, 6);
    CHECK_EQ(upstream::GetPlusShapeThreshold("large_fire"), 2);
    CHECK_EQ(upstream::GetPlusShapeThreshold("takoyaki"), 2);
    CHECK_EQ(upstream::GetPlusShapeThreshold("iron_fishbone"), 1);
    CHECK_EQ(upstream::GetNocturnalWakeShape("coffee_cup"), 1);
    CHECK_EQ(upstream::GetNocturnalWakeShape("ice_bucket_bomb"), 2);
    CHECK_EQ(upstream::GetNocturnalWakeShape("water_tea_cup"), 99);
    const upstream::ShapeMeta* lfShape0 = upstream::FindShapeMeta("large_fire", 0);
    CHECK(lfShape0 != nullptr);
    if (lfShape0) {
        CHECK_EQ(std::string(lfShape0->featureType), std::string("upgrade"));
        CHECK_EQ(std::string(lfShape0->targetCard), std::string("small_fire"));
    }

    const CardDef* wplateDef = catalog.FindCard("wooden_plate");
    const CardDef* melonDef = catalog.FindCard("melon_shield");
    const CardDef* corkDef = catalog.FindCard("wooden_cork");
    const CardDef* grassDef = catalog.FindCard("coffee_grounds");
    const CardDef* cottonDef = catalog.FindCard("cotton_candy");
    const CardDef* iceCreamDef = catalog.FindCard("ice_cream");
    const CardDef* sodaDef = catalog.FindCard("soda_bubble");
    const CardDef* smallFireDef = catalog.FindCard("small_fire");
    CHECK(wplateDef && wplateDef->layer == CardLayer::Base);
    CHECK(melonDef && melonDef->layer == CardLayer::Overlay);
    CHECK(corkDef && corkDef->layer == CardLayer::Floating);
    CHECK(grassDef && grassDef->layer == CardLayer::Floating);
    CHECK(cottonDef && cottonDef->layer == CardLayer::Floating);
    CHECK(iceCreamDef && iceCreamDef->layer == CardLayer::Floating);
    CHECK(sodaDef && sodaDef->layer == CardLayer::Floating);
    CHECK(smallFireDef && smallFireDef->skillField == "flame_produce");
    if (smallFireDef) {
        CHECK_NEAR(smallFireDef->skillValues[0], 25.0f);
        CHECK_NEAR(smallFireDef->skillValues[8], 48.0f);
    }

    // 2. DataCatalog LoadLevel frame units + independent dual BOSS HP modifiers.
    LevelConfig cookieCfg{};
    CHECK(catalog.LoadLevel(fs, "cookie_island.json", cookieCfg, true, &err));
    CHECK_EQ(cookieCfg.minWaveFrames, 240);
    CHECK_EQ(cookieCfg.maxWaveFrames, 1500);
    CHECK(cookieCfg.waves.size() > 0 && cookieCfg.waves[0].subwaves.size() > 0);
    if (!cookieCfg.waves.empty() && !cookieCfg.waves[0].subwaves.empty()) {
        CHECK_EQ(cookieCfg.waves[0].subwaves[0].minWaveFrames, cookieCfg.minWaveFrames);
        CHECK_EQ(cookieCfg.waves[0].subwaves[0].maxWaveFrames, cookieCfg.maxWaveFrames);
    }
    LevelConfig towerCfg{};
    CHECK(catalog.LoadLevel(fs, "tower/tower-32-2_hard.json", towerCfg, true, &err));
    const WaveConfig* dualBossWave = nullptr;
    for (const auto& wc : towerCfg.waves) {
        if (!wc.bossId.empty() && !wc.boss2Id.empty()) {
            dualBossWave = &wc;
            break;
        }
    }
    CHECK(dualBossWave != nullptr);
    if (dualBossWave != nullptr) {
        CHECK_EQ(dualBossWave->bossId, std::string("iron_man_mouse"));
        CHECK_EQ(dualBossWave->boss2Id, std::string("spider_man_mouse"));
        CHECK_NEAR(dualBossWave->boss1HpModify, 5.0f);
        CHECK_NEAR(dualBossWave->boss2HpModify, 4.0f);
        CHECK(dualBossWave->isBoss);
        CHECK(!dualBossWave->subwaves.empty());
        if (!dualBossWave->subwaves.empty()) {
            bool foundBoss1 = false;
            bool foundBoss2 = false;
            bool foundNormal = false;
            for (const auto& sp : dualBossWave->subwaves[0].spawns) {
                if (sp.enemyId == "iron_man_mouse" && sp.isBoss) {
                    foundBoss1 = true;
                    CHECK_NEAR(sp.hpMultiplier, 5.0f); // NOT hp_modify(2.0) * 5.0
                } else if (sp.enemyId == "spider_man_mouse" && sp.isBoss) {
                    foundBoss2 = true;
                    CHECK_EQ(sp.row, -1);
                    CHECK_NEAR(sp.hpMultiplier, 4.0f);
                } else if (!sp.isBoss) {
                    foundNormal = true;
                    CHECK_NEAR(sp.hpMultiplier, 2.0f);
                }
            }
            CHECK(foundBoss1);
            CHECK(foundBoss2);
            CHECK(foundNormal);
        }
    }

    // 3. RowGuard wake/charge/ignore lists, extra guard cat-loss semantics, defeat boundary.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.EnableRowGuards(true);
        CHECK(w.AreRowGuardsEnabled());
        CHECK_EQ(w.GetRowGuards().size(), static_cast<size_t>(7));
        const EntityId moleId = w.SpawnEnemy("mole", 1, 700.0f);
        CHECK(moleId != kInvalidEntityId);
        w.Step();
        CHECK(w.FindEnemy(moleId) != nullptr);
        CHECK(w.GetRowGuards()[1].state == RowGuardState::Idle); // target_ignore

        // Guard ignores hercules even after being woken by another target.
        const EntityId wakeId = w.SpawnEnemy("normal_mouse", 0, 700.0f);
        CHECK(wakeId != kInvalidEntityId);
        w.Step();
        CHECK(w.FindEnemy(wakeId) == nullptr);
        CHECK(w.GetRowGuards()[0].state != RowGuardState::Idle);
        const EntityId hercId = w.SpawnEnemy("hercules", 0, 700.0f);
        CHECK(hercId != kInvalidEntityId);
        w.Step();
        CHECK(w.FindEnemy(hercId) != nullptr); // ignore_list: no kill
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.EnableRowGuards(true);
        w.SpawnExtraRowGuard(0, 600.0f, 4.0f, "spr_cat");
        CHECK_EQ(w.GetRowGuards().size(), static_cast<size_t>(8));
        CHECK_EQ(w.GetCatLossCount(), 0);
        for (int i = 0; i < 430 && w.GetRowGuards().size() > 7; ++i) {
            w.Step();
        }
        CHECK_EQ(w.GetRowGuards().size(), static_cast<size_t>(7));
        CHECK_EQ(w.GetCatLossCount(), 0);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.EnableRowGuards(true);
        const EntityId eid = w.SpawnEnemy("normal_mouse", 2, 700.0f);
        CHECK(eid != kInvalidEntityId);
        w.Step();
        CHECK(w.FindEnemy(eid) == nullptr);
        CHECK(w.GetRowGuards()[2].state == RowGuardState::Awake);
    }
    {
        // kDefeatBoundary == 545 and mouse_train_1 exception.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.SpawnEnemy("normal_mouse", 2, 548.0f);
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::InProgress);
        w.SpawnEnemy("normal_mouse", 3, 544.0f);
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::Defeat);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        CHECK(w.SpawnEnemy("mouse_train_1", 2, 540.0f) != kInvalidEntityId);
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::InProgress);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.EnableRowGuards(true);
        CHECK(w.SpawnEnemy("normal_mouse", 2, 540.0f) != kInvalidEntityId);
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::InProgress); // guard protects/kills
    }
    const char* bypassGuards[] = {"hercules", "thor", "war_god"};
    for (const char* bid : bypassGuards) {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.EnableRowGuards(true);
        const EntityId bidId = w.SpawnEnemy(bid, 2, 540.0f);
        CHECK(bidId != kInvalidEntityId);
        if (EnemyBase* be = w.FindEnemy(bidId)) {
            be->x = 540.0f;
            be->y = w.GridToWorld(0, 2).y;
            be->gridRow = 2;
        }
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::Defeat);
    }

    // 4. Time-limit defeat and hp_ratio early wave spawning (0.2 / 0.5).
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        lv.timeLimitSec = 1.0f;
        w.InitializeLevel(lv, {});
        CHECK_EQ(w.GetRemainingTimeFrames(), 60);
        for (int i = 0; i < 59; ++i) w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::InProgress);
        CHECK_EQ(w.GetRemainingTimeFrames(), 1);
        w.Step();
        CHECK(w.GetOutcome() == BattleOutcome::Defeat);
        CHECK_EQ(w.GetRemainingTimeFrames(), 0);
    }
    const auto testHpRatio = [&](float ratio, float livingAboveThreshold, float livingBelowThreshold) {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        lv.firstWaveDelaySec = 0.0f;
        lv.totalWaves = 1;
        WaveConfig wc;
        wc.waveIndex = 1;
        wc.isBoss = false;
        SubWaveConfig s0;
        s0.minWaveFrames = 240;
        s0.maxWaveFrames = 1500;
        s0.spawns.push_back({"normal_mouse", 2, 0, 1.0f, false});
        SubWaveConfig s1;
        s1.minWaveFrames = 240;
        s1.maxWaveFrames = 1500;
        s1.delayFrames = 1500;
        s1.spawns.push_back({"normal_mouse", 3, 0, 1.0f, false});
        wc.subwaves.push_back(s0);
        wc.subwaves.push_back(s1);
        lv.waves.push_back(wc);
        lv.minWaveFrames = 240;
        lv.maxWaveFrames = 1500;
        w.InitializeLevel(lv, {});
        w.SetDifficultyHpRatio(ratio);
        w.Step(); // spawn subwave 0; countdown becomes 1500
        CHECK_EQ(w.GetEnemies().size(), static_cast<size_t>(1));
        for (int i = 0; i < 300; ++i) w.Step(); // countdown -> 1200 (< 1260)
        CHECK_EQ(w.GetEnemies().size(), static_cast<size_t>(1));
        EnemyBase* first = nullptr;
        for (auto& up : w.GetEnemies()) { first = up.get(); break; }
        CHECK(first != nullptr);
        if (!first) return;
        first->hp = livingAboveThreshold;
        for (int i = 0; i < 5; ++i) w.Step();
        CHECK_EQ(w.GetEnemies().size(), static_cast<size_t>(1)); // above threshold: no fast-forward
        first = nullptr;
        for (auto& up : w.GetEnemies()) {
            if (up && up->alive && up->hp > 0.0f) { first = up.get(); break; }
        }
        CHECK(first != nullptr);
        if (!first) return;
        first->hp = livingBelowThreshold;
        // Trigger next Step sets waveCountdown_=30 then decrements; second spawn after ~30 steps.
        for (int i = 0; i < 40; ++i) w.Step();
        CHECK_EQ(w.GetEnemies().size(), static_cast<size_t>(2));
    };
    testHpRatio(0.2f, 40.0f, 10.0f);
    testHpRatio(0.5f, 60.0f, 40.0f);

    // 5. plus_card_map dynamic +50 cost and restore on shovel/enemy destroy.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        CardSlotSelection sel{};
        sel.cardId = "takoyaki";
        sel.shape = 1;
        sel.star = 3;
        sel.skill = 0;
        sel.maxCooldown = 0;
        const CardDef* takoDef = catalog.FindCard("takoyaki");
        CHECK(takoDef != nullptr);
        const int baseCost = takoDef ? takoDef->GetShape(1).cost[3] : 0;
        w.InitializeLevel(lv, {sel});
        CHECK_EQ(w.GetEffectiveSlotCost(0), baseCost);
        CHECK(w.SpawnCardDirect("takoyaki", 1, 1, 1, 3) != kInvalidEntityId);
        CHECK_EQ(w.GetEffectiveSlotCost(0), baseCost + 50);
        CHECK(w.SpawnCardDirect("takoyaki", 2, 1, 1, 3) != kInvalidEntityId);
        CHECK_EQ(w.GetEffectiveSlotCost(0), baseCost + 100);
        CHECK(w.ShovelCell(1, 1));
        CHECK_EQ(w.GetEffectiveSlotCost(0), baseCost + 50);
        CHECK_EQ(w.DestroyCardsInCellByEnemy(2, 1, true), 1);
        CHECK_EQ(w.GetEffectiveSlotCost(0), baseCost);
    }

    // 6. Upgrade replacement preserves other layers and does not count card loss.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, 3);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId baseId = w.SpawnCardDirect("wooden_plate", 2, 3, 0, 3);
        const EntityId oldMainId = w.SpawnCardDirect("small_fire", 2, 3, 0, 3);
        CHECK(baseId != kInvalidEntityId);
        CHECK(oldMainId != kInvalidEntityId);
        CHECK(w.CanPlaceCard("large_fire", 2, 3, 0));
        const EntityId newMainId = w.SpawnCardDirect("large_fire", 2, 3, 0, 3);
        CHECK(newMainId != kInvalidEntityId);
        CHECK(w.FindCard(oldMainId) == nullptr);
        CHECK(w.GetCell(2, 3)->cardLayers[static_cast<int>(CardLayer::Base)] == baseId);
        CHECK(w.GetCell(2, 3)->cardLayers[static_cast<int>(CardLayer::Main)] == newMainId);
        CHECK_EQ(w.GetCardLossCount(), 0);
        // Another real upgrade pair on land.
        const EntityId dblId = w.SpawnCardDirect("double_long_bao", 3, 1, 0, 3);
        CHECK(dblId != kInvalidEntityId);
        const EntityId gatlinId = w.SpawnCardDirect("gatlin_long_bao", 3, 1, 0, 3);
        CHECK(gatlinId != kInvalidEntityId);
        CHECK(w.FindCard(dblId) == nullptr);
        CHECK_EQ(w.GetCardLossCount(), 0);
    }

    // 7. Daytime nocturnal sleep + CoffeeGrounds shape ranges without thawing frozenTimer.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, 3);
        lv.timeFeature = LevelTimeFeature::Daytime;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId cc0 = w.SpawnCardDirect("coffee_cup", 1, 1, 0, 3);
        const EntityId cc1 = w.SpawnCardDirect("coffee_cup", 2, 1, 1, 3);
        const EntityId cp0 = w.SpawnCardDirect("coffee_pot", 3, 1, 0, 3);
        const EntityId cp1 = w.SpawnCardDirect("coffee_pot", 4, 1, 1, 3);
        const EntityId ib0 = w.SpawnCardDirect("ice_bucket_bomb", 5, 1, 0, 3);
        const EntityId ib2 = w.SpawnCardDirect("ice_bucket_bomb", 6, 1, 2, 3);
        const EntityId kb0 = w.SpawnCardDirect("kettle_bomb", 1, 4, 0, 3);
        const EntityId kb2 = w.SpawnCardDirect("kettle_bomb", 2, 4, 2, 3);
        const EntityId wt0 = w.SpawnCardDirect("water_tea_cup", 1, 3, 0, 3);
        CHECK(cc0 != kInvalidEntityId && cc1 != kInvalidEntityId);
        CHECK(cp0 != kInvalidEntityId && cp1 != kInvalidEntityId);
        CHECK(ib0 != kInvalidEntityId && ib2 != kInvalidEntityId);
        CHECK(kb0 != kInvalidEntityId && kb2 != kInvalidEntityId);
        CHECK(wt0 != kInvalidEntityId);
        CHECK(w.FindCard(cc0) && w.FindCard(cc0)->state == CardState::Sleep);
        CHECK(w.FindCard(cc1) && w.FindCard(cc1)->state != CardState::Sleep);
        CHECK(w.FindCard(cp0) && w.FindCard(cp0)->state == CardState::Sleep);
        CHECK(w.FindCard(cp1) && w.FindCard(cp1)->state != CardState::Sleep);
        CHECK(w.FindCard(ib0) && w.FindCard(ib0)->state == CardState::Sleep);
        CHECK(w.FindCard(ib2) && w.FindCard(ib2)->state != CardState::Sleep);
        CHECK(w.FindCard(kb0) && w.FindCard(kb0)->state == CardState::Sleep);
        CHECK(w.FindCard(kb2) && w.FindCard(kb2)->state != CardState::Sleep);
        CHECK(w.FindCard(wt0) && w.FindCard(wt0)->state == CardState::Sleep);
    }
    const auto testCoffeeWake = [&](int shape, int nearCol, int nearRow, int farCol, int farRow,
                                    bool expectFarWoken) {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Daytime;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId nearId = w.SpawnCardDirect("small_fire", nearCol, nearRow, 0, 3);
        const EntityId farId = w.SpawnCardDirect("small_fire", farCol, farRow, 0, 3);
        CardBase* nearCard = w.FindCard(nearId);
        CardBase* farCard = w.FindCard(farId);
        CHECK(nearCard != nullptr && farCard != nullptr);
        if (!nearCard || !farCard) return;
        nearCard->state = CardState::Sleep;
        nearCard->awakeBuffTimer = 0;
        nearCard->frozenTimer = 120;
        nearCard->isFrozen = true;
        farCard->state = CardState::Sleep;
        farCard->awakeBuffTimer = 0;
        farCard->frozenTimer = 120;
        farCard->isFrozen = true;
        const EntityId cgId = w.SpawnCardDirect("coffee_grounds", 3, 2, shape, 3);
        CHECK(cgId != kInvalidEntityId);
        CardBase* cg = w.FindCard(cgId);
        CHECK(cg != nullptr);
        if (!cg) return;
        cg->OnStep(w);
        CHECK(nearCard->state == CardState::Idle);
        CHECK(nearCard->awakeBuffTimer > 0);
        CHECK_EQ(nearCard->frozenTimer, 120);
        CHECK(nearCard->isFrozen);
        if (expectFarWoken) {
            CHECK(farCard->state == CardState::Idle);
            CHECK(farCard->awakeBuffTimer > 0);
        } else {
            CHECK(farCard->state == CardState::Sleep);
            CHECK_EQ(farCard->awakeBuffTimer, 0);
        }
        CHECK_EQ(farCard->frozenTimer, 120);
        CHECK(farCard->isFrozen);
    };
    testCoffeeWake(0, 3, 2, 0, 0, false);
    testCoffeeWake(1, 4, 3, 0, 0, false);
    testCoffeeWake(2, 5, 5, 0, 0, true);

    // 8. Floating cannot be eaten; dwarf cannot be placed on water and is eaten only by giantType.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.RegisterCardDef(MakeCardDef("test_float_card", CardLayer::Floating, AttackType::Support,
                                      "normal", 50.0f, 25, 0, 0));
        const EntityId floatId = w.SpawnCardDirect("test_float_card", 3, 2, 0, 3);
        CHECK(floatId != kInvalidEntityId);
        CardBase* floatCard = w.FindCard(floatId);
        CHECK(floatCard && floatCard->layer == CardLayer::Floating);
        w.RegisterEnemyDef(MakeEnemyDef("plain_skimmer", 100, 0, 0.3f, 10, 36, 90));
        const EntityId eid = w.SpawnEnemy("plain_skimmer", 2, w.GridToWorld(3, 2).x + 70.0f);
        CHECK(eid != kInvalidEntityId);
        for (int i = 0; i < 120; ++i) w.Step();
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(floatCard->alive);
        CHECK_NEAR(floatCard->hp, 50.0f);
        CHECK(e != nullptr);
        if (e) CHECK(e->state == EnemyState::Normal);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, 3);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        // Water cell, even with wooden_plate base, rejects dwarf.
        const EntityId plateId = w.SpawnCardDirect("wooden_plate", 2, 3, 0, 3);
        CHECK(plateId != kInvalidEntityId);
        CHECK(!w.CanPlaceCard("mouse_clip", 2, 3, 0));
        CHECK(w.CanPlaceCard("mouse_clip", 2, 1, 0));

        BattleWorld w2;
        catalog.PopulateBattleWorld(w2);
        LevelConfig lv2 = MakeLevel(9, 7, -1);
        lv2.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv2);
        w2.InitializeLevel(lv2, {});
        CardDef dwarfDef = MakeCardDef("test_dwarf_card", CardLayer::Main, AttackType::Defense,
                                       "normal", 400.0f, 50, 0, 0);
        dwarfDef.shapes[0].featureType = "dwarf";
        w2.RegisterCardDef(dwarfDef);
        w2.RegisterEnemyDef(MakeEnemyDef("test_plain_eater", 500, 0, 0.3f, 50, 10, 90));
        w2.RegisterEnemyDef(MakeEnemyDef("test_giant_eater", 500, 0, 0.3f, 50, 10, 90));
        BehaviorRegistry::Instance().RegisterEnemy(
            "test_giant_eater", []() { return std::make_unique<TestGiantEnemy>(); });
        const EntityId dwarfId = w2.SpawnCardDirect("test_dwarf_card", 3, 2, 0, 3);
        CHECK(dwarfId != kInvalidEntityId);
        const float cardX = w2.GridToWorld(3, 2).x;
        const EntityId plainId = w2.SpawnEnemy("test_plain_eater", 2, cardX + 80.0f);
        const EntityId giantId = w2.SpawnEnemy("test_giant_eater", 2, cardX + 80.0f);
        CHECK(plainId != kInvalidEntityId && giantId != kInvalidEntityId);
        for (int i = 0; i < 30; ++i) w2.Step();
        EnemyBase* plain = w2.FindEnemy(plainId);
        EnemyBase* giant = w2.FindEnemy(giantId);
        CardBase* dwarf = w2.FindCard(dwarfId);
        CHECK(plain != nullptr && plain->state == EnemyState::Normal);
        CHECK(giant != nullptr && giant->state == EnemyState::Attack);
        CHECK(dwarf != nullptr && dwarf->hp < dwarf->maxHp);
    }

    // 9. Skill scaling: small_fire flameProduce 25->48, cooldown skill scaled exactly once.
    {
        SaveData sd{};
        sd.maxSkillLevel = 8;
        sd.activeDeck = {"toast_bread"};
        CHECK(prog.UnlockCard(sd, "toast_bread", catalog, 3, 0));
        if (OwnedCardSave* oc = prog.FindOwnedCardMutable(sd, "toast_bread")) {
            oc->skill = 8;
        }
        auto slots = prog.BuildBattleDeckSlots(sd, catalog);
        CHECK_EQ(slots.size(), static_cast<size_t>(1));
        const CardDef* toastDef = catalog.FindCard("toast_bread");
        CHECK(toastDef != nullptr);
        const int baseCd = toastDef ? toastDef->GetShape(0).cooldown[3] : 0;
        const int expectedCd = toastDef
            ? std::max(30, static_cast<int>(std::lround(
                  static_cast<float>(baseCd) * toastDef->ComputeSkillRatio(8))))
            : 0;
        CHECK_EQ(slots[0].skill, 8);
        CHECK_EQ(slots[0].maxCooldown, baseCd); // BuildBattleDeckSlots must not pre-scale
        CHECK_EQ(expectedCd, 720);
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        lv.startingFlame = 500;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, slots);
        CHECK_EQ(w.GetSlots()[0].maxCooldown, expectedCd);
        const EntityId placedId = w.PlaceCardFromSlot(0, 2, 2);
        CHECK(placedId != kInvalidEntityId);
        CHECK_EQ(w.GetSlots()[0].cooldownRemaining, expectedCd); // strictly single scaling

        CardSlotSelection zeroMax{};
        zeroMax.cardId = "toast_bread";
        zeroMax.shape = 0;
        zeroMax.star = 3;
        zeroMax.skill = 8;
        zeroMax.maxCooldown = 0;
        w.InitializeLevel(lv, {zeroMax});
        CHECK_EQ(w.GetSlots()[0].maxCooldown, expectedCd);

        CardSlotSelection sf{};
        sf.cardId = "small_fire";
        sf.shape = 0;
        sf.star = 3;
        sf.skill = 0;
        w.InitializeLevel(lv, {sf});
        const EntityId sf0 = w.SpawnCardDirect("small_fire", 0, 1, 0, 3, 0);
        const EntityId sf8 = w.SpawnCardDirect("small_fire", 1, 1, 0, 3, 8);
        CHECK(sf0 != kInvalidEntityId && sf8 != kInvalidEntityId);
        CHECK_EQ(w.FindCard(sf0)->flameProduce, 25);
        CHECK_EQ(w.FindCard(sf8)->flameProduce, 48);
    }

    // 10. Shovel & bomb self-destruct do not increment cardLoss; eaten card does.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        CHECK(w.SpawnCardDirect("small_fire", 2, 2, 0, 3) != kInvalidEntityId);
        CHECK(w.ShovelCell(2, 2));
        CHECK_EQ(w.GetCardLossCount(), 0);
        CHECK(w.SpawnCardDirect("coke_bomb", 3, 2, 0, 3) != kInvalidEntityId);
        for (int i = 0; i < 70; ++i) w.Step();
        CHECK_EQ(w.GetCardLossCount(), 0);
        w.RegisterEnemyDef(MakeEnemyDef("test_biter", 100, 0, 0.0f, 60, 5, 100));
        const EntityId victimId = w.SpawnCardDirect("small_fire", 4, 2, 0, 3);
        CHECK(victimId != kInvalidEntityId);
        CHECK(w.SpawnEnemy("test_biter", 2, w.GridToWorld(4, 2).x + 80.0f) != kInvalidEntityId);
        for (int i = 0; i < 30 && w.FindCard(victimId) != nullptr; ++i) w.Step();
        CHECK(w.FindCard(victimId) == nullptr);
        CHECK_EQ(w.GetCardLossCount(), 1);
    }
}

static void TestStage2DeliciousParity() {
    auto& reg = BehaviorRegistry::Instance();
    RegisterDeliciousCardsAndBullets();
    const size_t cardsBefore = reg.CardCount();
    RegisterDeliciousCardsAndBullets(); // idempotent re-registration
    CHECK(reg.CardCount() >= cardsBefore);
    CHECK(reg.HasCard("ice_long_bao"));
    CHECK(reg.HasCard("brazier"));
    CHECK(reg.HasBullet("icelongbao"));
    CHECK(reg.CreateCard("ice_long_bao") != nullptr);

    RegisterAllGameplayBehaviorsForTests();
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("stage2_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);
    DataCatalog catalog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));

    // 1. Ice long bao 2-stage brazier ignition: stage 1 normal no slow, stage 2 fire * brazier.atk.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId b1 = w.SpawnCardDirect("brazier", 1, 2, 0, 3);
        const EntityId b2 = w.SpawnCardDirect("brazier", 2, 2, 0, 3);
        CHECK(b1 != kInvalidEntityId && b2 != kInvalidEntityId);
        CardBase* brazier = w.FindCard(b1);
        CHECK(brazier != nullptr);
        const float mult = brazier ? brazier->atk : 2.0f;
        const WorldPos rowPos = w.GridToWorld(0, 2);
        const EntityId bulletId = w.SpawnBullet("icelongbao", rowPos.x, rowPos.y, 2, 10.0f, DamageType::Ice);
        CHECK(bulletId != kInvalidEntityId);
        bool sawStage1 = false;
        bool sawStage2 = false;
        for (int i = 0; i < 120 && !sawStage2; ++i) {
            w.Step();
            const BulletBase* b = nullptr;
            for (const auto& up : w.GetBullets()) {
                if (up && up->id == bulletId) { b = up.get(); break; }
            }
            if (!b) break;
            if (b->burnt == 1 && !sawStage1) {
                sawStage1 = true;
                CHECK(b->damageType == DamageType::Normal);
                CHECK_EQ(b->spriteName, std::string("spr_xiaolongbao_bullet"));
                CHECK_NEAR(b->damage, 10.0f);
            }
            if (b->burnt >= 2) {
                sawStage2 = true;
                CHECK(b->damageType == DamageType::Fire);
                CHECK_EQ(b->spriteName, std::string("spr_fire_bullet"));
                CHECK_NEAR(b->damage, 10.0f * mult);
            }
        }
        CHECK(sawStage1);
        CHECK(sawStage2);
    }
    {
        // brazier shape 1 HP is 250 (already includes authored scaling; must not *5 again).
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bz1 = w.SpawnCardDirect("brazier", 2, 2, 1, 3);
        CHECK(bz1 != kInvalidEntityId);
        CardBase* bc = w.FindCard(bz1);
        CHECK(bc != nullptr);
        if (bc) {
            CHECK_NEAR(bc->hp, 250.0f);
            CHECK_NEAR(bc->maxHp, 250.0f);
        }
    }

    // 2. triple_wine_rack shape bullet counts 3 / 4 / 6.
    for (int shape = 0; shape <= 2; ++shape) {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        w.RegisterEnemyDef(MakeEnemyDef("rack_dummy", 10000, 0, 0.0f, 10, 36, 90));
        CHECK(w.SpawnEnemy("rack_dummy", 3, w.GridToWorld(7, 3).x) != kInvalidEntityId);
        const EntityId cardId = w.SpawnCardDirect("triple_wine_rack", 1, 3, shape, 3);
        CHECK(cardId != kInvalidEntityId);
        CardBase* card = w.FindCard(cardId);
        CHECK(card != nullptr);
        if (card) card->OnAttack(w);
        const size_t expected = (shape == 0) ? 3u : ((shape == 1) ? 4u : 6u);
        CHECK_EQ(w.GetBullets().size(), expected);
    }

    // 3. wooden_plate shape 2 water neighbor derivation without infinite recursion.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        for (int r = 2; r <= 4; ++r) {
            for (int c = 0; c < lv.mapCols; ++c) lv.grid[r][c].terrain = TerrainType::Water;
        }
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId baseId = w.SpawnCardDirect("wooden_plate", 4, 3, 2, 3);
        CHECK(baseId != kInvalidEntityId);
        CHECK_EQ(w.GetCards().size(), static_cast<size_t>(3));
        for (int r = 2; r <= 4; ++r) {
            CHECK(w.GetCell(4, r)->cardLayers[static_cast<int>(CardLayer::Base)] != kInvalidEntityId);
        }
        for (const auto& up : w.GetCards()) {
            CHECK_EQ(up->shape, 2);
        }
    }

    // 4. coke_bomb s2 burn field, kettle_bomb s2 spr_xiaoming_ice slow field, fishbone vehicle no cardLoss.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bombId = w.SpawnCardDirect("coke_bomb", 3, 2, 2, 3);
        CHECK(bombId != kInvalidEntityId);
        CardBase* bomb = w.FindCard(bombId);
        CHECK(bomb && bomb->invincible);
        for (int i = 0; i < 60 && w.FindCard(bombId) != nullptr; ++i) w.Step();
        CHECK(w.FindCard(bombId) == nullptr);
        CHECK_EQ(w.GetCardLossCount(), 0);
        bool foundBurn = false;
        for (const auto& b : w.GetBullets()) {
            if (b && b->bulletId == "burn_effect") {
                foundBurn = true;
                CHECK_EQ(b->spriteName, std::string("spr_burn_effect"));
            }
        }
        CHECK(foundBurn);
        w.RegisterEnemyDef(MakeEnemyDef("burn_dummy", 5000, 0, 0.0f, 10, 36, 90));
        const EntityId dummyId = w.SpawnEnemy("burn_dummy", 2, w.GridToWorld(4, 2).x);
        CHECK(dummyId != kInvalidEntityId);
        for (int i = 0; i < 12; ++i) w.Step();
        EnemyBase* dummy = w.FindEnemy(dummyId);
        CHECK(dummy != nullptr && dummy->hp < 5000.0f);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bombId = w.SpawnCardDirect("kettle_bomb", 3, 2, 2, 3);
        CHECK(bombId != kInvalidEntityId);
        CardBase* bomb = w.FindCard(bombId);
        CHECK(bomb && bomb->invincible);
        for (int i = 0; i < 48 && w.FindCard(bombId) != nullptr; ++i) w.Step();
        CHECK(w.FindCard(bombId) == nullptr);
        CHECK_EQ(w.GetCardLossCount(), 0);
        bool foundIceField = false;
        for (const auto& b : w.GetBullets()) {
            if (b && b->bulletId == "kettle_slowdown_effect") {
                foundIceField = true;
                CHECK_EQ(b->spriteName, std::string("spr_xiaoming_ice"));
            }
        }
        CHECK(foundIceField);
        w.RegisterEnemyDef(MakeEnemyDef("ice_dummy", 5000, 0, 0.0f, 10, 36, 90));
        const EntityId dummyId = w.SpawnEnemy("ice_dummy", 2, w.GridToWorld(4, 2).x);
        CHECK(dummyId != kInvalidEntityId);
        for (int i = 0; i < 12; ++i) w.Step();
        EnemyBase* dummy = w.FindEnemy(dummyId);
        CHECK(dummy != nullptr && dummy->isSlowdown);
        if (dummy) CHECK(dummy->iceTimer >= 550);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId fishId = w.SpawnCardDirect("fishbone", 3, 2, 0, 3);
        CHECK(fishId != kInvalidEntityId);
        const WorldPos cardPos = w.GridToWorld(3, 2);
        const EntityId vehId = w.SpawnEnemy("engineering_vehicle_mouse", 2, cardPos.x + 30.0f);
        CHECK(vehId != kInvalidEntityId);
        w.Step();
        CHECK(w.FindCard(fishId) == nullptr);
        CHECK(w.FindEnemy(vehId) == nullptr);
        CHECK_EQ(w.GetCardLossCount(), 0);
    }

    // 5. Seven Delicious feature mice state machines.
    {
        // Skateboard: blocked by chocolate_bread, vaults normal toast_bread.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId choc = w.SpawnCardDirect("chocolate_bread", 2, 2, 0, 3);
        CHECK(choc != kInvalidEntityId);
        const float chocX = w.GridToWorld(2, 2).x;
        const EntityId skId = w.SpawnEnemy("skateboard_mouse", 2, chocX + 65.0f);
        CHECK(skId != kInvalidEntityId);
        w.Step();
        EnemyBase* sk = w.FindEnemy(skId);
        CHECK(sk != nullptr);
        if (sk) {
            CHECK_NEAR(sk->moveSpeed, 0.30f);
            CHECK_EQ(sk->spriteName, std::string("spr_skateboard_mouse"));
            CHECK(sk->x > chocX);
        }
        CHECK(w.FindCard(choc) != nullptr);

        BattleWorld wv;
        catalog.PopulateBattleWorld(wv);
        LevelConfig lv2 = MakeLevel(9, 7, -1);
        lv2.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv2);
        wv.InitializeLevel(lv2, {});
        const EntityId toast = wv.SpawnCardDirect("toast_bread", 2, 2, 0, 3);
        CHECK(toast != kInvalidEntityId);
        const float toastX = wv.GridToWorld(2, 2).x;
        const EntityId sk2Id = wv.SpawnEnemy("skateboard_mouse", 2, toastX + 65.0f);
        CHECK(sk2Id != kInvalidEntityId);
        wv.Step();
        EnemyBase* sk2 = wv.FindEnemy(sk2Id);
        CHECK(sk2 != nullptr);
        if (sk2) {
            CHECK_NEAR(sk2->moveSpeed, 0.30f);
            CHECK_EQ(sk2->spriteName, std::string("spr_skateboard_mouse"));
            CHECK(sk2->x < toastX - 50.0f);
        }
    }
    {
        // Zombie with flower pot: shield break -> drop -> enraged atkCycle 18.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId zId = w.SpawnEnemy("zombie_with_flower_pot", 2, 1200.0f);
        CHECK(zId != kInvalidEntityId);
        EnemyBase* z = w.FindEnemy(zId);
        CHECK(z != nullptr);
        if (z) {
            CHECK_NEAR(z->shieldHp, 80.0f);
            CHECK_EQ(z->atkCycle, 36);
            z->OnTakeDamage(w, 80.0f, DamageType::Normal);
            CHECK_NEAR(z->shieldHp, 0.0f);
            CHECK_EQ(z->atkCycle, 18);
            CHECK_EQ(z->spriteName, std::string("spr_zombie_with_flower_pot_drop"));
            for (int i = 0; i < 61; ++i) w.Step();
            z = w.FindEnemy(zId);
            CHECK(z != nullptr);
            if (z) {
                CHECK_EQ(z->atkCycle, 18);
                CHECK_EQ(z->spriteName, std::string("spr_zombie_with_flower_pot"));
                CHECK(z->state == EnemyState::Normal);
            }
        }
    }
    {
        // Machine mouse: killed during 60-frame fuse cancels explosion; expiry explodes.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const WorldPos cpos = w.GridToWorld(4, 2);
        const EntityId cardId = w.SpawnCardDirect("small_fire", 4, 2, 0, 3);
        CHECK(cardId != kInvalidEntityId);
        const EntityId mId = w.SpawnEnemy("machine_mouse", 2, cpos.x + 50.0f);
        CHECK(mId != kInvalidEntityId);
        EnemyBase* m = w.FindEnemy(mId);
        CHECK(m != nullptr);
        if (m) m->state = EnemyState::Attack;
        for (int i = 0; i < 15; ++i) w.Step();
        m = w.FindEnemy(mId);
        CHECK(m != nullptr);
        if (m) m->OnTakeDamage(w, 1000.0f, DamageType::TrueDamage);
        for (int i = 0; i < 80; ++i) w.Step();
        CHECK(w.FindEnemy(mId) == nullptr);
        CHECK(w.FindCard(cardId) != nullptr);

        BattleWorld w2;
        catalog.PopulateBattleWorld(w2);
        LevelConfig lv2 = MakeLevel(9, 7, -1);
        lv2.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv2);
        w2.InitializeLevel(lv2, {});
        const WorldPos cpos2 = w2.GridToWorld(4, 2);
        const EntityId card2Id = w2.SpawnCardDirect("small_fire", 4, 2, 0, 3);
        CHECK(card2Id != kInvalidEntityId);
        const EntityId m2Id = w2.SpawnEnemy("machine_mouse", 2, cpos2.x + 50.0f);
        CHECK(m2Id != kInvalidEntityId);
        EnemyBase* m2 = w2.FindEnemy(m2Id);
        CHECK(m2 != nullptr);
        if (m2) m2->state = EnemyState::Attack;
        for (int i = 0; i < 70; ++i) w2.Step();
        CHECK(w2.FindEnemy(m2Id) == nullptr);
        CHECK(w2.FindCard(card2Id) == nullptr);
    }
    {
        // Diver mouse: submerged immune to straight/Ice but takes Lobbed.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, 2);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId dId = w.SpawnEnemy("diver_mouse", 2, w.GridToWorld(4, 2).x);
        CHECK(dId != kInvalidEntityId);
        for (int i = 0; i < 64; ++i) w.Step();
        EnemyBase* d = w.FindEnemy(dId);
        CHECK(d != nullptr);
        if (d) {
            CHECK_EQ(d->spriteName, std::string("spr_diver_mouse"));
            const float hp0 = d->hp;
            const float normalDealt = d->OnTakeDamage(w, 25.0f, DamageType::Normal);
            CHECK_NEAR(normalDealt, 0.0f);
            CHECK_NEAR(d->hp, hp0);
            const float iceDealt = d->OnTakeDamage(w, 25.0f, DamageType::Ice);
            CHECK_NEAR(iceDealt, 0.0f);
            CHECK_NEAR(d->hp, hp0);
            const float lobDealt = d->OnTakeDamage(w, 25.0f, DamageType::Lobbed);
            CHECK(lobDealt > 0.0f);
            CHECK(d->hp < hp0);
        }
    }
    {
        // Frog prince enters water -> frog form.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, 2);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId fId = w.SpawnEnemy("frog_prince_mouse", 2, w.GridToWorld(8, 2).x);
        CHECK(fId != kInvalidEntityId);
        for (int i = 0; i < 70; ++i) w.Step();
        EnemyBase* f = w.FindEnemy(fId);
        CHECK(f != nullptr);
        if (f) CHECK_EQ(f->spriteName, std::string("spr_frog_prince_mouse_frog"));
    }
    {
        // Kangaroo cannot use ladders and leaps over non-blocking cards.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        CHECK(w.SpawnCardDirect("toast_bread", 4, 2, 0, 3) != kInvalidEntityId);
        const float cardX = w.GridToWorld(4, 2).x;
        const EntityId kId = w.SpawnEnemy("kangaroo", 2, cardX + 80.0f);
        CHECK(kId != kInvalidEntityId);
        EnemyBase* k = w.FindEnemy(kId);
        CHECK(k != nullptr);
        if (k) {
            CHECK(!k->canUseLadder);
            const float startX = k->x;
            for (int i = 0; i < 60; ++i) w.Step();
            k = w.FindEnemy(kId);
            CHECK(k != nullptr);
            if (k) CHECK(k->x < startX - 5.0f);
        }
    }
    {
        // Ninja mouse dash -> slow + minion summons.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId nId = w.SpawnEnemy("ninja_mouse", 3, w.GridToWorld(8, 3).x);
        CHECK(nId != kInvalidEntityId);
        for (int i = 0; i < 275; ++i) w.Step();
        EnemyBase* n = w.FindEnemy(nId);
        CHECK(n != nullptr);
        if (n) {
            CHECK_NEAR(n->moveSpeed, 0.27f);
            CHECK_EQ(n->spriteName, std::string("spr_ninja_mouse"));
        }
        int minionCount = 0;
        for (const auto& up : w.GetEnemies()) {
            if (up && up->alive && up->enemyId == "minion_mouse") ++minionCount;
        }
        CHECK(minionCount >= 1);
    }

    // 6. Temple 3 BOSSes + 4 sub-entities: spawn, coffin->mummy, cave teleport, terrain restore.
    const char* templeIds[] = {
        "mario_mouse", "arno", "temple_pharaoh",
        "mario_pipeline", "pharaoh_coffin", "mummy_mouse", "pharaoh_bandage"
    };
    for (const char* tid : templeIds) {
        CHECK(reg.HasEnemy(tid));
        CHECK(reg.CreateEnemy(tid) != nullptr);
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId id = w.SpawnEnemy(tid, 2, w.GridToWorld(4, 2).x);
        CHECK(id != kInvalidEntityId);
        EnemyBase* e = w.FindEnemy(id);
        CHECK(e != nullptr);
        if (e) {
            if (std::strcmp(tid, "mario_mouse") == 0 || std::strcmp(tid, "arno") == 0 ||
                std::strcmp(tid, "temple_pharaoh") == 0) {
                CHECK(e->isBoss);
            }
        }
    }
    {
        // Pharaoh coffin hatches mummy_mouse.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId cId = w.SpawnEnemy("pharaoh_coffin", 2, w.GridToWorld(5, 2).x);
        CHECK(cId != kInvalidEntityId);
        for (int i = 0; i < 155; ++i) w.Step();
        bool foundMummy = false;
        for (const auto& up : w.GetEnemies()) {
            if (up && up->alive && up->enemyId == "mummy_mouse") {
                foundMummy = true;
                CHECK_NEAR(up->hp, 200.0f);
            }
        }
        CHECK(foundMummy);
    }
    {
        // Pharaoh bandage traps a cell as Blocked then restores terrain on destruction.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bId = w.SpawnEnemy("pharaoh_bandage", 2, w.GridToWorld(4, 2).x);
        CHECK(bId != kInvalidEntityId);
        CHECK(w.GetCell(4, 2)->terrain == TerrainType::Blocked);
        EnemyBase* bandage = w.FindEnemy(bId);
        CHECK(bandage != nullptr);
        if (bandage) bandage->OnTakeDamage(w, 1000.0f, DamageType::TrueDamage);
        CHECK(w.GetCell(4, 2)->terrain == TerrainType::Normal);
    }
    {
        // Mario boss Skill1: cave portal + pipeline spawn/teleport + terrain restore on destroy.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("mario_mouse", 2, 1200.0f);
        CHECK(bossId != kInvalidEntityId);
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr);
        if (boss) {
            boss->bossState = BossState::Skill1;
            for (int i = 0; i < 246; ++i) w.Step();
            const int caveRow = boss->gridRow;
            EntityId pipeId = kInvalidEntityId;
            for (const auto& up : w.GetEnemies()) {
                if (up && up->alive && up->enemyId == "mario_pipeline") {
                    pipeId = up->id;
                    break;
                }
            }
            CHECK_EQ(w.GetCell(8, caveRow)->terrain, TerrainType::Blocked);
            CHECK(pipeId != kInvalidEntityId);
            EnemyBase* pipe = w.FindEnemy(pipeId);
            CHECK(pipe != nullptr);
            if (pipe) {
                CHECK(w.GetCell(pipe->gridCol, pipe->gridRow)->terrain == TerrainType::Blocked);
                const WorldPos cavePos = w.GridToWorld(8, caveRow);
                const EntityId walkerId = w.SpawnEnemy("normal_mouse", caveRow, cavePos.x);
                CHECK(walkerId != kInvalidEntityId);
                w.Step();
                EnemyBase* walker = w.FindEnemy(walkerId);
                CHECK(walker != nullptr);
                if (walker) {
                    const WorldPos pipePos = w.GridToWorld(pipe->gridCol, pipe->gridRow);
                    CHECK_EQ(walker->gridRow, pipe->gridRow);
                    CHECK(std::fabs(walker->x - (pipePos.x - 50.0f)) <= 2.0f);
                }
                pipe->OnTakeDamage(w, 10000.0f, DamageType::TrueDamage);
                CHECK(w.GetCell(8, caveRow)->terrain == TerrainType::Normal);
                CHECK(w.GetCell(pipe->gridCol, pipe->gridRow)->terrain == TerrainType::Normal);
            }
        }
    }
    {
        // Pharaoh boss Skill1 spawns 4 pharaoh_coffins; Arno Skill1 destroys leftmost card.
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        lv.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId pId = w.SpawnEnemy("temple_pharaoh", 2, 1200.0f);
        CHECK(pId != kInvalidEntityId);
        EnemyBase* pharaoh = w.FindEnemy(pId);
        CHECK(pharaoh != nullptr);
        if (pharaoh) {
            pharaoh->bossState = BossState::Skill1;
            for (int i = 0; i < 390; ++i) w.Step();
            int coffins = 0;
            for (const auto& up : w.GetEnemies()) {
                if (up && up->alive && up->enemyId == "pharaoh_coffin") ++coffins;
            }
            CHECK_EQ(coffins, 4);
        }

        BattleWorld wa;
        catalog.PopulateBattleWorld(wa);
        LevelConfig lva = MakeLevel(9, 7, -1);
        lva.timeFeature = LevelTimeFeature::Night;
        AddPlaceholderWave(lva);
        wa.InitializeLevel(lva, {});
        const EntityId arnoId = wa.SpawnEnemy("arno", 2, 1500.0f);
        CHECK(arnoId != kInvalidEntityId);
        const EntityId targetCard = wa.SpawnCardDirect("toast_bread", 3, 2, 0, 3);
        CHECK(targetCard != kInvalidEntityId);
        EnemyBase* arno = wa.FindEnemy(arnoId);
        CHECK(arno != nullptr);
        if (arno) {
            arno->bossState = BossState::Skill1;
            for (int i = 0; i < 70; ++i) wa.Step();
            CHECK(wa.FindCard(targetCard) == nullptr);
        }
    }
}

static LevelConfig MakeBattlePlayerTestLevel(int waterRow) {
    LevelConfig lv = MakeLevel(9, 7, waterRow);
    lv.timeFeature = LevelTimeFeature::Night;
    lv.startingFlame = 500;
    AddPlaceholderWave(lv);
    return lv;
}

static void TestBattlePlayerSystem() {
    RegisterAllGameplayBehaviorsForTests();
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("battle_player_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);
    DataCatalog catalog;
    ProgressionSystem prog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));
    CHECK(prog.LoadAll(fs, catalog, &err));

    SaveData base{};
    prog.UnlockAllShowcase(base, catalog);
    CHECK(base.eliteUnlocked);

    // 1. Amphibious deploy (free wooden_plate on water), HP formula, regen & death defeat.
    {
        SaveData save = base;
        CHECK(prog.EquipWeapon(save, "cut_cake_shield"));
        CHECK(prog.EquipWeaponGemAtSlot(save, "secondary_weapon", 0, "health_gem"));
        save.materials["gem_lv:health_gem"] = 2;
        const WeaponDef* shieldDef = prog.FindWeapon("cut_cake_shield");
        const GemDef* healthDef = prog.FindGem("health_gem");
        CHECK(shieldDef != nullptr && healthDef != nullptr);
        const float expectedMaxHp = 600.0f +
            (shieldDef ? shieldDef->hpIncrease : 0.0f) +
            (healthDef ? healthDef->hpIncrease * 3.0f : 0.0f); // level 2 -> (lv+1)

        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(2);
        w.InitializeLevel(lv, {});
        ps.ResetForBattle(w, save, prog);
        CHECK(!ps.IsDeployed());
        CHECK(!ps.IsDeployArmed());
        CHECK(ps.CanDeployAt(w, 4, 2)); // water cell allowed (amphibious)
        CHECK(ps.DeployAt(w, 4, 2));
        CHECK(ps.IsDeployed());
        CHECK(!ps.IsDeployArmed());
        const GridCell* cell = w.GetCell(4, 2);
        CHECK(cell != nullptr);
        if (cell) {
            const EntityId plateId = cell->cardLayers[static_cast<int>(CardLayer::Base)];
            CHECK(plateId != kInvalidEntityId);
            CardBase* plate = w.FindCard(plateId);
            CHECK(plate != nullptr && plate->cardId == "wooden_plate");
        }
        CardBase* player = w.FindCard(ps.GetPlayerCardId());
        CHECK(player != nullptr);
        if (player) {
            CHECK(!player->canShovelRemove);
            CHECK_NEAR(player->maxHp, expectedMaxHp);
            CHECK_NEAR(player->hp, expectedMaxHp);

            player->OnDamaged(w, 100.0f);
            const float damagedHp = player->hp;
            CHECK_NEAR(damagedHp, expectedMaxHp - 100.0f);
            for (int i = 0; i < 599; ++i) w.Step();
            CHECK_NEAR(player->hp, damagedHp);
            w.Step();
            CHECK_NEAR(player->hp, damagedHp + 1.0f);
            w.Step();
            CHECK_NEAR(player->hp, damagedHp + 2.0f);
        }
    }
    {
        SaveData save = base;
        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        ps.ResetForBattle(w, save, prog);
        CHECK(ps.DeployAt(w, 3, 2));
        CardBase* player = w.FindCard(ps.GetPlayerCardId());
        CHECK(player != nullptr);
        if (player) {
            player->OnDamaged(w, 999999.0f);
            CHECK(!player->alive);
            CHECK(w.GetOutcome() == BattleOutcome::Defeat);
        }
    }

    // 2. Main weapon brazier ignition: normal straight bullet 1-stage fire.
    {
        SaveData save = base;
        CHECK(prog.EquipWeapon(save, "long_bao_gun"));
        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        w.RegisterEnemyDef(MakeEnemyDef("weapon_dummy", 50000, 0, 0.0f, 0, 60, 90));
        ps.ResetForBattle(w, save, prog);
        CHECK(ps.DeployAt(w, 1, 2));
        const EntityId bzId = w.SpawnCardDirect("brazier", 3, 2, 0, 3);
        CHECK(bzId != kInvalidEntityId);
        CardBase* bz = w.FindCard(bzId);
        CHECK(bz != nullptr);
        const float bzAtk = bz ? bz->atk : 2.0f;
        CHECK(w.SpawnEnemy("weapon_dummy", 2, w.GridToWorld(7, 2).x) != kInvalidEntityId);
        bool sawBullet = false;
        bool sawFire = false;
        for (int i = 0; i < 150 && !sawFire; ++i) {
            w.Step();
            ps.Step(w, InputState{});
            for (const auto& up : w.GetBullets()) {
                const BulletBase* b = up.get();
                if (!b || b->bulletId != "obj_xiaolongbao_bullet") continue;
                sawBullet = true;
                if (b->x > w.GridToWorld(3, 2).x) {
                    CHECK(b->damageType == DamageType::Fire);
                    CHECK(b->burnt >= 1);
                    CHECK_EQ(b->spriteName, std::string("spr_fire_bullet"));
                    CHECK_NEAR(b->damage, 10.0f * bzAtk);
                    sawFire = true;
                }
            }
        }
        CHECK(sawBullet);
        CHECK(sawFire);
        CHECK(ps.HasUsedWeaponsOrGems());
    }

    // 3. Ice gun 2-stage: stage 1 thaws to Normal (no slow), stage 2 ignites Fire * atk.
    {
        SaveData save = base;
        CHECK(prog.EquipWeapon(save, "ice_gun"));
        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        w.RegisterEnemyDef(MakeEnemyDef("icegun_dummy", 50000, 0, 0.0f, 0, 60, 90));
        ps.ResetForBattle(w, save, prog);
        CHECK(ps.DeployAt(w, 0, 2));
        const EntityId bz1 = w.SpawnCardDirect("brazier", 2, 2, 0, 3);
        const EntityId bz2 = w.SpawnCardDirect("brazier", 3, 2, 0, 3);
        CHECK(bz1 != kInvalidEntityId && bz2 != kInvalidEntityId);
        CardBase* bz2Card = w.FindCard(bz2);
        const float bz2Atk = bz2Card ? bz2Card->atk : 2.0f;
        CHECK(w.SpawnEnemy("icegun_dummy", 2, w.GridToWorld(7, 2).x) != kInvalidEntityId);
        bool sawStage1 = false;
        bool sawStage2 = false;
        for (int i = 0; i < 160 && !sawStage2; ++i) {
            w.Step();
            ps.Step(w, InputState{});
            for (const auto& up : w.GetBullets()) {
                const BulletBase* b = up.get();
                if (!b || b->bulletId != "obj_icegun_bullet") continue;
                if (b->burnt == 1 && !sawStage1) {
                    sawStage1 = true;
                    CHECK(b->damageType == DamageType::Normal);
                    CHECK_EQ(b->spriteName, std::string("spr_xiaolongbao_bullet"));
                    CHECK_NEAR(b->damage, 10.0f);
                }
                if (b->burnt >= 2) {
                    sawStage2 = true;
                    CHECK(b->damageType == DamageType::Fire);
                    CHECK_EQ(b->spriteName, std::string("spr_fire_bullet"));
                    CHECK_NEAR(b->damage, 10.0f * bz2Atk);
                }
            }
        }
        CHECK(sawStage1);
        CHECK(sawStage2);
        CHECK(ps.HasUsedWeaponsOrGems());
    }

    // 4. Super weapon firing & usage flag.
    {
        SaveData save = base;
        CHECK(prog.EquipWeapon(save, "rotating_water_gun"));
        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        w.RegisterEnemyDef(MakeEnemyDef("super_dummy", 10000, 0, 0.0f, 0, 60, 90));
        ps.ResetForBattle(w, save, prog);
        CHECK(ps.DeployAt(w, 2, 2));
        const EntityId dummyId = w.SpawnEnemy("super_dummy", 2, w.GridToWorld(3, 2).x);
        CHECK(dummyId != kInvalidEntityId);
        for (int i = 0; i < 460; ++i) {
            ps.Step(w, InputState{});
        }
        EnemyBase* dummy = w.FindEnemy(dummyId);
        CHECK(dummy != nullptr && dummy->hp < 10000.0f);
        CHECK(ps.HasUsedWeaponsOrGems());
    }

    // 5. All six active gems via TriggerActiveGem.
    const auto setupGem = [&](const std::string& gemId, BattleWorld& w, BattlePlayerSystem& ps,
                              SaveData& saveOut, bool enableGuards) -> bool {
        saveOut = base;
        if (!prog.EquipWeaponGemAtSlot(saveOut, "main_weapon", 0, gemId)) return false;
        saveOut.materials["gem_lv:" + gemId] = 0;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        if (enableGuards) w.EnableRowGuards(true, false);
        ps.ResetForBattle(w, saveOut, prog);
        ps.SetDeployArmed(false);
        return ps.DeployAt(w, 2, 2);
    };
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("laser_gem", w, ps, s, false));
        CHECK_EQ(ps.GetActiveGemCount(), static_cast<size_t>(1));
        w.RegisterEnemyDef(MakeEnemyDef("gem_dummy", 5000, 0, 0.0f, 0, 60, 90));
        const EntityId eid = w.SpawnEnemy("gem_dummy", 2, w.GridToWorld(4, 2).x);
        CHECK(eid != kInvalidEntityId);
        CHECK(ps.TriggerActiveGem(w, 0));
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(e != nullptr && e->hp < 5000.0f);
        CHECK(ps.HasUsedWeaponsOrGems());
    }
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("bomb_gem", w, ps, s, false));
        CHECK_EQ(ps.GetActiveGemCount(), static_cast<size_t>(1));
        w.RegisterEnemyDef(MakeEnemyDef("gem_dummy", 5000, 0, 0.0f, 0, 60, 90));
        const EntityId eid = w.SpawnEnemy("gem_dummy", 1, w.GridToWorld(7, 1).x);
        CHECK(eid != kInvalidEntityId);
        CHECK(ps.TriggerActiveGem(w, 0));
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(e != nullptr && e->hp < 5000.0f);
        CHECK(ps.HasUsedWeaponsOrGems());
    }
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("cateye_gem", w, ps, s, true));
        CHECK_EQ(ps.GetActiveGemCount(), static_cast<size_t>(1));
        const size_t guardsBefore = w.GetRowGuards().size();
        CHECK_EQ(guardsBefore, static_cast<size_t>(7));
        CHECK(ps.TriggerActiveGem(w, 0));
        CHECK_EQ(w.GetRowGuards().size(), guardsBefore + 1);
        CHECK_EQ(w.GetCatLossCount(), 0);
        bool foundExtra = false;
        for (const auto& g : w.GetRowGuards()) {
            if (!g.canLoss) foundExtra = true;
        }
        CHECK(foundExtra);
        CHECK(ps.HasUsedWeaponsOrGems());
    }
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("holy_gem", w, ps, s, false));
        CardBase* player = w.FindCard(ps.GetPlayerCardId());
        CHECK(player != nullptr);
        if (player) {
            const float maxHp = player->maxHp;
            player->hp = maxHp - 120.0f;
            CHECK(ps.TriggerActiveGem(w, 0));
            CHECK_NEAR(player->hp, maxHp);
        }
        CHECK(ps.HasUsedWeaponsOrGems());
    }
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("freeze_gem", w, ps, s, false));
        w.RegisterEnemyDef(MakeEnemyDef("gem_dummy", 5000, 0, 0.0f, 0, 60, 90));
        const EntityId eid = w.SpawnEnemy("gem_dummy", 2, w.GridToWorld(4, 2).x);
        CHECK(eid != kInvalidEntityId);
        CHECK(ps.TriggerActiveGem(w, 0));
        EnemyBase* e = w.FindEnemy(eid);
        CHECK(e != nullptr);
        if (e) {
            CHECK(e->isFrozen && e->isSlowdown);
            CHECK(e->frozenTimer >= 480);
            CHECK(e->iceTimer >= 1200);
        }
        CHECK(ps.HasUsedWeaponsOrGems());
    }
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        SaveData s{};
        CHECK(setupGem("starlight_gem", w, ps, s, false));
        CHECK_EQ(w.GetFlames().size(), static_cast<size_t>(0));
        CHECK(ps.TriggerActiveGem(w, 0));
        CHECK_EQ(w.GetFlames().size(), static_cast<size_t>(2));
        CHECK(ps.HasUsedWeaponsOrGems());
    }
}

static void TestUpstreamSaveMigration() {
    const char* v14Json = R"JSON({
  "version": 1.4,
  "player": {"level": 25, "experience": 12345, "gold": 6789, "name": "PCImporter", "total_time": 3600.5},
  "completed_levels": ["cocoa_island_night", "abyss", "cheese_castle"],
  "unlocked_cards": [
    {"id": "small_fire", "level": 3, "shape": 1, "skill": 4, "max_level": 8, "max_shape": 2},
    {"id": "brazier", "level": 2, "shape": 0, "skill": 3, "max_level": 8, "max_shape": 2}
  ],
  "inventory": [{"id": "natural_spices", "amount": 120}, {"id": "camp_coin", "amount": 55}],
  "unlocked_items": {"max_slot": 12, "max_skill_level": 5, "elite_unlocked": false, "max_card_level": 16, "max_gem_level": 15, "shovel": "copper"},
  "unlocked_weapons": ["long_bao_gun", "cookie_shield", "howitzer"],
  "unlocked_gems": [
    {"id": "attack_gem", "level": 4, "max_level": 15},
    {"id": "laser_gem", "level": 3, "max_level": 10},
    {"id": "bomb_gem", "level": 2, "max_level": 10},
    {"id": "health_gem", "level": 2, "max_level": 15}
  ],
  "equipped_items": {
    "main_weapon": {"id": "long_bao_gun", "gems": ["attack_gem", "laser_gem", "bomb_gem"]},
    "secondary_weapon": {"id": "cookie_shield", "gems": ["health_gem"]},
    "super_weapon": {"id": "howitzer", "gems": []}
  },
  "saved_decks": [
    {"name": "Deck1", "card_id": ["small_fire", "chocolate_pult", "double_water_gun"]},
    {"name": "Deck2", "card_id": ["small_fire", "brazier"]},
    {"name": "Deck3", "card_id": ["brazier"]},
    {"name": "Deck4", "card_id": []},
    {"name": "Deck5", "card_id": ["small_fire"]},
    {"name": "Deck6", "card_id": ["small_fire", "brazier"]}
  ],
  "attires": [
    {"attire_id": "player_attire_1", "state": "equipped"},
    {"attire_id": "brazier_taurus", "state": "equipped"}
  ],
  "equipped_cookbook": [[], ["recipe_a"], []]
})JSON";

    CHECK(SaveManager::IsUpstreamPcSaveJson(v14Json));
    SaveData imported{};
    CHECK(SaveManager::Deserialize(v14Json, imported));
    CHECK_NEAR(imported.version, 1.9);
    CHECK_EQ(imported.playerLevel, 25);
    CHECK_EQ(imported.playerExp, 12345);
    CHECK_EQ(imported.gold, 6789);
    CHECK_EQ(imported.campCurrency, 55);
    CHECK_EQ(imported.maxSkillLevel, 5);
    CHECK(!imported.eliteUnlocked);
    CHECK(imported.materials["max_deck_slots"] == 12);
    // v1.4 -> v1.5 migration chain additions.
    CHECK(imported.settings.count("weapon:double_water_gun") > 0 && imported.settings["weapon:double_water_gun"]);
    CHECK(imported.settings.count("gem:holy_gem") > 0 && imported.settings["gem:holy_gem"]);
    CHECK(imported.materials["gem_lv:holy_gem"] == 0);
    bool foundChocPult = false;
    bool foundSmallFire = false;
    bool foundBrazier = false;
    for (const auto& oc : imported.cards) {
        if (oc.id == "chocolate_pult") {
            foundChocPult = true;
            CHECK_EQ(oc.skill, 5);
        } else if (oc.id == "small_fire") {
            foundSmallFire = true;
            CHECK_EQ(oc.star, 3);
            CHECK_EQ(oc.shape, 1);
            CHECK_EQ(oc.skill, 4);
        } else if (oc.id == "brazier") {
            foundBrazier = true;
        }
    }
    CHECK(foundChocPult);
    CHECK(foundSmallFire);
    CHECK(foundBrazier);
    CHECK_EQ(imported.materials["pc_card_skill:chocolate_pult"], 5);
    CHECK_EQ(imported.materials["pc_card_skill:small_fire"], 4);
    CHECK_EQ(imported.equippedWeapon, std::string("long_bao_gun"));
    CHECK_EQ(imported.materials["equip_slot:main_weapon"], 1);
    CHECK_EQ(imported.materials["equip_slot:secondary_weapon"], 13);
    CHECK_EQ(imported.materials["equip_slot:super_weapon"], 16);
    CHECK_EQ(imported.materials["equip_gem_n:main_weapon:0"], 1);
    CHECK_EQ(imported.materials["equip_gem_n:main_weapon:1"], 2);
    CHECK_EQ(imported.materials["equip_gem_n:main_weapon:2"], 3);
    CHECK_EQ(imported.materials["equip_gem:main_weapon"], 1);
    CHECK_EQ(imported.materials["equip_gem_n:secondary_weapon:0"], 13);
    CHECK_EQ(imported.materials["equip_gem:secondary_weapon"], 13);
    CHECK_EQ(imported.activeDeck.size(), static_cast<size_t>(3));
    if (imported.activeDeck.size() == 3) {
        CHECK_EQ(imported.activeDeck[0], std::string("small_fire"));
        CHECK_EQ(imported.activeDeck[1], std::string("chocolate_pult"));
        CHECK_EQ(imported.activeDeck[2], std::string("double_water_gun"));
    }
    CHECK(imported.pcMeta["pc_saved_decks_json"].find("Deck6") != std::string::npos);

    // Player & card attire mapping for upstream JSON (v1.9 schema).
    const char* v19AttireJson = R"JSON({
  "version": 1.9,
  "player": {"level": 10, "experience": 100, "gold": 200},
  "unlocked_cards": [{"id": "brazier", "level": 1, "shape": 0, "skill": 2, "max_level": 8, "max_shape": 0}],
  "attires": [
    {"attire_id": "player_attire_1", "state": "equipped"},
    {"attire_id": "brazier_taurus", "state": "equipped"}
  ],
  "equipped_cookbook": [[], [], []]
})JSON";
    SaveData attireSave{};
    CHECK(SaveManager::Deserialize(v19AttireJson, attireSave));
    CHECK_EQ(attireSave.materials["equip_player_attire"], 13);
    bool attireBrazier = false;
    for (const auto& oc : attireSave.cards) {
        if (oc.id == "brazier") {
            attireBrazier = true;
            CHECK_EQ(oc.attireId, 4);
        }
    }
    CHECK(attireBrazier);

    // Legacy v1.0 / string "1.3" rejected.
    const char* oldV10 = R"({"version":1.0,"player":{"level":1,"experience":0,"gold":0},"unlocked_cards":[]})";
    const char* oldV13 = R"({"version":"1.3","player":{"level":1,"experience":0,"gold":0},"unlocked_cards":[]})";
    SaveData rejected{};
    CHECK(!SaveManager::Deserialize(oldV10, rejected));
    CHECK(!SaveManager::Deserialize(oldV13, rejected));

    // SerializeUpstreamV19 -> Deserialize lossless round-trip (including attires).
    SaveData roundTripSource = imported;
    roundTripSource.settings["attire:player_attire_1"] = true;
    roundTripSource.materials["equip_player_attire"] = 13;
    roundTripSource.settings["attire:brazier_taurus"] = true;
    for (auto& oc : roundTripSource.cards) {
        if (oc.id == "brazier") oc.attireId = 4;
    }
    const std::string exported = SaveManager::SerializeUpstreamV19(roundTripSource);
    CHECK(exported.find("\"version\":1.9") != std::string::npos);
    CHECK(SaveManager::IsUpstreamPcSaveJson(exported));
    SaveData roundTrip{};
    CHECK(SaveManager::Deserialize(exported, roundTrip));
    CHECK_NEAR(roundTrip.version, 1.9);
    CHECK_EQ(roundTrip.playerLevel, 25);
    CHECK_EQ(roundTrip.playerExp, 12345);
    CHECK_EQ(roundTrip.gold, 6789);
    CHECK_EQ(roundTrip.campCurrency, 55);
    CHECK_EQ(roundTrip.maxSkillLevel, 5);
    CHECK_EQ(roundTrip.equippedWeapon, std::string("long_bao_gun"));
    CHECK_EQ(roundTrip.materials["equip_gem_n:main_weapon:0"], 1);
    CHECK_EQ(roundTrip.materials["equip_gem_n:main_weapon:1"], 2);
    CHECK_EQ(roundTrip.materials["equip_gem_n:main_weapon:2"], 3);
    CHECK_EQ(roundTrip.materials["equip_gem_n:secondary_weapon:0"], 13);
    CHECK_EQ(roundTrip.materials["equip_player_attire"], 13);
    CHECK(roundTrip.activeDeck == roundTripSource.activeDeck);
    bool rtChoc = false;
    bool rtBrazier = false;
    for (const auto& oc : roundTrip.cards) {
        if (oc.id == "chocolate_pult") {
            rtChoc = true;
            CHECK_EQ(oc.skill, 5);
        } else if (oc.id == "brazier") {
            rtBrazier = true;
            CHECK_EQ(oc.attireId, 4);
        }
    }
    CHECK(rtChoc);
    CHECK(rtBrazier);
    CHECK(roundTrip.pcMeta["pc_saved_decks_json"].find("Deck6") != std::string::npos);

    // SaveUpstreamV19ToFile atomic write + read-back.
    const std::string path = TempPath("upstream_v19_save.json");
    std::string err;
    CHECK(SaveManager::SaveUpstreamV19ToFile(path, roundTripSource, &err));
    CHECK(err.empty());
    std::string onDisk;
    CHECK(ReadFileBytes(path, onDisk));
    CHECK_EQ(onDisk, exported);
    SaveData loaded{};
    CHECK(SaveManager::LoadFromFile(path, loaded, &err));
    CHECK_EQ(loaded.playerLevel, 25);
    bool loadedChoc = false;
    for (const auto& oc : loaded.cards) {
        if (oc.id == "chocolate_pult" && oc.skill == 5) loadedChoc = true;
    }
    CHECK(loadedChoc);

    // FvmGameApp import/export integration.
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("upstream_app_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);
    FvmGameApp app(&fs, nullptr, nullptr, nullptr, nullptr);
    CHECK(app.Initialize());
    const uint64_t revBefore = app.GetSaveRevision();
    CHECK(app.ImportExternalSaveJson(exported));
    CHECK(app.GetSaveRevision() > revBefore);
    CHECK_EQ(app.GetSaveData().playerLevel, 25);
    CHECK_EQ(app.GetSaveData().gold, 6789);
    bool appChoc = false;
    for (const auto& oc : app.GetSaveData().cards) {
        if (oc.id == "chocolate_pult" && oc.skill == 5) appChoc = true;
    }
    CHECK(appChoc);
    const std::string appExport = app.ExportSaveUpstreamV19Json();
    CHECK(appExport.find("\"version\":1.9") != std::string::npos);
    CHECK(appExport.find("chocolate_pult") != std::string::npos);
    CHECK(appExport.find("holy_gem") != std::string::npos);
    const int playerLevelBeforeBad = app.GetSaveData().playerLevel;
    CHECK(!app.ImportExternalSaveJson("not json at all"));
    CHECK_EQ(app.GetSaveData().playerLevel, playerLevelBeforeBad);
}

// --- Stage 4 全量 18 BOSS 合流 + Stage 5 异步图集 / Back 导航 ---

static void TestStage4All18BossesAndCardsParity() {
    RegisterAllGameplayBehaviorsForTests();

    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("stage4_boss_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);
    DataCatalog catalog;
    ProgressionSystem prog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));
    CHECK(prog.LoadAll(fs, catalog, &err));
    SaveData base{};
    prog.UnlockAllShowcase(base, catalog);

    // 1. All 18 BOSSes + 17 boss sub-entities are registered and instantiable.
    const char* bosses[18] = {
        "ice_residue", "rumble", "abyss_pharaoh", "pink_paul", "blonde_mary",
        "pete", "hells_messenger", "needle_baron", "fog_julie",
        "lieutenant_buzz", "irritable_jack", "hot_vajra", "huang_xiaoming",
        "angelababy", "mouse_train_1", "captain_america_mouse",
        "iron_man_mouse", "mouse_train_2",
    };
    const char* subEntities[17] = {
        "ice_residue_ball", "pharaoh_scarab", "pete_claw", "pete_spike",
        "messenger_mace", "messenger_poop", "baron_bats",
        "irritable_jack_fire_mouse", "irritable_jack_rock", "hot_vajra_spike",
        "xiaoming_text", "angelababy_diamond", "mouse_train_1_body",
        "captain_rainbow", "iron_man", "mouse_train_2_body",
        "machine_iron_pan_mouse_rev",
    };
    auto& reg = BehaviorRegistry::Instance();
    for (const char* id : bosses) {
        CHECK(reg.HasEnemy(id));
        std::unique_ptr<EnemyBase> e = reg.CreateEnemy(id);
        CHECK(e != nullptr);
    }
    for (const char* id : subEntities) {
        CHECK(reg.HasEnemy(id));
        std::unique_ptr<EnemyBase> e = reg.CreateEnemy(id);
        CHECK(e != nullptr);
    }

    // 2. irritable_jack 60,000 HP authentic stat.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId id = w.SpawnEnemy("irritable_jack", 0);
        CHECK(id != kInvalidEntityId);
        EnemyBase* jack = w.FindEnemy(id);
        CHECK(jack != nullptr);
        if (jack) {
            CHECK_NEAR(jack->hp, 60000.0f);
            CHECK_NEAR(jack->maxHp, 60000.0f);
        }
    }

    // 3. mouse_train_1_body / mouse_train_2_body / iron_man 100% damage forwarding.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("mouse_train_1", 0);
        CHECK(bossId != kInvalidEntityId);
        EnemyBase* boss = w.FindEnemy(bossId);
        EnemyBase* body = nullptr;
        for (const auto& up : w.GetEnemies()) {
            if (up && up->alive && up->enemyId == "mouse_train_1_body") {
                body = up.get();
                break;
            }
        }
        CHECK(boss != nullptr && body != nullptr);
        if (boss && body) {
            const float hpBefore = boss->hp;
            body->OnTakeDamage(w, 1000.0f, DamageType::Normal);
            CHECK_NEAR(hpBefore - boss->hp, 1000.0f);
            CHECK_NEAR(body->hp, body->maxHp);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("mouse_train_2", 0);
        CHECK(bossId != kInvalidEntityId);
        EnemyBase* body = nullptr;
        for (int i = 0; i < 140 && body == nullptr; ++i) {
            w.Step();
            for (const auto& up : w.GetEnemies()) {
                if (up && up->alive && up->enemyId == "mouse_train_2_body") {
                    body = up.get();
                    break;
                }
            }
        }
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr && body != nullptr);
        if (boss && body) {
            const float hpBefore = boss->hp;
            body->OnTakeDamage(w, 1234.0f, DamageType::Normal);
            CHECK_NEAR(hpBefore - boss->hp, 1234.0f);
            CHECK_NEAR(body->hp, body->maxHp);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("iron_man_mouse", 0);
        CHECK(bossId != kInvalidEntityId);
        EnemyBase* armor = nullptr;
        for (int i = 0; i < 4000 && armor == nullptr; ++i) {
            w.Step();
            for (const auto& up : w.GetEnemies()) {
                if (up && up->alive && up->enemyId == "iron_man") {
                    armor = up.get();
                    break;
                }
            }
        }
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr && armor != nullptr);
        if (boss && armor) {
            const float hpBefore = boss->hp;
            armor->OnTakeDamage(w, 1500.0f, DamageType::Normal);
            CHECK_NEAR(hpBefore - boss->hp, 1500.0f);
            CHECK_NEAR(armor->hp, armor->maxHp);
        }
    }

    // 4. mouse_train_2 SKILL1 1% maxHp laser interrupt + left retreat no false defeat.
    for (int mode = 0; mode < 2; ++mode) {
        BattleEventBus::Instance().Clear();
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("mouse_train_2", 0);
        const EntityId cardId = w.SpawnCardDirect("toast_bread", 1, 2, 0, 3);
        CHECK(bossId != kInvalidEntityId && cardId != kInvalidEntityId);
        for (int i = 0; i < 190; ++i) w.Step();
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr);
        if (!boss) continue;
        int bodyCount = 0;
        for (const auto& up : w.GetEnemies()) {
            if (up && up->alive && up->enemyId == "mouse_train_2_body") ++bodyCount;
        }
        CHECK(bodyCount >= 4);
        boss->bossState = BossState::Skill1;
        boss->timer = 50;
        if (mode == 1) {
            // Deal >= 1% maxHp (2,000) damage to every train car during SKILL1 window.
            for (const auto& up : w.GetEnemies()) {
                if (up && up->alive && up->enemyId == "mouse_train_2_body") {
                    up->OnTakeDamage(w, 2500.0f, DamageType::Normal);
                }
            }
        }
        bool sawLaser = false;
        bool sawLaserTarget = false;
        for (int i = 0; i < 300 && boss->timer < 340 &&
                            w.GetOutcome() == BattleOutcome::InProgress; ++i) {
            w.Step();
            std::vector<SfxEvent> sfx;
            std::vector<VfxEvent> vfx;
            BattleEventBus::Instance().Drain(sfx, vfx);
            for (const auto& v : vfx) {
                if (v.spriteName == "spr_mouse_train_2_laser") sawLaser = true;
                if (v.spriteName == "spr_mouse_train_2_laser_target") sawLaserTarget = true;
            }
        }
        if (mode == 0) {
            CHECK(sawLaser);
            CHECK(sawLaserTarget);
        } else {
            CHECK(!sawLaser);
            CHECK(!sawLaserTarget);
        }
        CardBase* card = w.FindCard(cardId);
        if (mode == 0) {
            CHECK(card == nullptr || !card->alive);
        } else {
            CHECK(card != nullptr && card->alive);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("mouse_train_2", 3);
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr);
        if (boss) {
            boss->x = 580.0f;
            boss->bossState = BossState::Appear;
            boss->timer = 0;
            for (int i = 0; i < 20; ++i) w.Step();
            CHECK(w.GetOutcome() == BattleOutcome::InProgress);
            CHECK(boss->alive);
            boss->bossState = BossState::Disappear;
            boss->timer = 0;
            for (int i = 0; i < 20; ++i) w.Step();
            CHECK(w.GetOutcome() == BattleOutcome::InProgress);
        }
    }

    // 5. fruit_tart: straight bullets get no bonus; stinky tofu poison is exempt from double multiply.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId tartId = w.SpawnCardDirect("fruit_tart", 5, 2, 0, 3);
        CHECK(tartId != kInvalidEntityId);
        CardBase* tart = w.FindCard(tartId);
        CHECK(tart != nullptr);
        if (tart) tart->atk = 2.0f;
        const WorldPos rowPos = w.GridToWorld(0, 2);
        const EntityId straightId = w.SpawnBullet("p4a_bullet_xiaolongbao",
                                                  rowPos.x, rowPos.y, 2, 10.0f, DamageType::Normal);
        const EntityId poisonId = w.SpawnBullet("stinky_tofu_poison",
                                                rowPos.x, rowPos.y, 2, 100.0f, DamageType::Lobbed);
        CHECK(straightId != kInvalidEntityId && poisonId != kInvalidEntityId);
        w.Step();
        for (const auto& up : w.GetBullets()) {
            if (!up) continue;
            if (up->id == straightId) {
                CHECK_NEAR(up->damage, 10.0f);
                CHECK(!up->atkModified);
                CHECK(!up->usesAtkBonus);
            }
            if (up->id == poisonId) {
                CHECK_NEAR(up->damage, 100.0f);
                CHECK(!up->atkModified);
            }
        }
    }

    // 6. bull_firework shape 2: dual opposing bulls spawn on the same row.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId bullCard = w.SpawnCardDirect("bull_firework", 4, 2, 2, 3);
        CHECK(bullCard != kInvalidEntityId);
        for (int i = 0; i < 55; ++i) w.Step();
        int leftDir = 0;
        int rightDir = 0;
        for (const auto& g : w.GetRowGuards()) {
            if (!g.alive || g.row != 2) continue;
            if (g.spriteName == "spr_bull_firework_bullet_2") {
                if (g.dirX > 0.0f) ++leftDir;
                if (g.dirX < 0.0f) ++rightDir;
            }
        }
        CHECK(leftDir >= 1);
        CHECK(rightDir >= 1);
    }

    // 7. iron_fishbone punctures a vehicle and always takes fixed 900 HP self-damage.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId baseFishId = w.SpawnCardDirect("fishbone", 3, 2, 0, 3);
        CHECK(baseFishId != kInvalidEntityId);
        const EntityId fishId = w.SpawnCardDirect("iron_fishbone", 3, 2, 0, 3);
        CHECK(fishId != kInvalidEntityId);
        CardBase* fish = w.FindCard(fishId);
        CHECK(fish != nullptr);
        if (fish) {
            fish->hp = 5000.0f;
            fish->maxHp = 5000.0f;
        }
        const WorldPos cellPos = w.GridToWorld(3, 2);
        const EntityId vehicleId = w.SpawnEnemy("garbage_track_mouse", 2, cellPos.x);
        CHECK(vehicleId != kInvalidEntityId);
        w.Step();
        CHECK(fish != nullptr);
        if (fish) {
            CHECK_NEAR(fish->hp, 4100.0f);
            CHECK(fish->alive);
        }
        CHECK(w.FindEnemy(vehicleId) == nullptr);
    }

    // 8. world.SpawnMapObject("fog", ...) dynamically feeds MapHazardSystem fog patches.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        MapHazardSystem hazards;
        hazards.ResetForLevel("delicious_island", "dynamic_fog_test", lv, 20261215u);
        CHECK(!hazards.IsFogActive());
        const EntityId fogId = w.SpawnMapObject("fog", 4, 2);
        CHECK(fogId != kInvalidEntityId);
        hazards.Step(w);
        CHECK(hazards.IsFogActive());
        CHECK(hazards.GetFogAlphaAt(4, 2) > 0.2f);
    }

    // 9. Boss crush skills lower protagonist to 10 HP without killing (ice_residue_ball).
    {
        BattleWorld w;
        BattlePlayerSystem ps;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeBattlePlayerTestLevel(-1);
        w.InitializeLevel(lv, {});
        ps.ResetForBattle(w, base, prog);
        CHECK(ps.DeployAt(w, 4, 3));
        CardBase* player = w.FindCard(ps.GetPlayerCardId());
        CHECK(player != nullptr);
        if (player) {
            player->hp = player->maxHp;
            const EntityId ballId = w.SpawnEnemy("ice_residue_ball", 3, w.GridToWorld(4, 3).x);
            CHECK(ballId != kInvalidEntityId);
            for (int i = 0; i < 45; ++i) w.Step();
            CHECK_NEAR(player->hp, 10.0f);
            CHECK(player->alive);
            CHECK(w.GetOutcome() == BattleOutcome::InProgress);
        }
    }
}

static void TestStage5AsyncAtlasAndBackNavParity() {
    RegisterAllGameplayBehaviorsForTests();
    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("stage5b_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);

    // 1. SpriteAtlasManager async prefetch (group + sprite), WaitAllAsyncJobs & BeginFrame upload pumping.
    {
        MockRenderer mr;
        std::atomic<int> decodeCalls{0};
        SpriteAtlasManager sprites(&fs, &mr,
            [&decodeCalls](const uint8_t*, size_t, DecodedImageRGBA8& out) {
                ++decodeCalls;
                out.width = 8;
                out.height = 8;
                out.pixels.assign(8 * 8 * 4, 255);
                return true;
            });
        CHECK(sprites.Initialize());
        CHECK_EQ(sprites.GetAsyncDecodedPageCount(), static_cast<size_t>(0));

        sprites.PrefetchGroupAsync("UI", 6);
        sprites.PrefetchSpriteAsync("spr_cookie_island");
        sprites.WaitAllAsyncJobs();
        CHECK(decodeCalls.load() > 0);

        const size_t loadedBefore = sprites.GetLoadedPageCount();
        for (int i = 0; i < 4; ++i) {
            sprites.BeginFrame();
        }
        CHECK(sprites.GetAsyncDecodedPageCount() > 0);
        CHECK(sprites.GetLoadedPageCount() > loadedBefore);
        CHECK_EQ(sprites.GetAsyncDecodedPageCount(), sprites.GetLoadedPageCount());

        sprites.ClearGpuCache();
        CHECK_EQ(sprites.GetLoadedPageCount(), static_cast<size_t>(0));
    }

    // 2. TextAtlasCache same-frame pinning: 640+ pinned entries are never evicted mid-frame.
    {
        MockRenderer mr;
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 2;
            tb.height = 2;
            tb.rgbaPixels.assign(2 * 2 * 4, 255);
            return tb;
        });
        text.BeginFrame();
        for (int i = 0; i < 652; ++i) {
            text.DrawTextStyled("pin_" + std::to_string(i), 0.0f, 0.0f, 12.0, 0xFFFFFFFFu,
                                100.0, TextStyleSpec::Default());
        }
        CHECK_EQ(text.GetCachedCount(), static_cast<size_t>(652));
        CHECK_EQ(mr.destroyedTextures, static_cast<uint32_t>(0));

        text.BeginFrame();
        text.DrawTextStyled("pin_next_frame", 0.0f, 0.0f, 12.0, 0xFFFFFFFFu,
                            100.0, TextStyleSpec::Default());
        CHECK(text.GetCachedCount() <= static_cast<size_t>(640));
        CHECK_EQ(text.GetCachedCount(), static_cast<size_t>(480));
        CHECK(mr.destroyedTextures > 0);
    }

    // 3. System Back hierarchical navigation stack.
    {
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr,
            [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
                out.width = 64;
                out.height = 64;
                out.pixels.assign(64 * 64 * 4, 255);
                return true;
            });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 8;
            tb.height = 8;
            tb.rgbaPixels.assign(8 * 8 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());
        CHECK(app.GetCurrentRoom() == RoomId::Menu);
        CHECK(!app.CanConsumeBack());
        CHECK(!app.HandleBackNavigation());

        // Stage 1: Town modal closes on Back.
        app.GetTownPanels().Open(TownPanelKind::Shop);
        CHECK(app.GetTownPanels().IsOpen());
        CHECK(app.CanConsumeBack());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());
        CHECK(app.GetCurrentRoom() == RoomId::Menu);

        // Stage 2: World map modal closes on Back.
        app.OpenWorldMapModal();
        CHECK(app.CanConsumeBack());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.IsWorldMapModalOpen());

        // Stage 3: Battle toggles pause menu + pause state on Back.
        app.SelectLevel("cookie_island");
        app.EnterReadyRoom();
        CHECK(app.GetCurrentRoom() == RoomId::Ready);
        CHECK(app.StartBattle());
        CHECK(app.GetCurrentRoom() == RoomId::Battle);
        CHECK(app.CanConsumeBack());
        CHECK(app.HandleBackNavigation());
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetBattleWorld().IsPaused());

        // Stage 4: Ready -> Map -> Menu -> top-level Menu returns false.
        app.EnterReadyRoom();
        CHECK(app.GetCurrentRoom() == RoomId::Ready);
        CHECK(app.HandleBackNavigation());
        CHECK(app.GetCurrentRoom() == RoomId::Map);
        CHECK(app.HandleBackNavigation());
        CHECK(app.GetCurrentRoom() == RoomId::Menu);
        CHECK(!app.CanConsumeBack());
        CHECK(!app.HandleBackNavigation());
        sprites.WaitAllAsyncJobs();
    }
}

// --- Stage 6B: Upstream UI/menu convergence, save slots, placement gate, ---
// --- 60-frame auto flame collection, shovel refunds & atlas hot-page pinning. ---

static void TestStage6UpstreamUiAndMenusParity() {
    RegisterAllGameplayBehaviorsForTests();
    const std::string rawRoot = "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile";

    // 1. ConfigMenu / EditMenu / CreditsMenu open + render + 4 difficulty tiers + Back close.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_ui_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 64;
            out.height = 64;
            out.pixels.assign(64 * 64 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 32;
            tb.height = 16;
            tb.rgbaPixels.assign(32 * 16 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        std::string pickerAction;
        app.SetSavePickerRequestCallback([&pickerAction](const std::string& action) {
            pickerAction = action;
        });
        CHECK(app.Initialize());
        app.Render();

        auto clickAt = [&](float x, float y) {
            InputState in{};
            in.mouseX = x;
            in.mouseY = y;
            in.leftPressed = true;
            in.leftHeld = false;
            app.Tick(in, 60.0, "2in1");
        };

        // 4 diagonal HUD buttons on Menu.
        clickAt(520.0f, 35.0f);
        CHECK(app.GetTownPanels().IsOpen());
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::CreditsMenu);
        app.Render();
        CHECK(mr.GetLastFrameQuadCount() > 0);
        CHECK(app.CanConsumeBack());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());

        clickAt(500.0f, 73.0f);
        CHECK(pickerAction == "toggle_fullscreen");
        CHECK(!app.GetTownPanels().IsOpen());

        clickAt(480.0f, 113.0f);
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::EditMenu);
        app.Render();
        CHECK(mr.GetLastFrameQuadCount() > 0);
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());

        clickAt(450.0f, 153.0f);
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::ConfigMenu);
        CHECK(app.CanConsumeBack());
        app.Render();

        // Switch to the 4th config tab (difficulty) and cycle all 4 tiers via right arrow.
        clickAt(1320.0f, 295.0f);
        bool seenDifficulty[4] = {false, false, false, false};
        for (int step = 0; step < 4; ++step) {
            clickAt(1185.0f, 650.0f);
            const int diff = app.GetProgression().GetGameDifficulty(app.GetSaveData());
            CHECK(diff >= 0 && diff <= 3);
            seenDifficulty[diff] = true;
            CHECK_EQ(app.IsHardMode(), diff >= 1);
            const auto it = app.GetSaveData().pcMeta.find("pc_difficulty");
            CHECK(it != app.GetSaveData().pcMeta.end());
            if (it != app.GetSaveData().pcMeta.end()) {
                CHECK_EQ(it->second, std::to_string(diff));
            }
            app.Render();
            CHECK(mr.GetLastFrameQuadCount() > 0);
        }
        CHECK(seenDifficulty[0] && seenDifficulty[1] && seenDifficulty[2] && seenDifficulty[3]);
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());
        sprites.WaitAllAsyncJobs();
    }

    // 2. Five independent save slots save1..save5.json + active_slot.txt persistence.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_slots_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        ::mkdir((fs.GetWritableDir() + "/saves").c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 8;
            out.height = 8;
            out.pixels.assign(8 * 8 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 8;
            tb.height = 8;
            tb.rgbaPixels.assign(8 * 8 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());
        CHECK_EQ(app.GetActiveSaveSlot(), 1);

        for (int slot = 1; slot <= 5; ++slot) {
            if (slot > 1) {
                app.SwitchSaveSlot(slot);
            }
            CHECK_EQ(app.GetActiveSaveSlot(), slot);
            SaveData sd{};
            sd.version = 1.8;
            sd.playerLevel = slot * 11;
            sd.gold = slot * 111;
            CHECK(app.ImportExternalSaveJson(SaveManager::Serialize(sd)));
            CHECK_EQ(app.GetSaveData().playerLevel, slot * 11);
            CHECK_EQ(app.GetSaveData().gold, slot * 111);
            const std::string summary = app.QuerySaveSlotSummary(slot);
            CHECK(summary.find("Lv." + std::to_string(slot * 11)) != std::string::npos);
            std::string onDisk;
            const std::string savePath = fs.GetWritableDir() + "/saves/save" + std::to_string(slot) + ".json";
            CHECK(ReadFileBytes(savePath, onDisk));
            CHECK(onDisk.find("\"playerLevel\"") != std::string::npos);
        }
        CHECK(app.QuerySaveSlotSummary(3).find("Lv.33") != std::string::npos);
        std::string marker;
        CHECK(ReadFileBytes(fs.GetWritableDir() + "/saves/active_slot.txt", marker));
        CHECK(marker.find("5") != std::string::npos);
        app.SwitchSaveSlot(2);
        CHECK_EQ(app.GetActiveSaveSlot(), 2);
        CHECK_EQ(app.GetSaveData().playerLevel, 22);
        CHECK_EQ(app.GetSaveData().gold, 222);

        // A second app instance must reload the persisted active slot (slot 2).
        FvmGameApp app2(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app2.Initialize());
        CHECK_EQ(app2.GetActiveSaveSlot(), 2);
        CHECK_EQ(app2.GetSaveData().playerLevel, 22);
        app2.SwitchSaveSlot(5);
        CHECK_EQ(app2.GetSaveData().playerLevel, 55);
        app2.SwitchSaveSlot(1);
        CHECK_EQ(app2.GetSaveData().playerLevel, 11);
        sprites.WaitAllAsyncJobs();
    }

    // 3. Six custom deck slots independent read/write + save round-trip.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_decks_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        DataCatalog catalog;
        ProgressionSystem prog;
        std::string err;
        CHECK(catalog.LoadAll(fs, &err));
        CHECK(prog.LoadAll(fs, catalog, &err));
        SaveData save{};
        save.version = 1.8;
        save.playerLevel = 20;
        for (int i = 0; i < 6; ++i) {
            std::vector<std::string> deck = {
                "small_fire", "deck_" + std::to_string(i) + "_a", "deck_" + std::to_string(i) + "_b"
            };
            prog.SaveCustomDeckSlot(save, i, deck, "卡组" + std::to_string(i + 1));
            CHECK(prog.LoadCustomDeckSlot(save, i) == deck);
            CHECK_EQ(prog.GetCustomDeckSlotName(save, i), std::string("卡组") + std::to_string(i + 1));
        }
        CHECK(save.activeDeck == prog.LoadCustomDeckSlot(save, 0));
        SaveData reloaded{};
        CHECK(SaveManager::Deserialize(SaveManager::Serialize(save), reloaded));
        for (int i = 0; i < 6; ++i) {
            const std::vector<std::string> expected = {
                "small_fire", "deck_" + std::to_string(i) + "_a", "deck_" + std::to_string(i) + "_b"
            };
            CHECK(prog.LoadCustomDeckSlot(reloaded, i) == expected);
            CHECK_EQ(prog.GetCustomDeckSlotName(reloaded, i), std::string("卡组") + std::to_string(i + 1));
        }
    }

    // 4. StartBattle(true): initial auto-pause placement + pause guard + deploy resumes battle.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_place_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 16;
            out.height = 16;
            out.pixels.assign(16 * 16 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 8;
            tb.height = 8;
            tb.rgbaPixels.assign(8 * 8 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());
        app.SetHardMode(false);
        app.SelectLevel("cookie_island");
        app.EnterReadyRoom();
        CHECK(app.StartBattle(true));
        CHECK(app.GetCurrentRoom() == RoomId::Battle);
        CHECK(app.IsAwaitingInitialPlayerPlacement());
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.GetBattlePlayerSystem().IsDeployArmed());
        CHECK(!app.GetBattlePlayerSystem().IsDeployed());

        // Pause guard: SetPaused(false), ESC/menu toggles, resume button and Space never unpause.
        app.SetPaused(false);
        CHECK(app.GetBattleWorld().IsPaused());
        InputState esc{};
        esc.lastKeyCode = 2070;
        app.Tick(esc, 60.0, "headless");
        CHECK(app.IsPauseMenuOpen());
        CHECK(app.GetBattleWorld().IsPaused());
        InputState space{};
        space.lastKeyCode = 2050;
        app.Tick(space, 60.0, "headless");
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.IsPauseMenuOpen());
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.IsAwaitingInitialPlayerPlacement());
        CHECK(app.HandleBackNavigation());
        CHECK(app.IsPauseMenuOpen());
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.HandleBackNavigation());
        CHECK(!app.IsPauseMenuOpen());
        CHECK(app.GetBattleWorld().IsPaused());
        app.Tick(space, 60.0, "headless");
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.IsAwaitingInitialPlayerPlacement());
        // Resume button click while awaiting must keep battle paused.
        InputState esc2{};
        esc2.lastKeyCode = 2070;
        app.Tick(esc2, 60.0, "headless");
        CHECK(app.IsPauseMenuOpen());
        InputState resumeClick{};
        resumeClick.mouseX = 960.0f + 75.0f;
        resumeClick.mouseY = 540.0f + 120.0f;
        resumeClick.leftPressed = true;
        app.Tick(resumeClick, 60.0, "headless");
        CHECK(!app.IsPauseMenuOpen());
        CHECK(app.GetBattleWorld().IsPaused());
        CHECK(app.IsAwaitingInitialPlayerPlacement());

        // Deploy on a legal cell: immediately clears gate and resumes simulation.
        int targetCol = -1, targetRow = -1;
        const int cols = app.GetBattleWorld().GetCols();
        const int rows = app.GetBattleWorld().GetRows();
        for (int r = 0; r < rows && targetCol < 0; ++r) {
            for (int c = 0; c < cols; ++c) {
                if (app.GetBattleWorld().CanPlaceCard("small_fire", c, r) &&
                    app.GetBattlePlayerSystem().CanDeployAt(app.GetBattleWorld(), c, r)) {
                    targetCol = c;
                    targetRow = r;
                    break;
                }
            }
        }
        CHECK(targetCol >= 0 && targetRow >= 0);
        if (targetCol >= 0) {
            const WorldPos wp = app.GetBattleWorld().GridToWorld(targetCol, targetRow);
            InputState click{};
            click.mouseX = wp.x;
            click.mouseY = wp.y;
            click.leftPressed = true;
            app.Tick(click, 60.0, "headless");
            CHECK(!app.IsAwaitingInitialPlayerPlacement());
            CHECK(app.GetBattlePlayerSystem().IsDeployed());
            CHECK(!app.GetBattleWorld().IsPaused());
            CHECK(!app.GetBattlePlayerSystem().IsDeployArmed());
        }
        sprites.WaitAllAsyncJobs();
    }

    // 5. 60-frame delayed auto flame collection.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_flame_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 16;
            out.height = 16;
            out.pixels.assign(16 * 16 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 8;
            tb.height = 8;
            tb.rgbaPixels.assign(8 * 8 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());
        app.SetHardMode(false);
        app.SelectLevel("cookie_island");
        app.EnterReadyRoom();
        CHECK(app.StartBattle());
        CHECK(!app.GetBattleWorld().IsPaused());

        int pcol = -1, prow = -1;
        const int cols = app.GetBattleWorld().GetCols();
        const int rows = app.GetBattleWorld().GetRows();
        for (int r = 0; r < rows && pcol < 0; ++r) {
            for (int c = 0; c < cols; ++c) {
                if (app.GetBattleWorld().CanPlaceCard("small_fire", c, r)) {
                    pcol = c;
                    prow = r;
                    break;
                }
            }
        }
        CHECK(pcol >= 0 && prow >= 0);
        const WorldPos slotPos = app.GetBattleWorld().GridToWorld(pcol, prow);
        InputState pressSlot{};
        pressSlot.mouseX = 535.0f;
        pressSlot.mouseY = 90.0f;
        pressSlot.leftPressed = true;
        pressSlot.leftHeld = true;
        app.Tick(pressSlot, 60.0, "2in1");
        InputState placeClick{};
        placeClick.mouseX = slotPos.x;
        placeClick.mouseY = slotPos.y;
        placeClick.leftPressed = true;
        app.Tick(placeClick, 60.0, "2in1");
        CHECK(app.GetBattleWorld().GetCards().size() >= static_cast<size_t>(1));

        EntityId flameId = kInvalidEntityId;
        InputState idle{};
        for (int i = 0; i < 900 && flameId == kInvalidEntityId; ++i) {
            app.Tick(idle, 60.0, "2in1");
            for (const auto& fl : app.GetBattleWorld().GetFlames()) {
                if (!fl.collected) {
                    flameId = fl.id;
                    break;
                }
            }
        }
        CHECK(flameId != kInvalidEntityId);
        const int flameBefore = app.GetBattleWorld().GetFlame();
        auto hasFlame = [&app](EntityId id) {
            for (const auto& fl : app.GetBattleWorld().GetFlames()) {
                if (fl.id == id && !fl.collected) return true;
            }
            return false;
        };
        if (flameId != kInvalidEntityId) {
            for (int i = 0; i < 50; ++i) {
                app.Tick(idle, 60.0, "2in1");
            }
            CHECK(hasFlame(flameId));
            for (int i = 0; i < 15; ++i) {
                app.Tick(idle, 60.0, "2in1");
            }
            CHECK(!hasFlame(flameId));
            CHECK(app.GetBattleWorld().GetFlame() > flameBefore);
        }
        sprites.WaitAllAsyncJobs();
    }

    // 6. Four-tier shovel (copper/silver/gold) flame refund ratios.
    {
        const struct ShovelCase { const char* key; ShovelLevel lvl; float ratio; } cases[] = {
            {"copper", ShovelLevel::Copper, 0.10f},
            {"silver", ShovelLevel::Silver, 0.25f},
            {"gold", ShovelLevel::Gold, 0.50f},
        };
        for (const auto& sc : cases) {
            HostRawFileSystem fs(rawRoot, TempPath(std::string("stage6_shovel_") + sc.key));
            ::mkdir(fs.GetWritableDir().c_str(), 0755);
            ::mkdir((fs.GetWritableDir() + "/saves").c_str(), 0755);
            SaveData seed{};
            seed.version = 1.8;
            seed.playerLevel = 15;
            seed.gold = 1200;
            seed.pcMeta["pc_item_shovel"] = sc.key;
            std::string err;
            CHECK(SaveManager::SaveToFile(fs.GetWritableDir() + "/saves/save1.json", seed, &err));
            CHECK(err.empty());

            MockRenderer mr;
            SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
                out.width = 16;
                out.height = 16;
                out.pixels.assign(16 * 16 * 4, 255);
                return true;
            });
            TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
                TextBitmap tb{};
                tb.width = 8;
                tb.height = 8;
                tb.rgbaPixels.assign(8 * 8 * 4, 255);
                return tb;
            });
            FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
            CHECK(app.Initialize());
            app.SetHardMode(false);
            CHECK(app.GetProgression().GetShovelLevel(app.GetSaveData()) == sc.lvl);
            app.SelectLevel("cookie_island");
            app.EnterReadyRoom();
            CHECK(app.StartBattle());

            int pcol = -1, prow = -1;
            const int cols = app.GetBattleWorld().GetCols();
            const int rows = app.GetBattleWorld().GetRows();
            for (int r = 0; r < rows && pcol < 0; ++r) {
                for (int c = 0; c < cols; ++c) {
                    if (app.GetBattleWorld().CanPlaceCard("small_fire", c, r)) {
                        pcol = c;
                        prow = r;
                        break;
                    }
                }
            }
            CHECK(pcol >= 0 && prow >= 0);
            if (pcol < 0) continue;
            const WorldPos wp = app.GetBattleWorld().GridToWorld(pcol, prow);
            InputState pressSlot{};
            pressSlot.mouseX = 535.0f;
            pressSlot.mouseY = 90.0f;
            pressSlot.leftPressed = true;
            pressSlot.leftHeld = true;
            app.Tick(pressSlot, 60.0, "2in1");
            InputState placeClick{};
            placeClick.mouseX = wp.x;
            placeClick.mouseY = wp.y;
            placeClick.leftPressed = true;
            app.Tick(placeClick, 60.0, "2in1");

            const size_t cardCountAfterPlace = app.GetBattleWorld().GetCards().size();
            CHECK(cardCountAfterPlace >= static_cast<size_t>(1));
            const int flameBeforeShovel = app.GetBattleWorld().GetFlame();
            const int slotCount = static_cast<int>(app.GetBattleWorld().GetSlots().size());
            float shovelX = 0.0f;
            float shovelY = 0.0f;
            if (slotCount <= 14) {
                shovelX = 350.0f + 83.0f * 1.8f + 80.0f + 90.0f * static_cast<float>(std::max(1, slotCount) - 1);
            } else {
                shovelX = 350.0f + 83.0f * 1.8f + 80.0f + 90.0f * 13.0f - 33.0f;
                shovelY = 118.0f * static_cast<float>(slotCount - 14) + 17.0f;
            }
            InputState shovelClick{};
            shovelClick.mouseX = shovelX + 40.0f;
            shovelClick.mouseY = shovelY + 40.0f;
            shovelClick.leftPressed = true;
            app.Tick(shovelClick, 60.0, "2in1");
            InputState cellClick{};
            cellClick.mouseX = wp.x;
            cellClick.mouseY = wp.y;
            cellClick.leftPressed = true;
            app.Tick(cellClick, 60.0, "2in1");

            CHECK_EQ(app.GetBattleWorld().GetCards().size(), cardCountAfterPlace - 1);
            const CardDef* cd = app.GetCatalog().FindCard("small_fire");
            CHECK(cd != nullptr);
            int star = 0, shape = 0;
            if (const OwnedCardSave* oc = app.GetProgression().FindOwnedCard(app.GetSaveData(), "small_fire")) {
                star = oc->star;
                shape = oc->shape;
            }
            const int baseCost = cd
                ? cd->GetShape(shape).cost[static_cast<size_t>(std::clamp(star, 0, kMaxCardStars - 1))]
                : 0;
            const int expectedRefund = static_cast<int>(
                std::floor(static_cast<double>(baseCost) * static_cast<double>(sc.ratio)));
            CHECK(expectedRefund > 0);
            CHECK_EQ(app.GetBattleWorld().GetFlame() - flameBeforeShovel, expectedRefund);
            sprites.WaitAllAsyncJobs();
        }
    }

    // 7. SpriteAtlasManager previous-frame hot page eviction pinning regression.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage6_atlas_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 64;
            out.height = 64;
            out.pixels.assign(64 * 64 * 4, 255);
            return true;
        });
        CHECK(sprites.Initialize());
        sprites.PrefetchGroupAsync("UI", 3);
        sprites.WaitAllAsyncJobs();
        const size_t pageBytes = 64u * 64u * 4u;
        sprites.SetMaxVramBytes(pageBytes * 3u - 100u);
        sprites.BeginFrame();
        CHECK_EQ(sprites.GetLoadedPageCount(), static_cast<size_t>(3));
        CHECK_EQ(mr.destroyedTextures, static_cast<uint32_t>(0));
        // Immediately following frame: previous-frame hot pages must stay pinned.
        sprites.BeginFrame();
        CHECK_EQ(sprites.GetLoadedPageCount(), static_cast<size_t>(3));
        CHECK_EQ(mr.destroyedTextures, static_cast<uint32_t>(0));
        // Two frames later the now-cold pages are eligible for budget eviction.
        sprites.BeginFrame();
        CHECK(sprites.GetLoadedPageCount() <= static_cast<size_t>(2));
        CHECK(mr.destroyedTextures > 0);
        sprites.ClearGpuCache();
    }
}

// --- Stage 7E: Chapter 9 Snowy + v3.2.0 scene interactions + 4399 + 120Hz ---

static void TestStage7Snowy4399And120HzParity() {
    RegisterAllGameplayBehaviorsForTests();
    const std::string rawRoot = "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile";

    HostRawFileSystem dataFs(rawRoot, TempPath("stage7_data_root"));
    ::mkdir(dataFs.GetWritableDir().c_str(), 0755);
    DataCatalog catalog;
    ProgressionSystem prog;
    std::string err;
    CHECK(catalog.LoadAll(dataFs, &err));
    CHECK(prog.LoadAll(dataFs, catalog, &err));
    CHECK_EQ(catalog.GetCards().size(), static_cast<size_t>(86));
    CHECK_EQ(catalog.GetEnemies().size(), static_cast<size_t>(172));
    CHECK_EQ(catalog.GetBosses().size(), static_cast<size_t>(43));
    CHECK_EQ(catalog.GetMaps().size(), static_cast<size_t>(9));
    CHECK_EQ(catalog.GetLevelHashes().size(), static_cast<size_t>(310));
    auto& reg = BehaviorRegistry::Instance();
    for (const auto& c : catalog.GetCards()) {
        CHECK(reg.HasCard(c.id));
        auto inst = reg.CreateCard(c.id);
        CHECK(inst != nullptr);
    }
    for (const auto& e : catalog.GetEnemies()) {
        CHECK(reg.HasEnemy(e.id));
        auto inst = reg.CreateEnemy(e.id);
        CHECK(inst != nullptr);
    }
    for (const auto& b : catalog.GetBosses()) {
        CHECK(reg.HasEnemy(b.id));
    }
    CHECK(reg.HasEnemy("snow_normal_mouse"));
    CHECK(reg.HasEnemy("snow_giant_mouse_grave"));
    CHECK(reg.HasEnemy("ice_giant_mouse_ice_spike"));
    CHECK(reg.HasEnemy("ice_giant_mouse_ice_barrier"));
    CHECK(reg.HasEnemy("elsa_mouse_skill_3_bullet"));

    // 1. Camp port thunder_snowy route unlock, 2-frame anti-click-through delay,
    //    pioneer wave injection, and town 6-building hotspots + 120Hz config callback.
    {
        HostRawFileSystem fs(rawRoot, TempPath("stage7_app_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 64;
            out.height = 64;
            out.pixels.assign(64 * 64 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 32;
            tb.height = 16;
            tb.rgbaPixels.assign(32 * 16 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());

        SaveData sd = app.GetSaveData();
        sd.playerLevel = 25;
        sd.pcMeta["island_notices"] =
            "volcanic_unlocked,floating_unlocked,volcanic_entered,floating_entered,camp_entered";
        sd.pcMeta.erase("camp_port_tip_done");
        CHECK(app.ImportExternalSaveJson(SaveManager::Serialize(sd)));

        app.SelectMap("explore_camp");
        app.EnterMap();
        CHECK(app.GetCurrentRoom() == RoomId::Map);
        const WorldMapDef* campMap = app.GetCatalog().FindMap("explore_camp");
        CHECK(campMap != nullptr);
        float portX = -1.0f, portY = -1.0f;
        if (campMap) {
            for (const auto& n : campMap->levels) {
                if (n.id == "camp_port") {
                    portX = n.buttonX;
                    portY = n.buttonY;
                    break;
                }
            }
        }
        CHECK(portX > 0.0f && portY > 0.0f);
        auto clickAt = [&](float x, float y) {
            InputState in{};
            in.mouseX = x;
            in.mouseY = y;
            in.leftPressed = true;
            app.Tick(in, 60.0, "2in1");
        };
        clickAt(portX, portY);
        const auto tipDoneIt = app.GetSaveData().pcMeta.find("camp_port_tip_done");
        CHECK(tipDoneIt != app.GetSaveData().pcMeta.end());
        if (tipDoneIt != app.GetSaveData().pcMeta.end()) {
            CHECK_EQ(tipDoneIt->second, std::string("1"));
        }
        clickAt(720.0f, 250.0f); // snow mountain route button
        InputState empty{};
        app.Tick(empty, 60.0, "2in1");
        CHECK_EQ(app.GetCurrentMapId(), std::string("explore_camp"));
        CHECK(app.GetCurrentRoom() == RoomId::Map);
        app.Tick(empty, 60.0, "2in1");
        CHECK_EQ(app.GetCurrentMapId(), std::string("thunder_snowy"));
        CHECK(app.GetCurrentRoom() == RoomId::Map);

        struct SnowBossExpect { const char* levelId; const char* bossId; };
        const SnowBossExpect snowBosses[3] = {
            {"olaf_ice_daytime", "olaf_mouse"},
            {"giant_sorbet_daytime", "ice_giant_mouse"},
            {"elsa_frappuccino", "elsa_mouse"},
        };
        const char* const snowEnemyIds[8] = {
            "snow_normal_mouse", "snow_football_fan_mouse", "skiing_mouse",
            "snow_balloon_mouse", "ice_cart_mouse", "snowball_mouse",
            "snow_giant_mouse", "seal_mouse",
        };
        for (const auto& sb : snowBosses) {
            app.SelectLevel(sb.levelId);
            app.EnterReadyRoom();
            CHECK(app.GetCurrentRoom() == RoomId::Ready);
            const LevelConfig& cfg = app.GetActiveLevelConfig();
            CHECK_EQ(cfg.waves.size(), static_cast<size_t>(5));
            bool seenEnemy[8] = {false, false, false, false, false, false, false, false};
            bool seenBoss = false;
            for (const auto& w : cfg.waves) {
                for (const auto& sw : w.subwaves) {
                    for (const auto& sp : sw.spawns) {
                        for (int i = 0; i < 8; ++i) {
                            if (sp.enemyId == snowEnemyIds[i]) seenEnemy[i] = true;
                        }
                        if (sp.enemyId == sb.bossId && sp.isBoss) seenBoss = true;
                    }
                }
            }
            for (int i = 0; i < 8; ++i) CHECK(seenEnemy[i]);
            CHECK(seenBoss);
        }
        CHECK(app.StartBattle(false));
        CHECK(app.GetCurrentRoom() == RoomId::Battle);
        CHECK(!app.GetBattleWorld().GetSlots().empty());
        CHECK(app.GetMapHazards().GetMapId() == "thunder_snowy");

        // Town 6-building hotspots: tower + 5 panels.
        app.EnterMenu();
        clickAt(971.0f, 472.0f); // Magic Tower Cake
        CHECK(app.GetCurrentRoom() == RoomId::TowerCake);
        struct BuildingExpect { float x; float y; TownPanelKind kind; };
        const BuildingExpect buildings[5] = {
            {645.0f, 357.0f, TownPanelKind::Craft},
            {583.0f, 600.0f, TownPanelKind::Shop},
            {1673.0f, 610.0f, TownPanelKind::InfoIsland},
            {1411.0f, 277.0f, TownPanelKind::Package},
            {1376.0f, 546.0f, TownPanelKind::Task},
        };
        for (const auto& b : buildings) {
            app.EnterMenu();
            clickAt(b.x, b.y);
            CHECK(app.GetTownPanels().IsOpen());
            CHECK(app.GetTownPanels().GetActivePanel() == b.kind);
            CHECK(app.HandleBackNavigation());
            CHECK(!app.GetTownPanels().IsOpen());
        }

        // 120Hz config toggle + callback bridge.
        app.EnterMenu();
        bool cbValue = true;
        int cbCount = 0;
        app.SetHighFpsInterpChangedCallback([&](bool enabled) {
            cbValue = enabled;
            ++cbCount;
        });
        CHECK(app.IsHighFpsInterpEnabled());
        clickAt(450.0f, 153.0f); // config HUD button
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::ConfigMenu);
        clickAt(1080.0f, 295.0f); // graphics tab
        clickAt(1160.0f, 550.0f); // 120Hz toggle
        CHECK(!app.IsHighFpsInterpEnabled());
        CHECK(!cbValue);
        CHECK_EQ(cbCount, 1);
        clickAt(1160.0f, 550.0f);
        CHECK(app.IsHighFpsInterpEnabled());
        CHECK(cbValue);
        CHECK_EQ(cbCount, 2);
        app.Render();
        CHECK(mr.GetLastFrameQuadCount() > 0);
        CHECK(app.HandleBackNavigation());

        // Layered Back: shop confirm submenu -> panel intact -> main panel closed.
        app.EnterMenu();
        app.GetTownPanels().Open(TownPanelKind::Shop);
        clickAt(342.0f, 350.0f); // first goods card -> purchase confirm
        CHECK(app.CanConsumeBack());
        CHECK(app.HandleBackNavigation());
        CHECK(app.GetTownPanels().IsOpen());
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::Shop);
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());

        // Layered Back: card edit submenu -> package intact -> main panel closed.
        app.GetTownPanels().Open(TownPanelKind::Package, "small_fire");
        clickAt(1036.0f, 192.0f); // card 0 edit menu
        CHECK(app.HandleBackNavigation());
        CHECK(app.GetTownPanels().IsOpen());
        CHECK(app.GetTownPanels().GetActivePanel() == TownPanelKind::Package);
        CHECK(app.HandleBackNavigation());
        CHECK(!app.GetTownPanels().IsOpen());

        // 4399 craft altar: clover tier + insurance toggle + confirm UI path.
        SaveData cs = app.GetSaveData();
        for (auto& oc : cs.cards) {
            if (oc.id == "small_fire") oc.star = 9;
        }
        cs.gold = 100000;
        cs.materials["secret_spices"] = 1000;
        cs.materials["royal_spices"] = 1000;
        cs.materials["clover_1"] = 10;
        cs.materials["clover_2"] = 10;
        cs.materials["clover_3"] = 10;
        cs.materials["clover_4"] = 10;
        CHECK(app.ImportExternalSaveJson(SaveManager::Serialize(cs)));
        app.GetTownPanels().Open(TownPanelKind::Craft, "small_fire");
        app.Render();
        const int goldBeforeCraft = app.GetSaveData().gold;
        clickAt(628.0f, 594.0f); // tier 2 clover
        clickAt(405.0f, 682.0f); // insurance toggle on
        clickAt(655.0f, 758.0f); // confirm 4399 craft
        CHECK(app.GetSaveData().gold < goldBeforeCraft);
        const OwnedCardSave* crafted = app.GetProgression().FindOwnedCard(app.GetSaveData(), "small_fire");
        CHECK(crafted != nullptr);
        if (crafted) CHECK(crafted->star >= 9);
        CHECK(app.HandleBackNavigation());
        sprites.WaitAllAsyncJobs();
    }

    // 2. sea_salt cleanse/shield, ice_cream_pult first large double direct/splash/freeze,
    //    Snow 3 BOSSes (Elsa permanently Air) and snowstorm 5x5 freeze/chill.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId saltId = w.SpawnCardDirect("sea_salt", 4, 3, 0);
        const EntityId neighborId = w.SpawnCardDirect("small_fire", 3, 3, 0);
        CHECK(saltId != kInvalidEntityId);
        CHECK(neighborId != kInvalidEntityId);
        CardBase* neighbor = w.FindCard(neighborId);
        CHECK(neighbor != nullptr);
        if (neighbor) {
            neighbor->isFrozen = true;
            neighbor->frozenTimer = 600;
            neighbor->isSlowdown = true;
            neighbor->iceTimer = 600;
            neighbor->isMedusaStatue = true;
            neighbor->medusaStatueTimer = 600;
        }
        for (int i = 0; i < 60; ++i) w.Step();
        neighbor = w.FindCard(neighborId);
        CHECK(neighbor != nullptr);
        if (neighbor) {
            CHECK(!neighbor->isFrozen);
            CHECK_EQ(neighbor->frozenTimer, 0);
            CHECK(!neighbor->isSlowdown);
            CHECK_EQ(neighbor->iceTimer, 0);
            CHECK(!neighbor->isMedusaStatue);
            CHECK_EQ(neighbor->medusaStatueTimer, 0);
            CHECK(GetSeaSaltShieldRemaining(neighborId) > 0);
            neighbor->isFrozen = true;
            neighbor->frozenTimer = 50;
            neighbor->isMedusaStatue = true;
            neighbor->medusaStatueTimer = 50;
            w.Step();
            CHECK(!neighbor->isFrozen);
            CHECK_EQ(neighbor->frozenTimer, 0);
            CHECK(!neighbor->isMedusaStatue);
            CHECK_EQ(neighbor->medusaStatueTimer, 0);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        w.InitializeLevel(lv, {});
        const EntityId pultId = w.SpawnCardDirect("ice_cream_pult", 1, 3, 0);
        CHECK(pultId != kInvalidEntityId);
        const float enemyX0 = w.GridToWorld(5, 3).x;
        const float enemyX1 = w.GridToWorld(6, 3).x;
        const EntityId e0 = w.SpawnEnemy("snow_normal_mouse", 3, enemyX0, 1.0f);
        const EntityId e1 = w.SpawnEnemy("snow_normal_mouse", 3, enemyX1, 1.0f);
        EnemyBase* en0 = w.FindEnemy(e0);
        EnemyBase* en1 = w.FindEnemy(e1);
        CHECK(en0 != nullptr && en1 != nullptr);
        if (en0) { en0->moveSpeed = 0.0f; en0->x = enemyX0; en0->gridRow = 3; }
        if (en1) { en1->moveSpeed = 0.0f; en1->x = enemyX1; en1->gridRow = 3; }
        const float hp0Start = en0 ? en0->hp : 0.0f;
        const float hp1Start = en1 ? en1->hp : 0.0f;
        bool sawBullet = false;
        float bulletDamage = 0.0f;
        bool sawLargeSprite = false;
        for (int step = 0; step < 420; ++step) {
            w.Step();
            for (const auto& up : w.GetBullets()) {
                const BulletBase* b = up.get();
                if (b && b->alive && b->bulletId == "obj_icecreampult_bullet") {
                    sawBullet = true;
                    bulletDamage = b->damage;
                    if (b->spriteName.find("large") != std::string::npos) sawLargeSprite = true;
                }
            }
            en0 = w.FindEnemy(e0);
            en1 = w.FindEnemy(e1);
            if ((en0 && en0->hp < hp0Start) || (en1 && en1->hp < hp1Start)) break;
        }
        CHECK(sawBullet);
        CHECK_NEAR(bulletDamage, 40.0f);
        CHECK(sawLargeSprite);
        en0 = w.FindEnemy(e0);
        en1 = w.FindEnemy(e1);
        CHECK(en0 != nullptr && en1 != nullptr);
        if (en0 && en1) {
            const float loss0 = hp0Start - en0->hp;
            const float loss1 = hp1Start - en1->hp;
            const float totalLoss = loss0 + loss1;
            CHECK_NEAR(totalLoss, 60.0f); // 40 direct + 20 splash
            CHECK((std::fabs(loss0 - 40.0f) < 0.5f && std::fabs(loss1 - 20.0f) < 0.5f) ||
                  (std::fabs(loss1 - 40.0f) < 0.5f && std::fabs(loss0 - 20.0f) < 0.5f));
            CHECK(en0->frozenTimer > 0);
            CHECK(en1->frozenTimer > 0);
            CHECK(en0->iceTimer > 0);
            CHECK(en1->iceTimer > 0);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        lv.firstWaveDelaySec = 100000.0f;
        w.InitializeLevel(lv, {});
        const EntityId olafId = w.SpawnEnemy("olaf_mouse", 3, 1300.0f);
        EnemyBase* olaf = w.FindEnemy(olafId);
        CHECK(olaf != nullptr && olaf->isBoss);
        if (olaf) CHECK_NEAR(olaf->maxHp, 50000.0f);
        const EntityId iceId = w.SpawnEnemy("ice_giant_mouse", 3, 1500.0f);
        EnemyBase* ice = w.FindEnemy(iceId);
        CHECK(ice != nullptr && ice->isBoss);
        if (ice) CHECK_NEAR(ice->maxHp, 80000.0f);
        const EntityId elsaId = w.SpawnEnemy("elsa_mouse", 3, 1700.0f);
        EnemyBase* elsa = w.FindEnemy(elsaId);
        CHECK(elsa != nullptr && elsa->isBoss);
        if (elsa) {
            CHECK_NEAR(elsa->maxHp, 100000.0f);
            CHECK(elsa->feature == TargetFeature::Air);
        }
        for (int step = 0; step < 600; ++step) {
            w.Step();
            if (step % 60 == 0) {
                elsa = w.FindEnemy(elsaId);
                if (elsa) CHECK(elsa->feature == TargetFeature::Air);
            }
        }
        elsa = w.FindEnemy(elsaId);
        CHECK(elsa != nullptr);
        if (elsa) CHECK(elsa->feature == TargetFeature::Air);
    }
    {
        BattleWorld sw;
        catalog.PopulateBattleWorld(sw);
        LevelConfig slv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(slv);
        sw.InitializeLevel(slv, {});
        const EntityId cardId = sw.SpawnCardDirect("small_fire", 4, 3, 0);
        CHECK(cardId != kInvalidEntityId);
        MapHazardSystem hz;
        LevelConfig scfg = MakeLevel(9, 7, -1);
        hz.ResetForLevel("thunder_snowy", "olaf_ice_daytime", scfg, 777u);
        sw.SpawnMapObject("snowstorm", 4, 3);
        hz.Step(sw);
        CHECK(hz.ActiveSnowstormCount() >= 1);
        for (int i = 0; i < 155; ++i) hz.Step(sw);
        CardBase* card = sw.FindCard(cardId);
        CHECK(card != nullptr);
        if (card) {
            CHECK(card->frozenTimer >= 60 * 60);
            CHECK(card->iceTimer >= 120 * 60);
        }
        MapHazardSystem hz2;
        hz2.ResetForLevel("thunder_snowy", "olaf_ice_daytime", scfg, 778u);
        hz2.EnableSnowstorm(5.0f);
        for (int i = 0; i < 300; ++i) hz2.Step(sw);
        CHECK(hz2.ActiveSnowstormCount() >= 1);
    }

    // 3. Bomb zero ash on BOSS; chocolate_bread + melon_shield stops skateboard/skiing vault;
    //    diamond/coffin/grave/ice-spike block normal cards but allow floating sea_salt.
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        lv.firstWaveDelaySec = 100000.0f;
        w.InitializeLevel(lv, {});
        const EntityId bossId = w.SpawnEnemy("olaf_mouse", 3, 1300.0f);
        EnemyBase* boss = w.FindEnemy(bossId);
        CHECK(boss != nullptr);
        if (boss) {
            const float hpBefore = boss->hp;
            CHECK_NEAR(boss->OnTakeDamage(w, 5000.0f, DamageType::Ash), 0.0f);
            CHECK_NEAR(boss->hp, hpBefore);
        }
        const EntityId normalId = w.SpawnEnemy("snow_normal_mouse", 2, 1300.0f);
        EnemyBase* normal = w.FindEnemy(normalId);
        CHECK(normal != nullptr);
        if (normal) {
            const float hpBefore = normal->hp;
            CHECK_NEAR(normal->OnTakeDamage(w, 100.0f, DamageType::Ash), 100.0f);
            CHECK_NEAR(normal->hp, hpBefore - 100.0f);
        }
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        lv.firstWaveDelaySec = 100000.0f;
        w.InitializeLevel(lv, {});
        const EntityId cb2 = w.SpawnCardDirect("chocolate_bread", 4, 2, 0);
        const EntityId ms2 = w.SpawnCardDirect("melon_shield", 4, 2, 0);
        const EntityId cb3 = w.SpawnCardDirect("chocolate_bread", 4, 3, 0);
        const EntityId ms3 = w.SpawnCardDirect("melon_shield", 4, 3, 0);
        CHECK(cb2 != kInvalidEntityId && ms2 != kInvalidEntityId);
        CHECK(cb3 != kInvalidEntityId && ms3 != kInvalidEntityId);
        const WorldPos p2 = w.GridToWorld(4, 2);
        const WorldPos p3 = w.GridToWorld(4, 3);
        const EntityId sk8 = w.SpawnEnemy("skateboard_mouse", 2, p2.x + 50.0f, 1.0f);
        const EntityId ski3 = w.SpawnEnemy("skiing_mouse", 3, p3.x + 50.0f, 1.0f);
        EnemyBase* sk = w.FindEnemy(sk8);
        EnemyBase* ski = w.FindEnemy(ski3);
        CHECK(sk != nullptr && ski != nullptr);
        if (sk) sk->gridRow = 2;
        if (ski) ski->gridRow = 3;
        for (int i = 0; i < 80; ++i) w.Step();
        sk = w.FindEnemy(sk8);
        ski = w.FindEnemy(ski3);
        CHECK(sk != nullptr);
        CHECK(ski != nullptr);
        if (sk) CHECK(sk->x > p2.x);
        if (ski) CHECK(ski->x > p3.x);
        const CardBase* bread = w.FindCard(cb2);
        const CardBase* shield = w.FindCard(ms2);
        CHECK(bread != nullptr && bread->alive);
        CHECK(shield != nullptr && shield->alive);
    }
    {
        BattleWorld w;
        catalog.PopulateBattleWorld(w);
        LevelConfig lv = MakeLevel(9, 7, -1);
        AddPlaceholderWave(lv);
        lv.firstWaveDelaySec = 100000.0f;
        w.InitializeLevel(lv, {});
        struct Occupier { const char* id; int col; int row; };
        const Occupier occupiers[4] = {
            {"angelababy_diamond", 1, 1},
            {"pharaoh_coffin", 2, 1},
            {"snow_giant_mouse_grave", 3, 1},
            {"ice_giant_mouse_ice_spike", 4, 1},
        };
        for (const auto& o : occupiers) {
            const WorldPos p = w.GridToWorld(o.col, o.row);
            const EntityId eid = w.SpawnEnemy(o.id, o.row, p.x, 1.0f);
            EnemyBase* e = w.FindEnemy(eid);
            CHECK(e != nullptr);
            if (e) {
                e->x = p.x;
                e->y = p.y;
                e->gridCol = o.col;
                e->gridRow = o.row;
                e->state = EnemyState::Normal;
            }
            CHECK(!w.CanPlaceCard("small_fire", o.col, o.row));
            CHECK(w.CanPlaceCard("sea_salt", o.col, o.row));
            CHECK_EQ(w.SpawnCardDirect("small_fire", o.col, o.row), kInvalidEntityId);
        }
        CHECK(w.SpawnCardDirect("sea_salt", 1, 1, 0) != kInvalidEntityId);
    }

    // 4. 4399 clover multipliers / 6-star insurance mechanics (also exercised via UI above).
    {
        CHECK_NEAR(ProgressionSystem::Get4399CloverMultiplier(0), 1.0f);
        CHECK_NEAR(ProgressionSystem::Get4399CloverMultiplier(1), 1.2f);
        CHECK_NEAR(ProgressionSystem::Get4399CloverMultiplier(2), 1.4f);
        CHECK_NEAR(ProgressionSystem::Get4399CloverMultiplier(3), 1.8f);
        CHECK_NEAR(ProgressionSystem::Get4399CloverMultiplier(4), 2.0f);
        CHECK_NEAR(prog.Compute4399CraftSuccessRate(9, 0), 62.0f);
        CHECK(prog.Compute4399CraftSuccessRate(9, 3) <= 100.0f);
        CHECK_NEAR(prog.Get4399CraftInsuranceFee(10), 130.0f);
        SaveData cs{};
        prog.UnlockCard(cs, "small_fire", catalog, 9, 0);
        cs.gold = 100000;
        prog.AddMaterial(cs, "secret_spices", 2000);
        prog.AddMaterial(cs, "royal_spices", 2000);
        prog.AddMaterial(cs, "clover_1", 10);
        prog.AddMaterial(cs, "clover_2", 10);
        prog.AddMaterial(cs, "clover_3", 10);
        prog.AddMaterial(cs, "clover_4", 10);
        CardCraft4399Result rDrop{};
        CHECK(!prog.Attempt4399CardStarCraft(cs, "small_fire", catalog, 0, false, 99, &rDrop));
        CHECK(rDrop.attempted && rDrop.starDropped);
        CHECK_EQ(prog.FindOwnedCard(cs, "small_fire")->star, 8);
        CardCraft4399Result rProtect{};
        CHECK(!prog.Attempt4399CardStarCraft(cs, "small_fire", catalog, 0, true, 99, &rProtect));
        CHECK(rProtect.attempted && rProtect.starProtected && !rProtect.starDropped);
        CHECK_EQ(prog.FindOwnedCard(cs, "small_fire")->star, 8);
        CardCraft4399Result rSuccess{};
        CHECK(prog.Attempt4399CardStarCraft(cs, "small_fire", catalog, 1, false, 0, &rSuccess));
        CHECK(rSuccess.attempted && rSuccess.success);
        CHECK_EQ(prog.FindOwnedCard(cs, "small_fire")->star, 9);
    }

    // 5. 120Hz sub-frame interpolation midpoint & >160px snap anti-streak.
    {
        CHECK_NEAR(FvmGameApp::LerpSnapAxis(100.0f, 120.0f, 0.5f), 110.0f);
        CHECK_NEAR(FvmGameApp::LerpSnapAxis(100.0f, 140.0f, 0.25f), 110.0f);
        CHECK_NEAR(FvmGameApp::LerpSnapAxis(100.0f, 260.0f, 0.5f), 180.0f);
        CHECK_NEAR(FvmGameApp::LerpSnapAxis(100.0f, 265.0f, 0.5f), 265.0f);
        CHECK_NEAR(FvmGameApp::LerpSnapAxis(100.0f, 261.0f, 0.5f), 261.0f);

        HostRawFileSystem fs(rawRoot, TempPath("stage7_interp_save_root"));
        ::mkdir(fs.GetWritableDir().c_str(), 0755);
        MockRenderer mr;
        SpriteAtlasManager sprites(&fs, &mr, [](const uint8_t*, size_t, DecodedImageRGBA8& out) {
            out.width = 64;
            out.height = 64;
            out.pixels.assign(64 * 64 * 4, 255);
            return true;
        });
        TextAtlasCache text(&mr, [](const std::string&, double, uint32_t, double) {
            TextBitmap tb{};
            tb.width = 32;
            tb.height = 16;
            tb.rgbaPixels.assign(32 * 16 * 4, 255);
            return tb;
        });
        FvmGameApp app(&fs, &mr, &sprites, nullptr, &text);
        CHECK(app.Initialize());
        CHECK_NEAR(app.GetRenderAlpha(), 1.0f);
        app.SetRenderAlpha(5.0f);
        CHECK_NEAR(app.GetRenderAlpha(), 1.0f);
        app.SetRenderAlpha(-2.0f);
        CHECK_NEAR(app.GetRenderAlpha(), 0.0f);
        app.SetRenderAlpha(1.0f);

        LevelConfig custom;
        custom.levelName = "interp_test";
        custom.mapCols = 9;
        custom.mapRows = 7;
        custom.startingFlame = 500;
        custom.firstWaveDelaySec = 0.0f;
        custom.totalWaves = 1;
        custom.eliteWave = 1;
        custom.bossWave = 99;
        custom.grid.assign(7, std::vector<CellInitConfig>(9));
        WaveConfig wv;
        wv.waveIndex = 1;
        SubWaveConfig swc;
        swc.delayFrames = 100000;
        swc.minWaveFrames = 240;
        swc.maxWaveFrames = 1500;
        EnemySpawnEntry sp{};
        sp.enemyId = "skateboard_mouse";
        sp.row = 3;
        sp.hpMultiplier = 1.0f;
        swc.spawns.push_back(sp);
        wv.subwaves.push_back(swc);
        custom.waves.push_back(wv);

        app.LaunchCustomLevel(custom, "Interp Test");
        CHECK(app.StartBattle(false));
        InputState empty{};
        app.Tick(empty, 60.0, "2in1"); // spawn wave
        app.Tick(empty, 60.0, "2in1"); // one linear movement step
        auto findEnemyDrawX = [&]() -> float {
            for (const auto& cmd : mr.cmds) {
                if (std::fabs(cmd.depth - 135.0f) < 0.01f && cmd.w > 1.0f && cmd.h > 1.0f &&
                    cmd.texture != kInvalidTexture) {
                    return cmd.x;
                }
            }
            return -99999.0f;
        };
        app.SetRenderAlpha(0.0f);
        app.Render();
        const float x0 = findEnemyDrawX();
        app.SetRenderAlpha(0.5f);
        app.Render();
        const float xMid = findEnemyDrawX();
        app.SetRenderAlpha(1.0f);
        app.Render();
        const float x1 = findEnemyDrawX();
        CHECK(x0 > -1000.0f && xMid > -1000.0f && x1 > -1000.0f);
        CHECK(std::fabs(x1 - x0) > 0.05f);
        CHECK(std::fabs(xMid - (x0 + (x1 - x0) * 0.5f)) < 0.05f);

        // Difficulty HP scaling uses a non-mutating battle copy (repeated starts stay stable).
        auto runDifficultyHp = [&](const char* diffValue) -> float {
            SaveData sd = app.GetSaveData();
            sd.pcMeta["pc_difficulty"] = diffValue;
            if (app.ImportExternalSaveJson(SaveManager::Serialize(sd))) {
                app.LaunchCustomLevel(custom, "Interp Difficulty");
                app.StartBattle(false);
                app.Tick(empty, 60.0, "2in1");
                const auto& enemies = app.GetBattleWorld().GetEnemies();
                if (!enemies.empty() && enemies.front()) {
                    return enemies.front()->maxHp;
                }
            }
            return -1.0f;
        };
        const float hpEasy = runDifficultyHp("0");
        const float hpHard = runDifficultyHp("3");
        CHECK_NEAR(hpEasy, 170.0f * 0.8f);
        CHECK_NEAR(hpHard, 170.0f * 1.2f);
        CHECK_NEAR(app.GetActiveLevelConfig().waves[0].subwaves[0].spawns[0].hpMultiplier, 1.0f);
        app.SetRenderAlpha(1.0f);
        sprites.WaitAllAsyncJobs();
    }
}

// --- Runner ----------------------------------------------------------------

static void RunTest(const char* name, void (*fn)()) {
    const int before = g_failed;
    std::printf("[RUN ] %s\n", name);
    fn();
    if (g_failed == before) {
        std::printf("[ OK ] %s\n", name);
    } else {
        std::printf("[FAIL] %s (%d new failures)\n", name, g_failed - before);
    }
}

int main() {
    std::printf("FVM Phase 4 headless battle-core & full-content parity test suite\n");
    std::printf("=================================================================\n");
    RunTest("Phase4FullContentParity", TestPhase4FullContentParity);

    SetupDemoBehaviors();

    RunTest("LevelIntegrity", TestLevelIntegrity);
    RunTest("AssetPack", TestAssetPack);
    RunTest("PlacementAndCoords", TestPlacementAndCoords);
    RunTest("PausedActions", TestPausedActions);
    RunTest("BattleSimulation", TestBattleSimulation);
    RunTest("Defeat", TestDefeat);
    RunTest("AudioMixer", TestAudioMixer);
    RunTest("SaveManager", TestSaveManager);
    RunTest("RealFvmPacks", TestRealFvmPacks);
    RunTest("Phase3DeliciousSlice", TestPhase3DeliciousSlice);
    RunTest("Stage1CoreParity", TestStage1CoreParity);
    RunTest("Stage2DeliciousParity", TestStage2DeliciousParity);
    RunTest("BattlePlayerSystem", TestBattlePlayerSystem);
    RunTest("UpstreamSaveMigration", TestUpstreamSaveMigration);
    RunTest("Stage4All18BossesAndCardsParity", TestStage4All18BossesAndCardsParity);
    RunTest("Stage5AsyncAtlasAndBackNavParity", TestStage5AsyncAtlasAndBackNavParity);
    RunTest("Stage6UpstreamUiAndMenusParity", TestStage6UpstreamUiAndMenusParity);
    RunTest("Stage7Snowy4399And120HzParity", TestStage7Snowy4399And120HzParity);

    std::printf("==========================================\n");
    std::printf("%d checks, %d failures\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}