#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

// Binary FVMPAK01 container format (shared between tools/port_pipeline & C++ runtime)
// Header (32 bytes, little-endian):
//   char     magic[8]    = "FVMPAK01"
//   uint32_t version     = 1
//   uint32_t entryCount
//   uint64_t indexOffset
//   uint64_t reserved    = 0
// Payload bytes (8-byte aligned blobs)
// Index entries (repeated entryCount times at indexOffset):
//   uint16_t nameLen
//   uint16_t flags       (0=raw, 1=webp_atlas, 2=json, 3=ogg, 4=astc_4x4)
//   uint64_t offset
//   uint32_t size
//   uint16_t width
//   uint16_t height
//   char     name[nameLen] (UTF-8, not NUL-terminated)

inline constexpr uint32_t kFvmPakVersion = 1;
inline constexpr const char kFvmPakMagic[8] = {'F', 'V', 'M', 'P', 'A', 'K', '0', '1'};

enum class AssetEntryFlags : uint16_t {
    Raw = 0,
    WebpAtlas = 1,
    Json = 2,
    OggAudio = 3,
    Astc4x4 = 4,
};

struct AssetPackEntry {
    std::string name;
    AssetEntryFlags flags = AssetEntryFlags::Raw;
    uint64_t offset = 0;
    uint32_t size = 0;
    uint16_t width = 0;
    uint16_t height = 0;
};

struct SpriteFrameMeta {
    uint16_t page = 0;
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t w = 0;
    uint16_t h = 0;
    int16_t trimOffsetX = 0;
    int16_t trimOffsetY = 0;
};

struct SpriteMeta {
    std::string name;
    std::string textureGroup;
    uint16_t canvasWidth = 0;
    uint16_t canvasHeight = 0;
    int16_t originX = 0;
    int16_t originY = 0;
    float fps = 30.0f;
    int16_t bboxLeft = 0;
    int16_t bboxTop = 0;
    int16_t bboxRight = 0;
    int16_t bboxBottom = 0;
    std::vector<SpriteFrameMeta> frames;
};

class AssetPackReader {
public:
    AssetPackReader() = default;
    ~AssetPackReader();

    AssetPackReader(const AssetPackReader&) = delete;
    AssetPackReader& operator=(const AssetPackReader&) = delete;

    // Open from filesystem path (works on macOS host & OHOS sandbox)
    bool OpenFile(const std::string& path);

    // Open from an existing file descriptor + baseOffset (for OH_ResourceManager_GetRawFileDescriptor64)
    bool OpenFileDescriptor(int fd, uint64_t baseOffset, uint64_t totalLength, bool takeOwnership = false);

    // Open from an in-memory buffer (for small packs or unit tests)
    bool OpenMemory(std::vector<uint8_t> buffer);

    void Close();
    bool IsOpen() const { return isOpen_; }

    size_t GetEntryCount() const { return entries_.size(); }
    const AssetPackEntry* FindEntry(const std::string& name) const;
    std::vector<std::string> ListEntries() const;
    bool ReadEntryBytes(const std::string& name, std::vector<uint8_t>& out) const;

private:
    bool ReadRange(uint64_t relOffset, void* dst, size_t size) const;
    bool ParseHeaderAndIndex();

    bool isOpen_ = false;
    int fd_ = -1;
    bool ownsFd_ = false;
    uint64_t baseOffset_ = 0;
    uint64_t totalLength_ = 0;
    std::vector<uint8_t> memoryBuffer_;

    std::unordered_map<std::string, AssetPackEntry> entries_;
};

} // namespace fvm
