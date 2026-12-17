#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace appearance {

enum class Body : uint8_t { runner, hunter, helper, girl };
enum class Item : uint8_t { cap = 4, shirt = 8, layer_2 = 16, shorts = 32, scarf = 64, tail = 128 };

struct BodyDefinition {
    Body body;
    std::string_view id;
    std::wstring_view name;
    std::string_view resource;
};

struct ItemDefinition {
    Item item;
    std::string_view id;
    std::wstring_view name;
    std::string_view resource;
};

std::span<const BodyDefinition> bodies() noexcept;
std::span<const ItemDefinition> items() noexcept;
bool selectable(Body body) noexcept;
bool compatible(Body body, Item item) noexcept;
bool customizable(Body body, Item item) noexcept;

class Outfit final {
public:
    [[nodiscard]] Body body() const noexcept;
    [[nodiscard]] uint8_t code() const noexcept { return code_; }
    [[nodiscard]] uint8_t layers() const noexcept;
    [[nodiscard]] bool wearing(Item item) const noexcept;
    [[nodiscard]] Outfit toggle(Item item) const noexcept;
    [[nodiscard]] Outfit with_body(Body body) const noexcept;
    [[nodiscard]] Outfit stock() const noexcept;
    bool operator==(const Outfit&) const = default;

private:
    explicit Outfit(uint8_t code) noexcept : code_(code) {}
    friend std::optional<Outfit> decode(unsigned code) noexcept;
    uint8_t code_;
};

std::optional<Outfit> decode(unsigned code) noexcept;
using Recipe = std::vector<std::string_view>;
Recipe resources(Outfit outfit);
std::optional<Outfit> import_outfit(unsigned schema, std::string_view body,
                                   std::span<const std::string_view> clothes) noexcept;
inline std::optional<Outfit> import_outfit(unsigned schema, std::string_view body,
                                          std::initializer_list<std::string_view> clothes) noexcept {
    return import_outfit(schema, body, std::span{clothes.begin(), clothes.size()});
}

class Selection final {
public:
    explicit Selection(Outfit initial) noexcept;

    bool select(Outfit outfit) noexcept;
    void activate() noexcept { active_ = selected_; }
    [[nodiscard]] Outfit selected() const noexcept { return selected_; }
    [[nodiscard]] Outfit active() const noexcept { return active_; }
    [[nodiscard]] Outfit visible(bool hunter) const noexcept;

private:
    Outfit selected_;
    Outfit active_;
};

}