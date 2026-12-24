#include "engine/SpriteAtlasManager.h"
#include "engine/JsonLite.h"
#include "platform/OhosLog.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <utility>

#if defined(FVM_PLATFORM_OHOS)
#include <ffrt/task.h>
#endif

namespace fvm {

struct SpriteAtlasManager::AsyncState {
    std::mutex mutex;
    std::condition_variable cv;
    std::unordered_set<PageKey, PageKeyHash> inFlightPages;
    std::unordered_set<PageKey, PageKeyHash> readyDecodedPages;
    std::deque<ReadyPageResult> readyQueue;
    size_t activeJobs = 0;
    ImageDecodeFn decoder;
#if !defined(FVM_PLATFORM_OHOS)
    bool stopping = false;
    std::deque<DecodeJob> pendingJobs;
    std::vector<std::thread> hostWorkers;
#endif
};

struct SpriteAtlasManager::DecodeJobContext {
    std::shared_ptr<AsyncState> state;
    PageKey key;
    std::vector<uint8_t> compressedBytes;
};

SpriteAtlasManager::SpriteAtlasManager(IFileSystem* fs, IRenderBackend* renderer, ImageDecodeFn decoder)
    : fs_(fs), renderer_(renderer), decoder_(std::move(decoder)) {
    async_ = std::make_shared<AsyncState>();
    async_->decoder = decoder_;
#if !defined(FVM_PLATFORM_OHOS)
    for (int worker = 0; worker < 2; ++worker) {
        async_->hostWorkers.emplace_back([state = async_]() {
            for (;;) {
                DecodeJob job;
                {
                    std::unique_lock<std::mutex> lock(state->mutex);
                    state->cv.wait(lock, [&state]() {
                        return state->stopping || !state->pendingJobs.empty();
                    });
                    if (state->pendingJobs.empty()) {
                        if (state->stopping) return;
                        continue;
                    }
                    job = std::move(state->pendingJobs.front());
                    state->pendingJobs.pop_front();
                }
                SpriteAtlasManager::DecodeAndPublish(
                    state, std::move(job.key), std::move(job.compressedBytes));
            }
        });
    }
#endif
}

SpriteAtlasManager::~SpriteAtlasManager() {
    WaitAllAsyncJobs();
    ClearGpuCache();
#if !defined(FVM_PLATFORM_OHOS)
    if (async_) {
        {
            std::lock_guard<std::mutex> lock(async_->mutex);
            async_->stopping = true;
        }
        async_->cv.notify_all();
        for (std::thread& worker : async_->hostWorkers) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        async_->hostWorkers.clear();
    }
#endif
}

void SpriteAtlasManager::DecodeAndPublish(std::shared_ptr<AsyncState> state, PageKey key,
                                          std::vector<uint8_t> compressedBytes) {
    if (!state) return;
    DecodedImageRGBA8 decoded{};
    bool ok = false;
    if (state->decoder) {
        ok = state->decoder(compressedBytes.data(), compressedBytes.size(), decoded);
        if (ok && (decoded.width <= 0 || decoded.height <= 0 || decoded.pixels.empty())) {
            ok = false;
        }
    }
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->inFlightPages.erase(key);
        state->readyDecodedPages.insert(key);
        state->readyQueue.push_back(ReadyPageResult{key, std::move(decoded), ok});
        if (state->activeJobs > 0) {
            --state->activeJobs;
        }
    }
    state->cv.notify_all();
}

#if defined(FVM_PLATFORM_OHOS)
void SpriteAtlasManager::FfrtDecodeEntry(void* arg) {
    auto* ctx = static_cast<DecodeJobContext*>(arg);
    if (!ctx) return;
    DecodeAndPublish(ctx->state, std::move(ctx->key), std::move(ctx->compressedBytes));
    delete ctx;
}
#endif

bool SpriteAtlasManager::IsPagePendingOrReady(const PageKey& key) const {
    if (!async_) return false;
    std::lock_guard<std::mutex> lock(async_->mutex);
    return async_->inFlightPages.count(key) > 0 || async_->readyDecodedPages.count(key) > 0;
}

