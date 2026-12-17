#include <appearance/preview.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace appearance;

namespace {
void check(bool condition, const char* reason) {
    if (!condition) {
        std::cerr << reason << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void reject(std::istream& input) {
    try {
        static_cast<void>(PreviewAssets::read(input));
    } catch (const std::runtime_error&) {
        return;
    }
    check(false, "Reject invalid preview file");
}

bool finite(const Primitive& primitive) {
    return primitive.count >= 1 && primitive.count <= primitive.points.size()
        && std::isfinite(primitive.radius)
        && std::ranges::all_of(primitive.points, [](Point point) {
            return std::isfinite(point.x) && std::isfinite(point.y)
                && std::abs(point.x) < 500 && std::abs(point.y) < 500;
        });
}

void real_assets(const char* path) {
    std::ifstream file(path, std::ios::binary);
    const auto assets = PreviewAssets::read(file);
    for (unsigned code = 0; code <= 255; ++code) {
        const auto outfit = decode(code);
        if (!outfit) {
            continue;
        }
        Preview preview(assets, *outfit);
        for (int frame = 0; frame <= 120; ++frame) {
            preview.advance(frame / 60.0);
            const auto shapes = preview.geometry();
            check(!shapes.empty() && std::ranges::all_of(shapes, finite), "Finite geometry for every outfit");
        }
    }
    Preview preview(assets, *decode(100));
    preview.advance(0);
    const auto initial = preview.geometry();
    preview.advance(.16);
    const auto running = preview.geometry();
    check(running != initial, "The run animation must change the model");
    preview.advance(.16);
    check(preview.geometry() == running, "A paused timestamp must preserve cloth and geometry");
}

void capsule() {
    const auto shapes = capsule_geometry({0, 0}, {100, 0}, .5, .7, 4);
    check(std::abs(shapes[0].points[0].x - 50) < 1e-9 && std::abs(shapes[1].points[0].x - 30) < 1e-9,
          "Capsule margins are fractions of edge distance");
    check(shapes[2].count == 4 && shapes[0].radius == 4, "Capsule includes end circles and a strip");
    check(capsule_geometry({1, 2}, {1, 2}, 0, 0, 1)[2].count == 0, "Skip degenerate strips");
}
}

int main(int argc, char** argv) {
    capsule();
    std::istringstream short_file("VAP1");
    reject(short_file);
    std::istringstream wrong_format("no preview data");
    reject(wrong_format);
    if (argc == 2) {
        real_assets(argv[1]);
    }
}