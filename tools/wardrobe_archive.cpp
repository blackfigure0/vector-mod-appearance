#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

#include "wardrobe_assets.hpp"

#include <LzmaDec.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>

namespace wardrobe {
namespace {

constexpr size_t archive_limit = 64 * 1024 * 1024;
constexpr size_t asset_limit = 128 * 1024;

class Reader {
public:
    explicit Reader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

    std::span<const uint8_t> take(size_t size) {
        if (size > bytes_.size() - offset_) {
            throw std::runtime_error("Truncated Vector resource archive");
        }
        const auto value = bytes_.subspan(offset_, size);
        offset_ += size;
        return value;
    }

    uint64_t number(size_t width) {
        uint64_t value = 0;
        unsigned shift = 0;
        for (const auto byte : take(width)) {
            value |= static_cast<uint64_t>(byte) << shift;
            shift += 8;
        }
        return value;
    }

    std::string_view name() {
        const auto window = bytes_.subspan(offset_, std::min(size_t{1024}, bytes_.size() - offset_));
        const auto end = std::ranges::find(window, 0);
        if (end == window.end()) {
            throw std::runtime_error("Unterminated Vector resource name");
        }
        const std::string_view value(reinterpret_cast<const char*>(window.data()), end - window.begin());
        take(value.size() + 1);
        return value;
    }

    [[nodiscard]] size_t offset() const noexcept { return offset_; }

private:
    std::span<const uint8_t> bytes_;
    size_t offset_ = 0;
};

struct Record {
    size_t offset;
    size_t size;
    size_t other_size;
    uint32_t codec;
};

Bytes read_archive(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > archive_limit) {
        throw std::runtime_error("Missing or oversized Vector resource archive: " + path.filename().string());
    }
    Bytes bytes(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw std::runtime_error("Could not read the Vector resource archive");
    }
    return bytes;
}

Bytes unpack(std::span<const uint8_t> source, size_t size) {
    Reader header(source);
    const auto properties = header.take(LZMA_PROPS_SIZE);
    const auto decoded = header.number(8);
    CLzmaProps format{};
    if (LzmaProps_Decode(&format, properties.data(), LZMA_PROPS_SIZE) != SZ_OK
        || format.dicSize > archive_limit || size > asset_limit || decoded != size) {
        throw std::runtime_error("Invalid Vector LZMA member");
    }

    static constexpr ISzAlloc allocator{
        [](ISzAllocPtr, size_t bytes) -> void* { return std::malloc(bytes); },
        [](ISzAllocPtr, void* address) { std::free(address); }
    };
    const auto packed = source.subspan(header.offset());
    Bytes bytes(size);
    auto read_size = packed.size();
    auto decoded_size = bytes.size();
    ELzmaStatus status{};
    const auto result = LzmaDecode(bytes.data(), &decoded_size, packed.data(), &read_size,
                                  properties.data(), LZMA_PROPS_SIZE, LZMA_FINISH_END, &status, &allocator);
    if (result != SZ_OK || decoded_size != size || status != LZMA_STATUS_FINISHED_WITH_MARK) {
        throw std::runtime_error("Could not decode a Vector resource");
    }
    return bytes;
}

void read_members(const std::filesystem::path& path, size_t first, size_t last, Assets& assets) {
    const auto data = read_archive(path);
    Reader directory(data);
    if (directory.number(4) != 0x5a525444) {
        throw std::runtime_error("Invalid Vector archive signature");
    }
    const auto count = directory.number(2);
    directory.take(3);
    std::vector<std::string_view> names;
    for (size_t index = 0; index < count; ++index) {
        names.push_back(directory.name());
    }
    for (size_t index = 0; index < count; ++index) {
        while (directory.number(2) != 0xffff) {
        }
    }
    if (directory.number(2) != 1 || directory.number(2) != count) {
        throw std::runtime_error("Invalid Vector archive index");
    }
    std::vector<Record> records;
    for (size_t index = 0; index < count; ++index) {
        records.push_back({static_cast<size_t>(directory.number(4)), static_cast<size_t>(directory.number(4)),
                           static_cast<size_t>(directory.number(4)), static_cast<uint32_t>(directory.number(4))});
    }
    const std::span<const uint8_t> bytes(data);
    for (size_t index = first; index != last; ++index) {
        const auto name = resources[index].name;
        const auto found = std::ranges::find(names, name);
        if (found == names.end() || std::find(found + 1, names.end(), name) != names.end()) {
            throw std::runtime_error("Missing or duplicate Vector resource: " + std::string(name));
        }
        const auto item = static_cast<size_t>(found - names.begin());
        const auto& record = records[item];
        const auto end = item + 1 < records.size() ? records[item + 1].offset : data.size();
        if (record.codec != 0x200 || record.size != record.other_size
            || record.offset < directory.offset() || record.offset >= end || end > data.size()) {
            throw std::runtime_error("Invalid Vector archive entry: " + std::string(name));
        }
        assets[index] = unpack(bytes.subspan(record.offset, end - record.offset), record.size);
    }
}

std::string sha256(Bytes& data) {
    BCRYPT_ALG_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&hash, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        throw std::runtime_error("Cannot open SHA-256");
    }
    std::array<uint8_t, 32> digest{};
    const auto status = BCryptHash(hash, nullptr, 0, data.data(), static_cast<ULONG>(data.size()),
                                   digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(hash, 0);
    if (status < 0) {
        throw std::runtime_error("Cannot calculate SHA-256");
    }
    constexpr std::string_view digits = "0123456789abcdef";
    std::string hex;
    for (const auto byte : digest) {
        hex.push_back(digits[byte >> 4]);
        hex.push_back(digits[byte & 15]);
    }
    return hex;
}

}

Assets read_game_assets(const std::filesystem::path& installation) {
    const auto directory = std::filesystem::is_regular_file(installation) ? installation.parent_path() : installation;
    Assets assets{};
    read_members(directory / "level_xml.dz", 0, resources.size() - 1, assets);
    read_members(directory / "animations.dz", resources.size() - 1, resources.size(), assets);
    for (size_t index = 0; index < resources.size(); ++index) {
        if (sha256(assets[index]) != resources[index].digest) {
            throw std::runtime_error("Unsupported Vector wardrobe resource: " + std::string(resources[index].name));
        }
    }
    return assets;
}

}