bool SpriteAtlasManager::QueueDecodeJob(const PageKey& key, std::vector<uint8_t> compressedBytes) {
    if (!async_) return false;
    {
        std::lock_guard<std::mutex> lock(async_->mutex);
        if (async_->inFlightPages.count(key) > 0 || async_->readyDecodedPages.count(key) > 0) {
            return false;
        }
        async_->inFlightPages.insert(key);
        ++async_->activeJobs;
    }
#if defined(FVM_PLATFORM_OHOS)
    auto* ctx = new DecodeJobContext{async_, key, std::move(compressedBytes)};
    ffrt_task_attr_t attr;
    if (ffrt_task_attr_init(&attr) != 0) {
        delete ctx;
        std::lock_guard<std::mutex> lock(async_->mutex);
        async_->inFlightPages.erase(key);
        if (async_->activeJobs > 0) {
            --async_->activeJobs;
        }
        async_->cv.notify_all();
        return false;
    }
    ffrt_task_attr_set_name(&attr, "fvm_atlas_dec");
    ffrt_task_attr_set_qos(&attr, ffrt_qos_user_initiated);
    ffrt_submit_f(&SpriteAtlasManager::FfrtDecodeEntry, ctx, nullptr, nullptr, &attr);
    ffrt_task_attr_destroy(&attr);
#else
    {
        std::lock_guard<std::mutex> lock(async_->mutex);
        async_->pendingJobs.push_back(DecodeJob{key, std::move(compressedBytes)});
    }
    async_->cv.notify_one();
#endif
    return true;
}

void SpriteAtlasManager::WaitAllAsyncJobs() {
    if (!async_) return;
    std::shared_ptr<AsyncState> state = async_;
    std::unique_lock<std::mutex> lock(state->mutex);
    state->cv.wait(lock, [&state]() { return state->activeJobs == 0; });
}

bool SpriteAtlasManager::Initialize() {
    if (!fs_) return false;
    std::vector<uint8_t> raw;
    if (!fs_->ReadRawFile("data/manifest.json", raw)) {
        FVM_LOGE("SpriteAtlasManager: failed to read data/manifest.json");
        return false;
    }
    JsonValue root;
    std::string err;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, &err)) {
        FVM_LOGE("SpriteAtlasManager: manifest.json parse error: %s", err.c_str());
        return false;
    }
    const JsonValue* s2g = root.Get("sprite_to_group");
    if (!s2g || !s2g->IsObject()) {
        FVM_LOGE("SpriteAtlasManager: manifest.json missing sprite_to_group");
        return false;
    }
    spriteToGroup_.clear();
    spriteToGroup_.reserve(s2g->objVal.size());
    for (const auto& kv : s2g->objVal) {
        if (kv.second.IsString()) {
            spriteToGroup_[kv.first] = kv.second.strVal;
        }
    }
    FVM_LOGI("SpriteAtlasManager initialized: %zu sprites indexed", spriteToGroup_.size());
    return !spriteToGroup_.empty();
}

