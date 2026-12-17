#pragma once

#include <appearance/outfit.hpp>

#include <array>
#include <iosfwd>
#include <memory>
#include <vector>

namespace appearance {

struct Point {
    double x{};
    double y{};
    bool operator==(const Point&) const = default;
};

struct Primitive {
    std::array<Point, 4> points{};
    size_t count{};
    double radius{};
    bool operator==(const Primitive&) const = default;
};

std::array<Primitive, 3> capsule_geometry(Point left, Point right, double margin_left,
                                          double margin_right, double radius) noexcept;

class PreviewAssets final {
public:
    static PreviewAssets read(std::istream& input);

private:
    struct Data;
    explicit PreviewAssets(std::shared_ptr<const Data> data);
    friend class Preview;
    std::shared_ptr<const Data> data_;
};

class Preview final {
public:
    Preview(const PreviewAssets& assets, Outfit outfit);
    ~Preview();
    Preview(const Preview&) = delete;
    Preview& operator=(const Preview&) = delete;

    void advance(double seconds) noexcept;
    [[nodiscard]] std::vector<Primitive> geometry() const;
    void geometry(std::vector<Primitive>& output) const;

private:
    struct Model;
    std::unique_ptr<Model> model_;
};

}