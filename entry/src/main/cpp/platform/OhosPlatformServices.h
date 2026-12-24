#pragma once

#include "engine/IFileSystem.h"

#include <rawfile/raw_file_manager.h>
#include <string>

namespace fvm {

class OhosFileSystem final : public IFileSystem {
public:
    OhosFileSystem(NativeResourceManager* resMgr, std::string writableDir);

    bool ReadRawFile(const std::string& relPath, std::vector<uint8_t>& out) const override;
    std::unique_ptr<MountedPack> OpenAssetPack(const std::string& relPath) const override;
    std::string GetWritableDir() const override { return writableDir_; }

private:
    NativeResourceManager* resMgr_ = nullptr;
    std::string writableDir_;
};

// Native HarmonyOS ImageKit WebP/PNG decoder -> tight RGBA8888 pixels
bool OhosDecodeImageRGBA8(const uint8_t* bytes, size_t size, DecodedImageRGBA8& out);

} // namespace fvm