bool SpriteAtlasManager::EnsureGroupMounted(const std::string& groupName) {
    if (groupName.empty() || !fs_) return false;
    if (groups_.count(groupName) > 0) {
        return true;
    }
    const std::string relPath = "packs/tg_" + groupName + ".fvmpak";
    auto mounted = fs_->OpenAssetPack(relPath);
    if (!mounted || !mounted->reader.IsOpen()) {
        FVM_LOGW("SpriteAtlasManager: failed to open %s", relPath.c_str());
        return false;
    }
    std::vector<uint8_t> metaBytes;
    if (!mounted->reader.ReadEntryBytes("meta.json", metaBytes)) {
        FVM_LOGE("SpriteAtlasManager: missing meta.json in %s", relPath.c_str());
        return false;
    }
    JsonValue root;
    std::string err;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(metaBytes.data()), metaBytes.size(), root, &err)) {
        FVM_LOGE("SpriteAtlasManager: meta.json parse error in %s: %s", relPath.c_str(), err.c_str());
        return false;
    }

    auto bundle = std::make_unique<GroupBundle>();
    bundle->name = groupName;
    bundle->pack = std::move(mounted);

    if (const JsonValue* pagesVal = root.Get("pages"); pagesVal && pagesVal->IsArray()) {
        bundle->pages.reserve(pagesVal->arrVal.size());
        for (const auto& p : pagesVal->arrVal) {
            AtlasPageMeta pm{};
            pm.file = p.GetString("file");
            pm.width = static_cast<uint16_t>(p.GetInt("w", 2048));
            pm.height = static_cast<uint16_t>(p.GetInt("h", 2048));
            bundle->pages.push_back(std::move(pm));
        }
    }

    if (const JsonValue* spritesVal = root.Get("sprites"); spritesVal && spritesVal->IsObject()) {
        bundle->sprites.reserve(spritesVal->objVal.size());
        for (const auto& kv : spritesVal->objVal) {
            const JsonValue& sv = kv.second;
            SpriteMeta sm{};
            sm.name = kv.first;
            sm.textureGroup = groupName;
            sm.canvasWidth = static_cast<uint16_t>(sv.GetInt("w", 0));
            sm.canvasHeight = static_cast<uint16_t>(sv.GetInt("h", 0));
            sm.originX = static_cast<int16_t>(sv.GetInt("originX", 0));
            sm.originY = static_cast<int16_t>(sv.GetInt("originY", 0));
            sm.fps = sv.GetFloat("fps", 30.0f);
            if (const JsonValue* bb = sv.Get("bbox"); bb && bb->IsArray() && bb->arrVal.size() >= 4) {
                sm.bboxLeft = static_cast<int16_t>(bb->arrVal[0].AsInt(0));
                sm.bboxTop = static_cast<int16_t>(bb->arrVal[1].AsInt(0));
                sm.bboxRight = static_cast<int16_t>(bb->arrVal[2].AsInt(0));
                sm.bboxBottom = static_cast<int16_t>(bb->arrVal[3].AsInt(0));
            }
            if (const JsonValue* fr = sv.Get("frames"); fr && fr->IsArray()) {
                sm.frames.reserve(fr->arrVal.size());
                for (const auto& f : fr->arrVal) {
                    SpriteFrameMeta fm{};
                    fm.page = static_cast<uint16_t>(f.GetInt("p", 0));
                    fm.x = static_cast<uint16_t>(f.GetInt("x", 0));
                    fm.y = static_cast<uint16_t>(f.GetInt("y", 0));
                    fm.w = static_cast<uint16_t>(f.GetInt("w", 0));
                    fm.h = static_cast<uint16_t>(f.GetInt("h", 0));
                    fm.trimOffsetX = static_cast<int16_t>(f.GetInt("ox", 0));
                    fm.trimOffsetY = static_cast<int16_t>(f.GetInt("oy", 0));
                    sm.frames.push_back(fm);
                }
            }
            bundle->sprites[kv.first] = std::move(sm);
        }
    }

    FVM_LOGI("Mounted group '%s': %zu sprites, %zu pages",
             groupName.c_str(), bundle->sprites.size(), bundle->pages.size());
    groups_[groupName] = std::move(bundle);
    return true;
}

const SpriteMeta* SpriteAtlasManager::FindSprite(const std::string& spriteName) {
    auto git = spriteToGroup_.find(spriteName);
    if (git == spriteToGroup_.end()) {
        return nullptr;
    }
    const std::string& groupName = git->second;
    if (!EnsureGroupMounted(groupName)) {
        return nullptr;
    }
    auto& bundle = groups_[groupName];
    auto sit = bundle->sprites.find(spriteName);
    return sit != bundle->sprites.end() ? &sit->second : nullptr;
}

