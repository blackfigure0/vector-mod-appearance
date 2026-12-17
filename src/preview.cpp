#include <appearance/preview.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <istream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace appearance {
namespace {

struct Vector {
    double x{};
    double y{};
    double z{};

    Vector operator+(Vector value) const noexcept { return {x + value.x, y + value.y, z + value.z}; }
    Vector operator-(Vector value) const noexcept { return {x - value.x, y - value.y, z - value.z}; }
    Vector operator*(double value) const noexcept { return {x * value, y * value, z * value}; }
    double length() const noexcept { return std::hypot(x, y, z); }
    Point xy() const noexcept { return {x, y}; }
};

constexpr size_t frame_count = 16;
constexpr double key_rate = 20;
constexpr double step = 1.0 / 60;
constexpr double run_velocity = 30;
constexpr size_t layer_count = 11;

[[noreturn]] void invalid_asset() {
    throw std::runtime_error("Invalid Vector Appearance preview data");
}

class Reader final {
public:
    explicit Reader(std::istream& input) : input_(input) {}

    uint8_t byte() {
        const auto value = input_.get();
        if (value == std::char_traits<char>::eof()) {
            invalid_asset();
        }
        return static_cast<uint8_t>(value);
    }

    uint32_t integer() {
        uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            value |= static_cast<uint32_t>(byte()) << shift;
        }
        return value;
    }

    unsigned count(unsigned limit) {
        const auto value = integer();
        if (value > limit) {
            invalid_asset();
        }
        return value;
    }

    double decimal() {
        const auto value = std::bit_cast<float>(integer());
        if (!std::isfinite(value) || std::abs(value) > 100000) {
            invalid_asset();
        }
        return value;
    }

    Vector vector() { return {decimal(), decimal(), decimal()}; }

    std::string name() {
        const auto size = byte();
        if (!size || size >= 96) {
            invalid_asset();
        }
        std::string value(size, '\0');
        if (!input_.read(value.data(), size) || !std::ranges::all_of(value, [](unsigned char letter) {
                return letter >= 33 && letter <= 126;
            })) {
            invalid_asset();
        }
        return value;
    }

    bool flag() {
        const auto value = byte();
        if (value > 1) {
            invalid_asset();
        }
        return value != 0;
    }

private:
    std::istream& input_;
};

struct NodeDefinition {
    std::string name;
    Vector rest;
    double mass;
    double attenuation;
    bool cloth;
    bool anchor;
    std::vector<std::pair<std::string, double>> children;
};

struct EdgeDefinition {
    std::string name;
    std::string from;
    std::string to;
    double length;
};

struct FigureDefinition {
    bool capsule;
    std::array<std::string, 3> names;
    double margin_left{};
    double margin_right{};
    double radius{};
};

struct Layer {
    std::string name;
    std::vector<NodeDefinition> nodes;
    std::vector<EdgeDefinition> edges;
    std::vector<FigureDefinition> figures;
};

Layer read_layer(Reader& reader) {
    Layer layer;
    layer.name = reader.name();
    for (auto count = reader.count(256); count > 0; --count) {
        NodeDefinition node{reader.name(), reader.vector(), reader.decimal(), reader.decimal(),
                            reader.flag(), reader.flag(), {}};
        const auto children = reader.byte();
        if (children > 16 || node.mass < 0 || node.attenuation < 0 || node.attenuation > 1) {
            invalid_asset();
        }
        for (unsigned index = 0; index < children; ++index) {
            auto name = reader.name();
            node.children.emplace_back(std::move(name), reader.decimal());
        }
        layer.nodes.push_back(std::move(node));
    }
    for (auto count = reader.count(512); count > 0; --count) {
        EdgeDefinition edge{reader.name(), reader.name(), reader.name(), reader.decimal()};
        if (edge.length < 0) {
            invalid_asset();
        }
        layer.edges.push_back(std::move(edge));
    }
    for (auto count = reader.count(512); count > 0; --count) {
        FigureDefinition figure{reader.flag(), {reader.name(), {}, {}}};
        if (figure.capsule) {
            figure.margin_left = reader.decimal();
            figure.margin_right = reader.decimal();
            figure.radius = reader.decimal();
            if (figure.radius <= 0) {
                invalid_asset();
            }
        } else {
            figure.names[1] = reader.name();
            figure.names[2] = reader.name();
        }
        layer.figures.push_back(std::move(figure));
    }
    return layer;
}

