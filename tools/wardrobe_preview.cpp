#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <shlwapi.h>
#include <xmllite.h>

#include "wardrobe_assets.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace wardrobe {
namespace {

void require(HRESULT status, const char* failure) {
    if (FAILED(status)) {
        throw std::runtime_error(failure);
    }
}

struct Release {
    void operator()(IUnknown* object) const noexcept { object->Release(); }
};

struct Element {
    std::string name;
    std::map<std::string, std::string, std::less<>> attributes;

    std::string_view attribute(std::string_view key, std::string_view fallback = {}) const noexcept {
        const auto found = attributes.find(key);
        return found != attributes.end() ? std::string_view(found->second) : fallback;
    }
};

struct Layer {
    std::vector<Element> nodes;
    std::vector<Element> edges;
    std::vector<Element> figures;

    std::vector<Element>* group(std::string_view name) noexcept {
        if (name == "Nodes") return &nodes;
        if (name == "Edges") return &edges;
        if (name == "Figures") return &figures;
        return nullptr;
    }
};

std::string narrow(const wchar_t* value, unsigned length) {
    constexpr auto ascii_max = 127;
    std::string text;
    text.reserve(length);
    for (unsigned index = 0; index < length; ++index) {
        if (value[index] > ascii_max) {
            throw std::runtime_error("Non-ASCII wardrobe attribute");
        }
        text.push_back(static_cast<char>(value[index]));
    }
    return text;
}

std::string name_of(IXmlReader& reader) {
    const wchar_t* value = nullptr;
    unsigned length{};
    require(reader.GetLocalName(&value, &length), "Cannot read wardrobe XML name");
    return narrow(value, length);
}

Element read_element(IXmlReader& reader) {
    Element element{name_of(reader), {}};
    auto attribute = reader.MoveToFirstAttribute();
    while (attribute == S_OK) {
        auto name = name_of(reader);
        const wchar_t* value = nullptr;
        unsigned length{};
        require(reader.GetValue(&value, &length), "Cannot read wardrobe XML attribute");
        element.attributes.emplace(std::move(name), narrow(value, length));
        attribute = reader.MoveToNextAttribute();
    }
    require(attribute, "Cannot read wardrobe XML attributes");
    require(reader.MoveToElement(), "Cannot restore wardrobe XML element");
    return element;
}

Layer read_layer(const Bytes& data) {
    std::unique_ptr<IStream, Release> input(SHCreateMemStream(data.data(), static_cast<UINT>(data.size())));
    if (!input) {
        throw std::runtime_error("Cannot open wardrobe XML stream");
    }
    IXmlReader* raw = nullptr;
    require(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&raw), nullptr),
            "Cannot create wardrobe XML reader");
    std::unique_ptr<IXmlReader, Release> reader(raw);
    require(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit), "Cannot configure XML reader");
    require(reader->SetInput(input.get()), "Cannot open wardrobe XML reader");
    Layer layer;
    std::vector<Element>* current = nullptr;
    XmlNodeType type{};
    auto result = reader->Read(&type);
    while (result == S_OK) {
        if (type == XmlNodeType_Element) {
            unsigned depth{};
            require(reader->GetDepth(&depth), "Cannot read wardrobe XML depth");
            if (depth == 1) current = layer.group(name_of(*reader));
            if (depth == 2 && current) current->push_back(read_element(*reader));
        }
        result = reader->Read(&type);
    }
    require(result, "Invalid wardrobe XML document");
    return layer;
}

template<class Number>
Number number(std::string_view value) {
    if (value.empty()) {
        throw std::runtime_error("Missing wardrobe geometry value");
    }
    Number parsed{};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
        throw std::runtime_error("Invalid wardrobe geometry value");
    }
    return parsed;
}

void integer(Bytes& data, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        data.push_back(static_cast<uint8_t>(value >> shift));
    }
}

void decimal(Bytes& data, std::string_view value) {
    const auto parsed = number<double>(value);
    if (!std::isfinite(parsed) || std::abs(parsed) > 100000) {
        throw std::runtime_error("Wardrobe geometry value is outside the supported range");
    }
    integer(data, std::bit_cast<uint32_t>(static_cast<float>(parsed)));
}

void identifier(Bytes& data, std::string_view value) {
    if (value.empty() || value.size() >= 96) {
        throw std::runtime_error("Invalid wardrobe geometry identifier");
    }
    data.push_back(static_cast<uint8_t>(value.size()));
    data.insert(data.end(), value.begin(), value.end());
}

