#include "engine/AssetPack.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

// Phase 2 frozen implementation of the FVMPAK01 container reader.
// -fno-exceptions compatible: no throw/try/catch, only C++17 stdlib + POSIX.
// All file reads use pread() so the shared fd offset is never mutated, making
// concurrent ReadEntryBytes() calls from multiple threads safe.

namespace fvm {

namespace {

constexpr uint64_t kHeaderSize = 32;
// Fixed portion of one index entry: nameLen(2) flags(2) offset(8) size(4) w(2) h(2).
constexpr uint64_t kIndexEntryFixedSize = 20;
// Hard cap so a corrupt entryCount can never trigger a huge allocation.
constexpr uint32_t kMaxEntries = 1u << 20;

uint16_t LoadLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
uint32_t LoadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t LoadLE64(const uint8_t* p) {
    return static_cast<uint64_t>(LoadLE32(p)) | (static_cast<uint64_t>(LoadLE32(p + 4)) << 32);
}

} // namespace

AssetPackReader::~AssetPackReader() {
    Close();
}

void AssetPackReader::Close() {
    if (ownsFd_ && fd_ >= 0) {
        ::close(fd_);
    }
    fd_ = -1;
    ownsFd_ = false;
    baseOffset_ = 0;
    totalLength_ = 0;
    memoryBuffer_.clear();
    memoryBuffer_.shrink_to_fit();
    entries_.clear();
    isOpen_ = false;
}

bool AssetPackReader::ReadRange(uint64_t relOffset, void* dst, size_t size) const {
    if (size == 0) {
        return true;
    }
    if (dst == nullptr) {
        return false;
    }
    // Overflow guard: relOffset + size must not wrap and must stay in bounds.
    if (relOffset > totalLength_ || size > totalLength_ - relOffset) {
        return false;
    }
    if (fd_ < 0) {
        // In-memory backing.
        if (relOffset > memoryBuffer_.size() || size > memoryBuffer_.size() - relOffset) {
            return false;
        }
        std::memcpy(dst, memoryBuffer_.data() + relOffset, size);
        return true;
    }
    // pread does not advance the fd offset -> thread safe.
    const uint64_t absOffset = baseOffset_ + relOffset;
    if (absOffset < baseOffset_) { // overflow
        return false;
    }
    uint8_t* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    while (done < size) {
        const ssize_t n = ::pread(fd_, out + done, size - done,
                                  static_cast<off_t>(absOffset + done));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) { // unexpected EOF
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

bool AssetPackReader::ParseHeaderAndIndex() {
    if (totalLength_ < kHeaderSize) {
        return false;
    }
    uint8_t header[kHeaderSize];
    if (!ReadRange(0, header, kHeaderSize)) {
        return false;
    }
    if (std::memcmp(header, kFvmPakMagic, 8) != 0) {
        return false;
    }
    const uint32_t version = LoadLE32(header + 8);
    if (version != kFvmPakVersion) {
        return false;
    }
    const uint32_t entryCount = LoadLE32(header + 12);
    const uint64_t indexOffset = LoadLE64(header + 16);
    // reserved (header+24) is ignored.

    if (entryCount > kMaxEntries) {
        return false;
    }
    if (indexOffset < kHeaderSize || indexOffset > totalLength_) {
        return false;
    }
    // Every entry needs at least its fixed-size record; reject impossible counts.
    const uint64_t indexBytes = totalLength_ - indexOffset;
    if (static_cast<uint64_t>(entryCount) > indexBytes / kIndexEntryFixedSize) {
        return false;
    }

    std::unordered_map<std::string, AssetPackEntry> parsed;
    parsed.reserve(entryCount);
    uint64_t cursor = indexOffset;
    for (uint32_t i = 0; i < entryCount; ++i) {
        uint8_t fixed[kIndexEntryFixedSize];
        if (cursor > totalLength_ || kIndexEntryFixedSize > totalLength_ - cursor) {
            return false;
        }
        if (!ReadRange(cursor, fixed, kIndexEntryFixedSize)) {
            return false;
        }
        cursor += kIndexEntryFixedSize;

        const uint16_t nameLen = LoadLE16(fixed + 0);
        const uint16_t flags = LoadLE16(fixed + 2);
        const uint64_t offset = LoadLE64(fixed + 4);
        const uint32_t size = LoadLE32(fixed + 12);
        const uint16_t width = LoadLE16(fixed + 16);
        const uint16_t height = LoadLE16(fixed + 18);

        if (nameLen > totalLength_ - cursor) {
            return false;
        }
        std::string name;
        name.resize(nameLen);
        if (nameLen > 0) {
            if (!ReadRange(cursor, &name[0], nameLen)) {
                return false;
            }
            cursor += nameLen;
        }
        if (name.empty()) {
            return false;
        }
        // Payload bounds + overflow protection.
        if (offset < kHeaderSize || offset > totalLength_) {
            return false;
        }
        if (static_cast<uint64_t>(size) > totalLength_ - offset) {
            return false;
        }
        if (flags > static_cast<uint16_t>(AssetEntryFlags::Astc4x4)) {
            return false;
        }
        if (parsed.count(name) > 0) { // duplicate names are invalid
            return false;
        }
        AssetPackEntry e;
        e.name = name;
        e.flags = static_cast<AssetEntryFlags>(flags);
        e.offset = offset;
        e.size = size;
        e.width = width;
        e.height = height;
        parsed.emplace(std::move(name), std::move(e));
    }

    entries_ = std::move(parsed);
    return true;
}

bool AssetPackReader::OpenFile(const std::string& path) {
    Close();
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size < 0) {
        ::close(fd);
        return false;
    }
    fd_ = fd;
    ownsFd_ = true;
    baseOffset_ = 0;
    totalLength_ = static_cast<uint64_t>(st.st_size);
    if (!ParseHeaderAndIndex()) {
        Close();
        return false;
    }
    isOpen_ = true;
    return true;
}

bool AssetPackReader::OpenFileDescriptor(int fd, uint64_t baseOffset, uint64_t totalLength,
                                         bool takeOwnership) {
    Close();
    if (fd < 0) {
        return false;
    }
    fd_ = fd;
    ownsFd_ = takeOwnership;
    baseOffset_ = baseOffset;
    totalLength_ = totalLength;
    if (!ParseHeaderAndIndex()) {
        // Do not close a borrowed fd on failure.
        if (!ownsFd_) {
            fd_ = -1;
        }
        Close();
        return false;
    }
    isOpen_ = true;
    return true;
}

bool AssetPackReader::OpenMemory(std::vector<uint8_t> buffer) {
    Close();
    memoryBuffer_ = std::move(buffer);
    totalLength_ = memoryBuffer_.size();
    fd_ = -1;
    ownsFd_ = false;
    baseOffset_ = 0;
    if (!ParseHeaderAndIndex()) {
        Close();
        return false;
    }
    isOpen_ = true;
    return true;
}

const AssetPackEntry* AssetPackReader::FindEntry(const std::string& name) const {
    auto it = entries_.find(name);
    return it != entries_.end() ? &it->second : nullptr;
}

std::vector<std::string> AssetPackReader::ListEntries() const {
    std::vector<std::string> names;
    names.reserve(entries_.size());
    for (const auto& kv : entries_) {
        names.push_back(kv.first);
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool AssetPackReader::ReadEntryBytes(const std::string& name, std::vector<uint8_t>& out) const {
    const AssetPackEntry* e = FindEntry(name);
    if (e == nullptr) {
        return false;
    }
    out.clear();
    out.resize(e->size);
    if (e->size == 0) {
        return true;
    }
    if (!ReadRange(e->offset, out.data(), e->size)) {
        out.clear();
        return false;
    }
    return true;
}

} // namespace fvm