using Index = size_t;
using Weights = std::vector<std::pair<Index, double>>;

struct Constraint {
    Index from;
    Index to;
    double length;
};

struct Figure {
    std::array<Index, 3> nodes;
    bool capsule;
    double margin_left;
    double margin_right;
    double radius;
};

struct Node {
    const NodeDefinition* definition;
    Vector current{};
    Vector previous{};
    Weights weights{};
};

Point interpolate(Point start, Point end, double amount) noexcept {
    return {std::lerp(start.x, end.x, amount), std::lerp(start.y, end.y, amount)};
}

}

struct PreviewAssets::Data {
    std::array<Layer, layer_count> layers;
    std::array<std::vector<Vector>, frame_count> frames;
};

PreviewAssets::PreviewAssets(std::shared_ptr<const Data> data) : data_(std::move(data)) {}

PreviewAssets PreviewAssets::read(std::istream& input) {
    std::array<char, 4> magic{};
    if (!input.read(magic.data(), magic.size()) || std::string_view(magic.data(), magic.size()) != "VAP1") {
        invalid_asset();
    }
    Reader reader(input);
    auto data = std::make_shared<Data>();
    auto& layers = data->layers;
    for (auto& layer : layers) {
        layer = read_layer(reader);
    }
    if (layers.front().name != "0.xml" || layers.front().nodes.empty()) {
        invalid_asset();
    }
    for (size_t index = 0; index < layers.size(); ++index) {
        if (std::find_if(layers.begin(), layers.begin() + index, [&](const auto& other) {
                return other.name == layers[index].name;
            }) != layers.begin() + index) {
            invalid_asset();
        }
    }
    for (auto& frame : data->frames) {
        frame.resize(layers.front().nodes.size());
        std::ranges::generate(frame, [&] { return reader.vector(); });
    }
    if (input.peek() != std::char_traits<char>::eof() || input.bad()) {
        invalid_asset();
    }
    return PreviewAssets(std::move(data));
}

struct Preview::Model {
    const std::shared_ptr<const PreviewAssets::Data> assets;
    std::vector<Node> nodes;
    std::vector<Index> bones;
    std::vector<Index> macros;
    std::vector<Index> cloth;
    std::vector<Index> anchored;
    std::vector<Constraint> constraints;
    std::vector<Figure> figures;
    double time = 0;
    double last_stamp = 0;
    bool initialized = false;

    explicit Model(std::shared_ptr<const PreviewAssets::Data> data, Outfit outfit);
    void animate(double seconds) noexcept;
    void reset(double seconds) noexcept;
    void simulate() noexcept;
};