void write_nodes(Bytes& data, const std::vector<Element>& nodes) {
    integer(data, static_cast<uint32_t>(nodes.size()));
    for (const auto& node : nodes) {
        identifier(data, node.name);
        for (const auto axis : {"X", "Y", "Z"}) {
            decimal(data, node.attribute(axis, "0"));
        }
        decimal(data, node.attribute("Mass", "1"));
        decimal(data, node.attribute("Attenuation", "0"));
        const auto type = node.attribute("Type");
        const auto cloth = node.attribute("Cloth") == "1" && node.attribute("Fixed") != "1";
        const auto anchor = type == "Node" && !node.name.starts_with("Detector") && !node.name.starts_with("Camera");
        const auto macros = type == "MacroNode" ? number<unsigned>(node.attribute("NodesCount")) : 0;
        if (macros > 255) throw std::runtime_error("Invalid macro wardrobe node");
        data.insert(data.end(), {static_cast<uint8_t>(cloth), static_cast<uint8_t>(anchor), static_cast<uint8_t>(macros)});
        for (unsigned index = 1; index <= macros; ++index) {
            const auto suffix = std::to_string(index);
            identifier(data, node.attribute("ChildNode" + suffix));
            decimal(data, node.attribute("LCC" + suffix, "0"));
        }
    }
}

bool linked_edge(const Element& edge) {
    return !edge.attribute("End1").empty() && !edge.attribute("End2").empty();
}

void write_edges(Bytes& data, const std::vector<Element>& edges) {
    integer(data, static_cast<uint32_t>(std::ranges::count_if(edges, linked_edge)));
    for (const auto& edge : edges) {
        if (linked_edge(edge)) {
            identifier(data, edge.name);
            identifier(data, edge.attribute("End1"));
            identifier(data, edge.attribute("End2"));
            decimal(data, edge.attribute("Length", "0"));
        }
    }
}

void write_figures(Bytes& data, const std::vector<Element>& figures) {
    const auto capsule = [](const Element& figure) { return figure.attribute("Type") == "Capsule"; };
    const auto triangle = [](const Element& figure) { return figure.attribute("Type") == "Triangle"; };
    integer(data, static_cast<uint32_t>(std::ranges::count_if(figures, capsule)
                                      + std::ranges::count_if(figures, triangle)));
    for (const auto& figure : figures) {
        if (capsule(figure)) {
            data.push_back(1);
            identifier(data, figure.attribute("Edge"));
            for (const auto name : {"Margin1", "Margin2", "Radius1"}) {
                decimal(data, figure.attribute(name, "0"));
            }
        }
    }
    for (const auto& figure : figures) {
        if (triangle(figure)) {
            data.push_back(0);
            for (const auto name : {"Node1", "Node2", "Node3"}) {
                identifier(data, figure.attribute(name));
            }
        }
    }
}

uint32_t integer_at(const Bytes& data, size_t start) {
    uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        value |= static_cast<uint32_t>(data[start + index]) << (8 * index);
    }
    return value;
}

void write_frames(Bytes& data, const Bytes& run, size_t bones) {
    const auto record = 5 + 12 * bones;
    const auto frames = run.size() < 4 ? 0 : integer_at(run, 0);
    if (frames < 17 || (run.size() - 4) / record != frames || (run.size() - 4) % record != 0) {
        throw std::runtime_error("Invalid wardrobe run animation");
    }
    for (unsigned index = 0; index < 16; ++index) {
        const auto start = 4 + index * record;
        if (integer_at(run, start + 1) != bones) {
            throw std::runtime_error("Wardrobe animation bone count does not match the model");
        }
        data.insert(data.end(), run.begin() + start + 5, run.begin() + start + record);
    }
}

}

Bytes encode_preview(const Assets& assets) {
    Bytes data{'V', 'A', 'P', '1'};
    size_t bones = 0;
    for (size_t index = 0; index + 1 < assets.size(); ++index) {
        const auto layer = read_layer(assets[index]);
        if (index == 0) bones = layer.nodes.size();
        identifier(data, resources[index].name);
        write_nodes(data, layer.nodes);
        write_edges(data, layer.edges);
        write_figures(data, layer.figures);
    }
    write_frames(data, assets.back(), bones);
    return data;
}

}