#pragma once

#include "engine/AssetPack.h"
#include "engine/IFileSystem.h"
#include "engine/RenderBackend.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

struct AtlasPageMeta {
    std::string file;
    uint16_t width = 0;
    uint16_t height = 0;
};

// Lazy, LRU-bounded sprite atlas manager across all 14 FVMPAK01 texture groups.
// Only decodes individual WebP pages on first draw and evicts cold pages when
// GPU VRAM exceeds maxVramBytes (default 220 MB, safe on 4 GB RAM devices/emulators).
class SpriteAtlasManager {
public:
    SpriteAtlasManager(IFileSystem* fs, IRenderBackend* renderer, ImageDecodeFn decoder);
    ~SpriteAtlasManager();

    // Load sprite_to_group map from "data/manifest.json"
    bool Initialize();

    void SetMaxVramBytes(size_t bytes) { maxVramBytes_ = bytes; }
    size_t GetCurrentVramBytes() const { return currentVramBytes_; }
    size_t GetLoadedPageCount() const { return loadedPages_.size(); }
    size_t GetAsyncDecodedPageCount() const { return asyncDecodedPages_; }

    // Queue background WebP page decoding (FFRT on OHOS, 2 worker threads in host builds).
    void PrefetchGroupAsync(const std::string& groupName, size_t maxPages = 4);
    void PrefetchSpriteAsync(const std::string& spriteName);
    void WaitAllAsyncJobs();

    // Call once at the start of each render frame so LRU eviction never deletes textures queued in the active frame.
    void BeginFrame();

    // Ensure group metadata is parsed (does NOT decode WebP pages)
    bool EnsureGroupMounted(const std::string& groupName);

    // Lookup sprite metadata across any of the 14 texture groups
    const SpriteMeta* FindSprite(const std::string& spriteName);

    // Draw a sprite with exact GameMaker origin, alpha-trim offset, scale, rotation, tint, depth & shader.
    // Returns false if sprite is missing or page failed to decode.
    bool DrawSprite(
        const std::string& spriteName,
        int frameIndex,
        float x,
        float y,
        float scaleX = 1.0f,
        float scaleY = 1.0f,
        float rotationRad = 0.0f,
        ColorRGBA color = ColorRGBA::White(),
        float depth = 0.0f,
        ShaderMode shader = ShaderMode::Normal,
        float p0 = 0.0f,
        float p1 = 0.0f,
        float p2 = 0.0f,
        float p3 = 0.0f,
        float p4 = 0.0f
    );

    // Draw a sprite stretched to fit an exact logical rectangle (top-left x, y, w, h)
    bool DrawSpriteStretched(
        const std::string& spriteName,
        int frameIndex,
        float x,
        float y,
        float w,
        float h,
        ColorRGBA color = ColorRGBA::White(),
        float depth = 0.0f,
        ShaderMode shader = ShaderMode::Normal,
        float p0 = 0.0f,
        float p1 = 0.0f,
        float p2 = 0.0f,
        float p3 = 0.0f,
        float p4 = 0.0f
    );

    // Release all decoded GPU textures (e.g. on GL context destroy or critical memory warning)
    void ClearGpuCache();
    void EvictUnusedExcept(const std::string& keepGroupA = "", const std::string& keepGroupB = "");

private:
    struct GroupBundle {
        std::string name;
        std::unique_ptr<IFileSystem::MountedPack> pack;
        std::vector<AtlasPageMeta> pages;
        std::unordered_map<std::string, SpriteMeta> sprites;
    };

    struct PageKey {
        std::string group;
        uint16_t pageIndex = 0;
        bool operator==(const PageKey& o) const {
            return pageIndex == o.pageIndex && group == o.group;
        }
    };
    struct PageKeyHash {
        size_t operator()(const PageKey& k) const {
            return std::hash<std::string>{}(k.group) ^ (static_cast<size_t>(k.pageIndex) << 1);
        }
    };
    struct LoadedPage {
        TextureHandle tex = kInvalidTexture;
        uint16_t width = 0;
        uint16_t height = 0;
        size_t vramBytes = 0;
        uint64_t lastUsedSeq = 0;
        uint64_t lastFrameId = 0;
    };
    struct ReadyPageResult {
        PageKey key;
        DecodedImageRGBA8 image;
        bool ok = false;
    };
    struct DecodeJob {
        PageKey key;
        std::vector<uint8_t> compressedBytes;
    };
    struct AsyncState;
    struct DecodeJobContext;

    LoadedPage* GetOrLoadPage(GroupBundle& group, uint16_t pageIndex);
    LoadedPage* UploadDecodedPage(const PageKey& key, const DecodedImageRGBA8& decoded, bool fromAsync);
    void PumpAsyncUploads(size_t maxUploads);
    void EvictToBudget();
    bool IsPagePendingOrReady(const PageKey& key) const;
    bool QueueDecodeJob(const PageKey& key, std::vector<uint8_t> compressedBytes);
    static void DecodeAndPublish(std::shared_ptr<AsyncState> state, PageKey key,
                                 std::vector<uint8_t> compressedBytes);
    static void FfrtDecodeEntry(void* arg);

    IFileSystem* fs_ = nullptr;
    IRenderBackend* renderer_ = nullptr;
    ImageDecodeFn decoder_;
    std::shared_ptr<AsyncState> async_;
    size_t asyncDecodedPages_ = 0;

    std::unordered_map<std::string, std::string> spriteToGroup_;
    std::unordered_map<std::string, std::unique_ptr<GroupBundle>> groups_;
    std::unordered_map<PageKey, LoadedPage, PageKeyHash> loadedPages_;

    size_t maxVramBytes_ = 360u * 1024u * 1024u; // 360 MB default LRU ceiling
    size_t currentVramBytes_ = 0;
    uint64_t useCounter_ = 0;
    uint64_t currentFrameId_ = 1;
};

} // namespace fvm