Preview::Model::Model(std::shared_ptr<const PreviewAssets::Data> data, Outfit outfit) : assets(std::move(data)) {
    std::unordered_map<std::string_view, Index> node_ids;
    std::vector<const Layer*> recipe;
    for (const auto name : resources(outfit)) {
        const auto layer = std::ranges::find(assets->layers, name, &Layer::name);
        if (layer == assets->layers.end()) {
            invalid_asset();
        }
        recipe.push_back(&*layer);
        for (const auto& definition : layer->nodes) {
            const auto [entry, added] = node_ids.try_emplace(definition.name, nodes.size());
            if (added) {
                nodes.push_back({&definition});
            } else {
                nodes[entry->second].definition = &definition;
            }
        }
    }
    const auto resolve = [&](std::string_view name) {
        const auto entry = node_ids.find(name);
        if (entry == node_ids.end()) {
            invalid_asset();
        }
        return entry->second;
    };
    std::vector<bool> ready(nodes.size(), true);
    std::vector<Index> skeleton_anchors;
    for (const auto& definition : recipe.front()->nodes) {
        const auto index = resolve(definition.name);
        bones.push_back(index);
        if (definition.anchor) {
            skeleton_anchors.push_back(index);
        }
    }

    std::vector<Index> pending;
    for (Index index = 0; index < nodes.size(); ++index) {
        auto& node = nodes[index];
        if (node.definition->cloth) {
            cloth.push_back(index);
        }
        if (!node.definition->children.empty()) {
            for (const auto& [child, weight] : node.definition->children) {
                node.weights.emplace_back(resolve(child), weight);
            }
            ready[index] = false;
            pending.push_back(index);
        }
    }
    while (!pending.empty()) {
        const auto before = pending.size();
        std::erase_if(pending, [&](Index index) {
            if (!std::ranges::all_of(nodes[index].weights, [&](const auto& child) { return ready[child.first]; })) {
                return false;
            }
            macros.push_back(index);
            ready[index] = true;
            return true;
        });
        if (pending.size() == before) {
            invalid_asset();
        }
    }
    if (skeleton_anchors.empty()) {
        invalid_asset();
    }
    auto anchors = skeleton_anchors;
    anchors.insert(anchors.end(), macros.begin(), macros.end());
    for (Index index = 0; index < nodes.size(); ++index) {
        auto& node = nodes[index];
        const auto& definition = *node.definition;
        if (!node.weights.empty() || definition.name == "COM" || definition.name == "Camera"
            || std::ranges::find(skeleton_anchors, index) != skeleton_anchors.end()) {
            continue;
        }
        Weights nearest;
        for (const auto anchor : anchors) {
            nearest.emplace_back(anchor, (definition.rest - nodes[anchor].definition->rest).length());
        }
        const auto amount = std::min<size_t>(nearest.size(), 3);
        std::partial_sort(nearest.begin(), nearest.begin() + amount, nearest.end(),
                          [](const auto& left, const auto& right) { return left.second < right.second; });
        double total = 0;
        for (size_t offset = 0; offset < amount; ++offset) {
            const auto distance = std::max(1.0, nearest[offset].second);
            const auto weight = 1 / (distance * distance * distance * distance);
            node.weights.emplace_back(nearest[offset].first, weight);
            total += weight;
        }
        for (auto& [anchor, weight] : node.weights) {
            weight /= total;
        }
        anchored.push_back(index);
    }

    std::unordered_map<std::string_view, Constraint> edges;
    for (const auto* layer : recipe) {
        for (const auto& edge : layer->edges) {
            const Constraint constraint{resolve(edge.from), resolve(edge.to), edge.length};
            edges.insert_or_assign(edge.name, constraint);
            if (nodes[constraint.from].definition->cloth || nodes[constraint.to].definition->cloth) {
                constraints.push_back(constraint);
            }
        }
    }
    for (const auto* layer : recipe) {
        for (const auto& figure : layer->figures) {
            std::array<Index, 3> indices{};
            if (figure.capsule) {
                const auto edge = edges.find(figure.names[0]);
                if (edge == edges.end()) {
                    invalid_asset();
                }
                indices = {edge->second.from, edge->second.to, 0};
            } else {
                std::ranges::transform(figure.names, indices.begin(), resolve);
            }
            figures.push_back({indices, figure.capsule, figure.margin_left, figure.margin_right, figure.radius});
        }
    }
}

void Preview::Model::animate(double seconds) noexcept {
    const auto position = std::fmod(seconds, frame_count / key_rate) * key_rate;
    const auto left = static_cast<size_t>(position) % frame_count;
    const auto right = (left + 1) % frame_count;
    const auto alpha = position - std::floor(position);
    for (size_t index = 0; index < bones.size(); ++index) {
        const auto start = assets->frames[left][index];
        const auto end = assets->frames[right][index];
        nodes[bones[index]].current = start + (end - start) * alpha;
    }
    for (const auto index : macros) {
        auto& node = nodes[index];
        node.current = {};
        for (const auto& [child, weight] : node.weights) {
            node.current = node.current + nodes[child].current * weight;
        }
    }
}