void SpriteAtlasManager::PrefetchGroupAsync(const std::string& groupName, size_t maxPages) {
    if (groupName.empty() || maxPages == 0 || !fs_ || !renderer_ || !decoder_) return;
    if (!EnsureGroupMounted(groupName)) return;
    auto git = groups_.find(groupName);
    if (git == groups_.end() || !git->second || !git->second->pack) return;
    GroupBundle& group = *git->second;
    size_t submitted = 0;
    for (size_t p = 0; p < group.pages.size() && submitted < maxPages; ++p) {
        const PageKey key{group.name, static_cast<uint16_t>(p)};
        if (loadedPages_.count(key) > 0) continue;
        if (IsPagePendingOrReady(key)) continue;
        const AtlasPageMeta& pm = group.pages[p];
        std::vector<uint8_t> compressedBytes;
        if (!group.pack->reader.ReadEntryBytes(pm.file, compressedBytes)) {
            FVM_LOGW("PrefetchGroupAsync: failed to read %s/%s", group.name.c_str(), pm.file.c_str());
            continue;
        }
        if (QueueDecodeJob(key, std::move(compressedBytes))) {
            ++submitted;
        }
    }
}

void SpriteAtlasManager::PrefetchSpriteAsync(const std::string& spriteName) {
    if (spriteName.empty() || !fs_ || !renderer_ || !decoder_) return;
    auto git = spriteToGroup_.find(spriteName);
    if (git == spriteToGroup_.end()) return;
    const std::string& groupName = git->second;
    if (!EnsureGroupMounted(groupName)) return;
    auto groupIt = groups_.find(groupName);
    if (groupIt == groups_.end() || !groupIt->second || !groupIt->second->pack) return;
    GroupBundle& group = *groupIt->second;
    auto sit = group.sprites.find(spriteName);
    if (sit == group.sprites.end() || sit->second.frames.empty()) return;
    for (const SpriteFrameMeta& fm : sit->second.frames) {
        if (fm.w == 0 || fm.h == 0 || fm.page >= group.pages.size()) continue;
        const PageKey key{group.name, fm.page};
        if (loadedPages_.count(key) > 0) continue;
        if (IsPagePendingOrReady(key)) continue;
        std::vector<uint8_t> compressedBytes;
        if (!group.pack->reader.ReadEntryBytes(group.pages[fm.page].file, compressedBytes)) {
            continue;
        }
        QueueDecodeJob(key, std::move(compressedBytes));
    }
}

void SpriteAtlasManager::BeginFrame() {
    ++currentFrameId_;
    PumpAsyncUploads(3);
    if (currentVramBytes_ > maxVramBytes_) {
        EvictToBudget();
    }
}

SpriteAtlasManager::LoadedPage* SpriteAtlasManager::UploadDecodedPage(
    const PageKey& key, const DecodedImageRGBA8& decoded, bool fromAsync) {
    if (!renderer_ || decoded.width <= 0 || decoded.height <= 0 || decoded.pixels.empty()) {
        return nullptr;
    }
    auto existing = loadedPages_.find(key);
    if (existing != loadedPages_.end()) {
        existing->second.lastUsedSeq = ++useCounter_;
        existing->second.lastFrameId = currentFrameId_;
        return &existing->second;
    }
    const size_t vramBytes = static_cast<size_t>(decoded.width) * static_cast<size_t>(decoded.height) * 4u;
    if (currentVramBytes_ + vramBytes > maxVramBytes_) {
        EvictToBudget();
    }
    const TextureHandle tex = renderer_->CreateTextureRGBA8(
        decoded.width, decoded.height, decoded.pixels.data(), true);
    if (tex == kInvalidTexture) {
        return nullptr;
    }

    LoadedPage lp{};
    lp.tex = tex;
    lp.width = static_cast<uint16_t>(decoded.width);
    lp.height = static_cast<uint16_t>(decoded.height);
    lp.vramBytes = vramBytes;
    lp.lastUsedSeq = ++useCounter_;
    lp.lastFrameId = currentFrameId_;
    currentVramBytes_ += vramBytes;
    auto inserted = loadedPages_.emplace(key, lp);
    if (fromAsync) {
        ++asyncDecodedPages_;
    }

    const char* fileName = "?";
    auto git = groups_.find(key.group);
    if (git != groups_.end() && git->second && key.pageIndex < git->second->pages.size()) {
        fileName = git->second->pages[key.pageIndex].file.c_str();
    }
    FVM_LOGI("Decoded atlas %s/%s (%dx%d, %.1f MB, total=%.1f MB%s)",
             key.group.c_str(), fileName, decoded.width, decoded.height,
             static_cast<double>(vramBytes) / (1024.0 * 1024.0),
             static_cast<double>(currentVramBytes_) / (1024.0 * 1024.0),
             fromAsync ? ", async" : "");
    return &inserted.first->second;
}

