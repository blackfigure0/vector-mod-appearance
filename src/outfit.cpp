#include <appearance/outfit.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace appearance {
namespace {

constexpr auto body_catalog = std::array{
    BodyDefinition{Body::runner, "runner", L"Герой", "1.xml"},
    BodyDefinition{Body::hunter, "hunter", L"Охотник", "hunter.xml"},
    BodyDefinition{Body::helper, "helper", L"Помощник", "helper.xml"},
    BodyDefinition{Body::girl, "girl", L"Revolution Girl", "revolution_girl.xml"},
};

constexpr auto item_catalog = std::array{
    ItemDefinition{Item::cap, "cap", L"Кепка", "GEAR_CAP.xml"},
    ItemDefinition{Item::shirt, "shirt", L"Рубашка", "shirt.xml"},
    ItemDefinition{Item::shorts, "shorts", L"Шорты", "GEAR_SHORTS.xml"},
    ItemDefinition{Item::scarf, "scarf", L"Шарф", "GEAR_SCARF.xml"},
    ItemDefinition{Item::tail, "tail", L"Хвост / причёска", "tail.xml"},
    ItemDefinition{Item::layer_2, "layer_2", L"Дополнительный слой 2", "2.xml"},
};

constexpr unsigned body_mask = 3;
constexpr unsigned bits(Item item) noexcept { return static_cast<unsigned>(item); }
constexpr unsigned top = bits(Item::shirt) | bits(Item::layer_2);

constexpr unsigned default_layers(Body body) noexcept {
    switch (body) {
    case Body::helper: return bits(Item::cap) | bits(Item::shirt);
    case Body::girl: return bits(Item::tail);
    default: return 0;
    }
}

constexpr unsigned slot(Item item) noexcept {
    return (bits(item) & top) ? top : bits(item);
}

std::optional<Item> find_item(std::string_view id) noexcept {
    if (id == "scene_cap" || id == "scene_cap_2") {
        return Item::cap;
    }
    const auto it = std::ranges::find(item_catalog, id, &ItemDefinition::id);
    return it == item_catalog.end() ? std::nullopt : std::optional{it->item};
}

Outfit normalized(Body body, unsigned layers) noexcept {
    const auto code = static_cast<unsigned>(body) | (layers & ~default_layers(body));
    return *decode(code);
}

}

std::span<const BodyDefinition> bodies() noexcept { return body_catalog; }
std::span<const ItemDefinition> items() noexcept { return item_catalog; }

bool selectable(Body body) noexcept {
    return body == Body::runner || body == Body::helper || body == Body::girl;
}

bool compatible(Body body, Item item) noexcept {
    return static_cast<unsigned>(body) < body_catalog.size() && body != Body::hunter
        && (item != Item::tail || body == Body::girl)
        && std::ranges::find(item_catalog, item, &ItemDefinition::item) != item_catalog.end();
}

bool customizable(Body body, Item item) noexcept {
    const auto item_slot = slot(item);
    return compatible(body, item) && (default_layers(body) & item_slot) != item_slot;
}

std::optional<Outfit> decode(unsigned code) noexcept {
    if (code > std::numeric_limits<uint8_t>::max()) {
        return std::nullopt;
    }
    const auto body = static_cast<Body>(code & body_mask);
    const auto layers = code & ~body_mask;
    if ((layers & top) == top || (layers & default_layers(body))
        || (body == Body::hunter && layers) || (body != Body::girl && (layers & bits(Item::tail)))) {
        return std::nullopt;
    }
    return Outfit(static_cast<uint8_t>(code));
}

Body Outfit::body() const noexcept { return static_cast<Body>(code_ & body_mask); }

uint8_t Outfit::layers() const noexcept {
    auto defaults = default_layers(body());
    if (code_ & top) {
        defaults &= ~top;
    }
    return static_cast<uint8_t>((code_ & ~body_mask) | defaults);
}

bool Outfit::wearing(Item item) const noexcept { return (layers() & bits(item)) != 0; }

Outfit Outfit::toggle(Item item) const noexcept {
    if (!compatible(body(), item)) {
        return *this;
    }
    auto overrides = code_ & ~body_mask & ~slot(item);
    if (!(code_ & bits(item))) {
        overrides |= bits(item);
    }
    return normalized(body(), overrides);
}

Outfit Outfit::with_body(Body target) const noexcept {
    if (static_cast<unsigned>(target) >= body_catalog.size()) {
        return *this;
    }
    unsigned overrides = 0;
    for (const auto& item : item_catalog) {
        if ((code_ & bits(item.item)) && compatible(target, item.item)) {
            overrides |= bits(item.item);
        }
    }
    return normalized(target, overrides);
}

Outfit Outfit::stock() const noexcept { return Outfit(static_cast<uint8_t>(body())); }

Recipe resources(Outfit outfit) {
    Recipe recipe{"0.xml", body_catalog[static_cast<unsigned>(outfit.body())].resource};
    recipe.reserve(7);
    for (const auto& item : item_catalog) {
        if (outfit.wearing(item.item)) {
            recipe.push_back(item.resource);
        }
    }
    return recipe;
}

std::optional<Outfit> import_outfit(unsigned schema, std::string_view body_id,
                                   std::span<const std::string_view> clothes) noexcept {
    const auto body = std::ranges::find(body_catalog, body_id, &BodyDefinition::id);
    if (schema != 1 || body == body_catalog.end()) {
        return std::nullopt;
    }
    unsigned overrides = 0;
    for (const auto id : clothes) {
        const auto item = find_item(id);
        if (!item) {
            return std::nullopt;
        }
        if (body->body == Body::hunter) {
            continue;
        }
        if (!compatible(body->body, *item) || (overrides & slot(*item))) {
            return std::nullopt;
        }
        overrides |= bits(*item);
    }
    return normalized(body->body, overrides);
}

Selection::Selection(Outfit initial) noexcept
    : selected_(selectable(initial.body()) ? initial : initial.with_body(Body::runner)), active_(selected_) {}

bool Selection::select(Outfit outfit) noexcept {
    if (!selectable(outfit.body())) {
        return false;
    }
    selected_ = outfit;
    return true;
}

Outfit Selection::visible(bool hunter) const noexcept {
    return hunter ? active_.with_body(Body::hunter) : active_;
}

}