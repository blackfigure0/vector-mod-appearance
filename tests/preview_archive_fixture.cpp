#include "wardrobe_assets.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::cerr << "Usage: preview_archive_fixture GAME ASSET_DIRECTORY\n";
        return 1;
    }
    try {
        const auto assets = wardrobe::read_game_assets(argv[1]);
        const std::filesystem::path directory = argv[2];
        std::filesystem::create_directories(directory);
        for (size_t index = 0; index < assets.size(); ++index) {
            const auto name = wardrobe::resources[index].name;
            const auto& bytes = assets[index];
            std::ofstream output(directory / name, std::ios::binary);
            output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            output.close();
            if (!output) {
                throw std::runtime_error("Cannot write wardrobe fixture asset: " + std::string(name));
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}