void SpriteAtlasManager::PumpAsyncUploads(size_t maxUploads) {
    if (!async_ || !renderer_ || maxUploads == 0) return;
    size_t processed = 0;
    while (processed < maxUploads) {
        ReadyPageResult result{};
        bool hasResult = false;
        {
            std::lock_guard<std::mutex> lock(async_->mutex);
            if (!async_->readyQueue.empty()) {
                result = std::move(async_->readyQueue.front());
                async_->readyQueue.pop_front();
                async_->readyDecodedPages.erase(result.key);
                hasResult = true;
            }
        }
        if (!hasResult) break;
        ++processed;
        if (!result.ok) continue;
        if (loadedPages_.count(result.key) > 0) continue;
        UploadDecodedPage(result.key, result.image, true);
    }
}

SpriteAtlasManager::LoadedPage* SpriteAtlasManager::GetOrLoadPage(GroupBundle& group, uint16_t pageIndex) {
    if (pageIndex >= group.pages.size() || !renderer_ || !decoder_) {
        return nullptr;
    }
    const PageKey key{group.name, pageIndex};
    auto it = loadedPages_.find(key);
    if (it != loadedPages_.end()) {
        it->second.lastUsedSeq = ++useCounter_;
        it->second.lastFrameId = currentFrameId_;
        return &it->second;
    }

    // 1. Consume an already-completed async decode result first (zero duplicate decode).
    bool hasAsyncResult = false;
    ReadyPageResult asyncResult{};
    if (async_) {
        std::unique_lock<std::mutex> lock(async_->mutex);
        auto takeReady = [&]() -> bool {
            for (auto rit = async_->readyQueue.begin(); rit != async_->readyQueue.end(); ++rit) {
                if (rit->key == key) {
                    asyncResult = std::move(*rit);
                    async_->readyQueue.erase(rit);
                    async_->readyDecodedPages.erase(key);
                    return true;
                }
            }
            return false;
        };
        hasAsyncResult = takeReady();
        if (!hasAsyncResult) {
            auto flight = async_->inFlightPages.find(key);
            if (flight != async_->inFlightPages.end()) {
                async_->cv.wait(lock, [&]() {
                    return async_->inFlightPages.find(key) == async_->inFlightPages.end();
                });
                hasAsyncResult = takeReady();
            }
        }
    }
    if (hasAsyncResult) {
        if (asyncResult.ok) {
            LoadedPage* uploaded = UploadDecodedPage(key, asyncResult.image, true);
            if (uploaded) {
                return uploaded;
            }
        }
        // Failed async result or upload failure: fall through to synchronous fallback.
    }

    // 2. Synchronous decode fallback on first draw before prefetch completes.
    const AtlasPageMeta& pm = group.pages[pageIndex];
    std::vector<uint8_t> webpBytes;
    if (!group.pack->reader.ReadEntryBytes(pm.file, webpBytes)) {
        FVM_LOGE("Failed to read atlas page %s/%s", group.name.c_str(), pm.file.c_str());
        return nullptr;
    }

    DecodedImageRGBA8 decoded{};
    if (!decoder_(webpBytes.data(), webpBytes.size(), decoded) ||
        decoded.width <= 0 || decoded.height <= 0 || decoded.pixels.empty()) {
        FVM_LOGE("Failed to decode WebP page %s/%s", group.name.c_str(), pm.file.c_str());
        return nullptr;
    }

    return UploadDecodedPage(key, decoded, false);
}

