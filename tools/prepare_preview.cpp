#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "wardrobe_assets.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

void save(const std::filesystem::path& output, const wardrobe::Bytes& data) {
    const auto absolute = std::filesystem::absolute(output);
    const auto directory = absolute.parent_path();
    std::filesystem::create_directories(directory);
    wchar_t name[MAX_PATH]{};
    if (!GetTempFileNameW(directory.c_str(), L"vap", 0, name)) {
        throw std::runtime_error("Cannot create a temporary preview file");
    }
    struct Temporary {
        const wchar_t* path;
        ~Temporary() { DeleteFileW(path); }
    } temporary{name};
    std::ofstream stream(std::filesystem::path(name), std::ios::binary);
    stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    stream.close();
    if (!stream || !MoveFileExW(name, absolute.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("Cannot publish preview.bin");
    }
}

}

int wmain(int argc, wchar_t** argv) {
    if ((argc != 3 && argc != 5) || std::wstring_view(argv[1]) != L"--game"
        || (argc == 5 && std::wstring_view(argv[3]) != L"--output")) {
        std::cerr << "Usage: appearance-prepare-preview --game PATH [--output FILE]\n";
        return 1;
    }
    const std::filesystem::path output = argc == 5 ? argv[4] : L"resources/preview.bin";
    try {
        const auto assets = wardrobe::read_game_assets(argv[2]);
        save(output, wardrobe::encode_preview(assets));
        std::wcout << output.native() << L'\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}