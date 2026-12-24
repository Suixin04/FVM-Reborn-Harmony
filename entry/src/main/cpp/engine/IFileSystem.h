#pragma once

#include "engine/AssetPack.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fvm {

struct DecodedImageRGBA8 {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // tight RGBA8888 (width * height * 4 bytes)
};

// Decodes WebP / PNG bytes into tight RGBA8888 pixels.
// On HarmonyOS, backed by native OH_ImageSourceNative + OH_PixelmapNative.
using ImageDecodeFn = std::function<bool(const uint8_t* bytes, size_t size, DecodedImageRGBA8& out)>;

// Platform-agnostic rawfile & writable save-directory abstraction.
class IFileSystem {
public:
    virtual ~IFileSystem() = default;

    // Read a file relative to entry/src/main/resources/rawfile/ (e.g. "data/cards.json")
    virtual bool ReadRawFile(const std::string& relPath, std::vector<uint8_t>& out) const = 0;

    // Open a FVMPAK01 container relative to rawfile/ (zero-copy fd on OHOS, POSIX file on host)
    // Caller must keep the returned handle alive while reading.
    struct MountedPack {
        AssetPackReader reader;
        std::function<void()> cleanup;
        ~MountedPack() {
            reader.Close();
            if (cleanup) cleanup();
        }
    };
    virtual std::unique_ptr<MountedPack> OpenAssetPack(const std::string& relPath) const = 0;

    // Writable persistent directory (filesDir on OHOS, temp dir on host tests)
    virtual std::string GetWritableDir() const = 0;
};

} // namespace fvm