void SpriteAtlasManager::EvictToBudget() {
    if (!renderer_) return;
    const size_t target = (maxVramBytes_ * 4u) / 5u;
    while (currentVramBytes_ > target && !loadedPages_.empty()) {
        auto oldest = loadedPages_.end();
        for (auto it = loadedPages_.begin(); it != loadedPages_.end(); ++it) {
            // Protect the active frame and the immediately preceding frame so a hot
            // working set that spans consecutive frames is never self-evicted and
            // synchronously re-decoded at the start of the next frame.
            if (it->second.lastFrameId + 1 >= currentFrameId_) {
                continue;
            }
            if (oldest == loadedPages_.end() || it->second.lastUsedSeq < oldest->second.lastUsedSeq) {
                oldest = it;
            }
        }
        if (oldest == loadedPages_.end()) {
            break; // All currently resident pages are pinned by the active frame
        }
        renderer_->DestroyTexture(oldest->second.tex);
        currentVramBytes_ = (currentVramBytes_ >= oldest->second.vramBytes)
                                ? (currentVramBytes_ - oldest->second.vramBytes)
                                : 0;
        loadedPages_.erase(oldest);
    }
}

void SpriteAtlasManager::ClearGpuCache() {
    WaitAllAsyncJobs();
    if (async_) {
        std::lock_guard<std::mutex> lock(async_->mutex);
        async_->readyQueue.clear();
        async_->readyDecodedPages.clear();
    }
    if (renderer_) {
        for (auto& kv : loadedPages_) {
            renderer_->DestroyTexture(kv.second.tex);
        }
    }
    loadedPages_.clear();
    currentVramBytes_ = 0;
}

void SpriteAtlasManager::EvictUnusedExcept(const std::string& keepGroupA, const std::string& keepGroupB) {
    if (!renderer_) return;
    for (auto it = loadedPages_.begin(); it != loadedPages_.end();) {
        if (it->first.group != keepGroupA && it->first.group != keepGroupB &&
            it->first.group != "UI" && it->first.group != "cards" &&
            it->first.group != "bullet" && it->first.group != "effects" &&
            it->first.group != "Default") {
            renderer_->DestroyTexture(it->second.tex);
            currentVramBytes_ = (currentVramBytes_ >= it->second.vramBytes)
                                    ? (currentVramBytes_ - it->second.vramBytes)
                                    : 0;
            it = loadedPages_.erase(it);
        } else {
            ++it;
        }
    }
}

