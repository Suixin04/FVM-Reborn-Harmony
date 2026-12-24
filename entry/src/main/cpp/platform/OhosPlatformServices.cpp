#include "platform/OhosPlatformServices.h"
#include "platform/OhosLog.h"

#include <cstring>
#include <multimedia/image_framework/image/image_source_native.h>
#include <multimedia/image_framework/image/pixelmap_native.h>
#include <rawfile/raw_file.h>

namespace fvm {

OhosFileSystem::OhosFileSystem(NativeResourceManager* resMgr, std::string writableDir)
    : resMgr_(resMgr), writableDir_(std::move(writableDir)) {}

bool OhosFileSystem::ReadRawFile(const std::string& relPath, std::vector<uint8_t>& out) const {
    if (!resMgr_ || relPath.empty()) return false;
    RawFile64* rf = OH_ResourceManager_OpenRawFile64(resMgr_, relPath.c_str());
    if (!rf) {
        return false;
    }
    const int64_t sz = OH_ResourceManager_GetRawFileSize64(rf);
    if (sz < 0) {
        OH_ResourceManager_CloseRawFile64(rf);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        const int64_t got = OH_ResourceManager_ReadRawFile64(rf, out.data(), sz);
        OH_ResourceManager_CloseRawFile64(rf);
        if (got != sz) {
            out.clear();
            return false;
        }
    } else {
        OH_ResourceManager_CloseRawFile64(rf);
    }
    return true;
}

std::unique_ptr<IFileSystem::MountedPack> OhosFileSystem::OpenAssetPack(const std::string& relPath) const {
    if (!resMgr_ || relPath.empty()) return nullptr;
    RawFile64* rf = OH_ResourceManager_OpenRawFile64(resMgr_, relPath.c_str());
    if (!rf) {
        FVM_LOGW("OhosFileSystem::OpenAssetPack cannot open %s", relPath.c_str());
        return nullptr;
    }

    auto mounted = std::make_unique<MountedPack>();
    auto descPtr = std::make_shared<RawFileDescriptor64>();
    if (OH_ResourceManager_GetRawFileDescriptor64(rf, descPtr.get()) &&
        descPtr->fd >= 0 && descPtr->length > 0) {
        OH_ResourceManager_CloseRawFile64(rf);
        if (mounted->reader.OpenFileDescriptor(
                descPtr->fd,
                static_cast<uint64_t>(descPtr->start),
                static_cast<uint64_t>(descPtr->length),
                false)) {
            mounted->cleanup = [descPtr]() {
                OH_ResourceManager_ReleaseRawFileDescriptor64(descPtr.get());
            };
            return mounted;
        }
        OH_ResourceManager_ReleaseRawFileDescriptor64(descPtr.get());
        return nullptr;
    }

    // Fallback: read entire pack into memory if rawfile entry was compressed
    const int64_t sz = OH_ResourceManager_GetRawFileSize64(rf);
    if (sz <= 0) {
        OH_ResourceManager_CloseRawFile64(rf);
        return nullptr;
    }
    std::vector<uint8_t> mem(static_cast<size_t>(sz));
    const int64_t got = OH_ResourceManager_ReadRawFile64(rf, mem.data(), sz);
    OH_ResourceManager_CloseRawFile64(rf);
    if (got != sz || !mounted->reader.OpenMemory(std::move(mem))) {
        return nullptr;
    }
    return mounted;
}

bool OhosDecodeImageRGBA8(const uint8_t* bytes, size_t size, DecodedImageRGBA8& out) {
    out = DecodedImageRGBA8{};
    if (!bytes || size == 0) return false;

    OH_ImageSourceNative* src = nullptr;
    Image_ErrorCode rc = OH_ImageSourceNative_CreateFromData(
        const_cast<uint8_t*>(bytes), size, &src);
    if (rc != IMAGE_SUCCESS || !src) {
        FVM_LOGE("OH_ImageSourceNative_CreateFromData failed: %d", static_cast<int>(rc));
        return false;
    }

    OH_DecodingOptions* opts = nullptr;
    OH_DecodingOptions_Create(&opts);
    if (opts) {
        OH_DecodingOptions_SetPixelFormat(opts, PIXEL_FORMAT_RGBA_8888);
    }

    OH_PixelmapNative* pixelmap = nullptr;
    rc = OH_ImageSourceNative_CreatePixelmap(src, opts, &pixelmap);
    if (opts) OH_DecodingOptions_Release(opts);
    OH_ImageSourceNative_Release(src);

    if (rc != IMAGE_SUCCESS || !pixelmap) {
        FVM_LOGE("OH_ImageSourceNative_CreatePixelmap failed: %d", static_cast<int>(rc));
        return false;
    }

    OH_Pixelmap_ImageInfo* info = nullptr;
    OH_PixelmapImageInfo_Create(&info);
    uint32_t w = 0, h = 0, rowStride = 0;
    if (info && OH_PixelmapNative_GetImageInfo(pixelmap, info) == IMAGE_SUCCESS) {
        OH_PixelmapImageInfo_GetWidth(info, &w);
        OH_PixelmapImageInfo_GetHeight(info, &h);
        OH_PixelmapImageInfo_GetRowStride(info, &rowStride);
    }
    if (info) OH_PixelmapImageInfo_Release(info);

    if (w == 0 || h == 0) {
        OH_PixelmapNative_Release(pixelmap);
        return false;
    }

    void* addr = nullptr;
    if (OH_PixelmapNative_AccessPixels(pixelmap, &addr) != IMAGE_SUCCESS || !addr) {
        OH_PixelmapNative_Release(pixelmap);
        return false;
    }

    const size_t tightRow = static_cast<size_t>(w) * 4u;
    const size_t srcStride = rowStride >= tightRow ? static_cast<size_t>(rowStride) : tightRow;
    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.pixels.resize(tightRow * static_cast<size_t>(h));

    const uint8_t* srcPtr = static_cast<const uint8_t*>(addr);
    if (srcStride == tightRow) {
        std::memcpy(out.pixels.data(), srcPtr, out.pixels.size());
    } else {
        for (uint32_t y = 0; y < h; ++y) {
            std::memcpy(out.pixels.data() + static_cast<size_t>(y) * tightRow,
                        srcPtr + static_cast<size_t>(y) * srcStride,
                        tightRow);
        }
    }

    OH_PixelmapNative_UnaccessPixels(pixelmap);
    OH_PixelmapNative_Release(pixelmap);
    return true;
}

} // namespace fvm
