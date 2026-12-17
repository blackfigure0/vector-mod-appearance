#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace wardrobe {

using Bytes = std::vector<std::uint8_t>;

struct Resource {
    std::string_view name;
    std::string_view digest;
};

inline constexpr std::array resources{
    Resource{"0.xml", "b45d02d1b03866289ddeb52e1b86711888d713d3e9986f97de04c3b7a808885b"},
    Resource{"1.xml", "c9d1be00a4e984abb4e20ace40b2ef470645a9aabbc4ffd57e81fb820b5e2074"},
    Resource{"hunter.xml", "09b64d58bdf465d7dd0d12123bd963b1627d17ddd8b775d884ef8cb08dc5edc4"},
    Resource{"helper.xml", "29142bc43438522c1e089a1f40785e5ad877a135d52abd6715ad35dc7d55f7f2"},
    Resource{"revolution_girl.xml", "14925e61ef69d498516690d10a817f9c843e0c2c3d9785c826eae80efa37c972"},
    Resource{"GEAR_CAP.xml", "8a245ca3a767fb02a9b1dcab4accac4a040e9eea08e0e61f52c4cf1b95d80ac7"},
    Resource{"shirt.xml", "a9d53b1ea270fe2b8371c86e425a2b78e6e5791d56bf893210be3c12ae025e4d"},
    Resource{"GEAR_SHORTS.xml", "6aef63aa10d9c39ff5c9311cab8b16910c97c4d5584bffa6e4e278eedee5dee0"},
    Resource{"GEAR_SCARF.xml", "ac092cec2d0c80c3fc3a9cd0fa86c6adbd843c4c79167da8f4748c1a26199705"},
    Resource{"tail.xml", "d5746f843ded6884d0e3be98611bf6fc8b9ad49d30ea1a49a5b7effefd223711"},
    Resource{"2.xml", "cb9e91cb79620f0a8f9779bcb9f7046182a10938d9313e822da88056875a8538"},
    Resource{"run.bin", "5f23d9e0d69d03f2dc7cfa6e3d8678b2f4fb3628fffe742312e61ac109d200c0"}
};

using Assets = std::array<Bytes, resources.size()>;

Assets read_game_assets(const std::filesystem::path& installation);
Bytes encode_preview(const Assets& assets);

}