bool SpriteAtlasManager::DrawSprite(
    const std::string& spriteName,
    int frameIndex,
    float x,
    float y,
    float scaleX,
    float scaleY,
    float rotationRad,
    ColorRGBA color,
    float depth,
    ShaderMode shader,
    float p0,
    float p1,
    float p2,
    float p3,
    float p4
) {
    if (!renderer_) return false;
    const SpriteMeta* sm = FindSprite(spriteName);
    if (!sm || sm->frames.empty()) return false;

    const int nFrames = static_cast<int>(sm->frames.size());
    const int idx = ((frameIndex % nFrames) + nFrames) % nFrames;
    const SpriteFrameMeta& fm = sm->frames[static_cast<size_t>(idx)];
    if (fm.w == 0 || fm.h == 0) {
        return true; // Intentionally blank transparent frame
    }

    auto git = groups_.find(sm->textureGroup);
    if (git == groups_.end()) return false;
    LoadedPage* page = GetOrLoadPage(*git->second, fm.page);
    if (!page || page->width == 0 || page->height == 0) return false;

    const float pw = static_cast<float>(page->width);
    const float ph = static_cast<float>(page->height);

    // Exact GameMaker draw_sprite_ext positioning with alpha-trim compensation:
    // Pivot inside trimmed quad: (originX - trimOffsetX) / fm.w
    const float quadW = static_cast<float>(fm.w) * std::abs(scaleX);
    const float quadH = static_cast<float>(fm.h) * std::abs(scaleY);

    float u0 = static_cast<float>(fm.x) / pw;
    float v0 = static_cast<float>(fm.y) / ph;
    float u1 = static_cast<float>(fm.x + fm.w) / pw;
    float v1 = static_cast<float>(fm.y + fm.h) / ph;

    float pivotX = static_cast<float>(sm->originX - fm.trimOffsetX) / static_cast<float>(fm.w);
    float pivotY = static_cast<float>(sm->originY - fm.trimOffsetY) / static_cast<float>(fm.h);

    if (scaleX < 0.0f) {
        std::swap(u0, u1);
        pivotX = 1.0f - pivotX;
    }
    if (scaleY < 0.0f) {
        std::swap(v0, v1);
        pivotY = 1.0f - pivotY;
    }

    SpriteDrawCmd cmd{};
    cmd.texture = page->tex;
    cmd.x = x;
    cmd.y = y;
    cmd.w = quadW;
    cmd.h = quadH;
    cmd.originX = pivotX;
    cmd.originY = pivotY;
    cmd.rotationRad = rotationRad;
    cmd.u0 = u0;
    cmd.v0 = v0;
    cmd.u1 = u1;
    cmd.v1 = v1;
    cmd.color = color;
    cmd.depth = depth;
    cmd.shader = shader;
    cmd.param0 = p0;
    cmd.param1 = p1;
    cmd.param2 = p2;
    cmd.param3 = p3;
    cmd.param4 = p4;
    renderer_->Submit(cmd);
    return true;
}

bool SpriteAtlasManager::DrawSpriteStretched(
    const std::string& spriteName,
    int frameIndex,
    float x,
    float y,
    float w,
    float h,
    ColorRGBA color,
    float depth,
    ShaderMode shader,
    float p0,
    float p1,
    float p2,
    float p3,
    float p4
) {
    if (!renderer_) return false;
    const SpriteMeta* sm = FindSprite(spriteName);
    if (!sm || sm->frames.empty() || sm->canvasWidth == 0 || sm->canvasHeight == 0) return false;

    const int nFrames = static_cast<int>(sm->frames.size());
    const int idx = ((frameIndex % nFrames) + nFrames) % nFrames;
    const SpriteFrameMeta& fm = sm->frames[static_cast<size_t>(idx)];
    if (fm.w == 0 || fm.h == 0) return true;

    auto git = groups_.find(sm->textureGroup);
    if (git == groups_.end()) return false;
    LoadedPage* page = GetOrLoadPage(*git->second, fm.page);
    if (!page || page->width == 0 || page->height == 0) return false;

    const float sx = w / static_cast<float>(sm->canvasWidth);
    const float sy = h / static_cast<float>(sm->canvasHeight);
    const float pw = static_cast<float>(page->width);
    const float ph = static_cast<float>(page->height);

    SpriteDrawCmd cmd{};
    cmd.texture = page->tex;
    cmd.x = x + static_cast<float>(fm.trimOffsetX) * sx;
    cmd.y = y + static_cast<float>(fm.trimOffsetY) * sy;
    cmd.w = static_cast<float>(fm.w) * sx;
    cmd.h = static_cast<float>(fm.h) * sy;
    cmd.originX = 0.0f;
    cmd.originY = 0.0f;
    cmd.u0 = static_cast<float>(fm.x) / pw;
    cmd.v0 = static_cast<float>(fm.y) / ph;
    cmd.u1 = static_cast<float>(fm.x + fm.w) / pw;
    cmd.v1 = static_cast<float>(fm.y + fm.h) / ph;
    cmd.color = color;
    cmd.depth = depth;
    cmd.shader = shader;
    cmd.param0 = p0;
    cmd.param1 = p1;
    cmd.param2 = p2;
    cmd.param3 = p3;
    cmd.param4 = p4;
    renderer_->Submit(cmd);
    return true;
}

} // namespace fvm