void Preview::Model::reset(double seconds) noexcept {
    for (auto& node : nodes) {
        node.current = node.definition->rest;
    }
    time = seconds;
    animate(time);
    for (const auto index : anchored) {
        auto& node = nodes[index];
        node.current = node.definition->rest;
        for (const auto& [anchor, weight] : node.weights) {
            const auto& base = nodes[anchor];
            node.current = node.current + (base.current - base.definition->rest) * weight;
        }
    }
    for (auto& node : nodes) {
        node.previous = node.current;
    }
    initialized = true;
}

void Preview::Model::simulate() noexcept {
    const auto gust = 1 + .18 * std::sin(std::fmod(time, 1 / 1.7) * 2 * std::numbers::pi * 1.7);
    const Vector force{-run_velocity * .025 * gust, -.4, 0};
    for (const auto index : cloth) {
        auto& node = nodes[index];
        const auto current = node.current;
        node.current = current + (current - node.previous) * (1 - node.definition->attenuation) + force;
        node.previous = current;
    }
    for (const auto& edge : constraints) {
        auto& left = nodes[edge.from];
        auto& right = nodes[edge.to];
        const auto distance = (left.current - right.current).length();
        const auto mass = left.definition->mass + right.definition->mass;
        if (distance < 1e-9 || mass <= 0) {
            continue;
        }
        const auto center = (left.current * left.definition->mass + right.current * right.definition->mass) * (1 / mass);
        const auto scale = edge.length / distance;
        if (left.definition->cloth) {
            left.current = center + (left.current - center) * scale;
        }
        if (right.definition->cloth) {
            right.current = center + (right.current - center) * scale;
        }
    }
    time += step;
    animate(time);
}

Preview::Preview(const PreviewAssets& assets, Outfit outfit) {
    if (!assets.data_) {
        invalid_asset();
    }
    model_ = std::make_unique<Model>(assets.data_, outfit);
}
Preview::~Preview() = default;

void Preview::advance(double seconds) noexcept {
    if (!std::isfinite(seconds) || seconds < 0) {
        return;
    }
    auto& model = *model_;
    if (model.initialized && seconds == model.last_stamp) {
        return;
    }
    if (!model.initialized || seconds < model.last_stamp) {
        model.reset(seconds);
    }
    model.last_stamp = seconds;
    const auto count = static_cast<unsigned>(std::clamp((seconds - model.time) / step + 1e-6, 0.0, 6.0));
    for (unsigned index = 0; index < count; ++index) {
        model.simulate();
    }
    if (seconds - model.time > .1) {
        model.time = seconds;
    }
}

std::vector<Primitive> Preview::geometry() const {
    std::vector<Primitive> output;
    geometry(output);
    return output;
}

void Preview::geometry(std::vector<Primitive>& output) const {
    output.clear();
    output.reserve(model_->figures.size() * 3);
    for (const auto& figure : model_->figures) {
        const auto& nodes = model_->nodes;
        const auto left = nodes[figure.nodes[0]].current.xy();
        const auto right = nodes[figure.nodes[1]].current.xy();
        if (figure.capsule) {
            for (const auto& primitive : capsule_geometry(left, right, figure.margin_left, figure.margin_right, figure.radius)) {
                if (primitive.count) {
                    output.push_back(primitive);
                }
            }
        } else {
            output.push_back({{left, right, nodes[figure.nodes[2]].current.xy(), {}}, 3, 0});
        }
    }
}

std::array<Primitive, 3> capsule_geometry(Point left, Point right, double margin_left,
                                          double margin_right, double radius) noexcept {
    const auto start = interpolate(left, right, margin_left);
    const auto end = interpolate(right, left, margin_right);
    std::array<Primitive, 3> result{{{{start, {}, {}, {}}, 1, radius}, {{end, {}, {}, {}}, 1, radius}, {}}};
    const auto distance = std::hypot(end.x - start.x, end.y - start.y);
    if (distance > 1e-9) {
        const auto nx = (start.y - end.y) / distance * radius;
        const auto ny = (end.x - start.x) / distance * radius;
        result[2] = {{{{start.x + nx, start.y + ny}, {end.x + nx, end.y + ny},
                       {end.x - nx, end.y - ny}, {start.x - nx, start.y - ny}}}, 4, 0};
    }
    return result;
}

}