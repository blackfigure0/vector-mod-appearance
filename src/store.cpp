#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "store.hpp"

#include <chrono>
#include <cmath>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace appearance {
namespace {

constexpr uint32_t back = 2000;
constexpr uint32_t gadgets = 2001;
constexpr uint32_t tricks = 2002;
constexpr uint32_t gear = 2003;
constexpr uint32_t characters = 2004;
constexpr uint32_t apply_item = 2007;
constexpr uint32_t pick = 2020;
constexpr uint32_t selected_color = 0xffe589ff;
constexpr auto stock_timeout = std::chrono::seconds{1};

struct GearEntry {
    Item item;
    std::string_view caption;
    uint32_t artwork;
};

constexpr std::array gear_catalog{
    GearEntry{Item::cap, "Cap", VMOD_MENU_ART_GEAR_CAP},
    GearEntry{Item::shorts, "Shorts", VMOD_MENU_ART_GEAR_SHORTS},
    GearEntry{Item::scarf, "Scarf", VMOD_MENU_ART_GEAR_SCARF},
    GearEntry{Item::shirt, "Shirt", VMOD_MENU_ART_SHOP_GEAR},
    GearEntry{Item::layer_2, "Alternate shirt", VMOD_MENU_ART_SHOP_GEAR},
};
constexpr std::array<std::string_view, 4> character_names{"Runner", "Hunter", "Helper", "Revolution Girl"};

double now_seconds() noexcept {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool pressed(int key) noexcept {
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

std::optional<StorePointer> cursor(HWND game, StoreDimensions dimensions) noexcept {
    POINT point{};
    RECT bounds{};
    if (!GetCursorPos(&point) || !ScreenToClient(game, &point) || !GetClientRect(game, &bounds)
        || bounds.right <= 0 || bounds.bottom <= 0) {
        return std::nullopt;
    }
    return StorePointer{point.x * dimensions.width / bounds.right,
                        (bounds.bottom - point.y) * dimensions.height / bounds.bottom};
}

}

class StoreLayout final {
public:
    explicit StoreLayout(StoreDimensions dimensions) : dimensions(dimensions) {
        controls.reserve(56);
    }
    StoreLayout(const StoreLayout&) = delete;
    StoreLayout& operator=(const StoreLayout&) = delete;

    void label(std::string text, double x, double y, double width, double size, uint32_t rgba = 0) {
        const auto& stored_text = texts_.emplace_back(std::move(text));
        add(VMOD_MENU_LABEL, 0, stored_text, x, y, width, 0., size, VMOD_MENU_ART_NONE, 0, rgba);
    }

    void art(uint32_t artwork, double x, double y, double width, double height, uint32_t rgba = 0) {
        add(VMOD_MENU_LABEL, 0, {}, x, y, width, height, 0., artwork, 0, rgba);
    }

    void button(uint32_t action, uint32_t artwork, double x, double y, double width, double height, bool enabled = true) {
        const uint32_t flags = (enabled ? 0u : static_cast<uint32_t>(VMOD_MENU_DISABLED)) | (action == apply_item ? static_cast<uint32_t>(VMOD_MENU_PRIMARY) : 0u);
        add(VMOD_MENU_BUTTON, action, {}, x, y, width, height, 24., artwork, flags, 0);
    }

    double dx(double units) const noexcept { return units * dimensions.unit() / dimensions.width; }
    double dy(double units) const noexcept { return units * dimensions.unit() / dimensions.height; }
    double native_size(double units) const noexcept {
        return units * StoreCarouselGeometry(dimensions).scale / dimensions.unit();
    }
    double native_dx(double units) const noexcept { return dx(native_size(units)); }
    double native_dy(double units) const noexcept { return dy(native_size(units)); }

    StoreDimensions dimensions;
    std::vector<vmod_styled_menu_control> controls;

private:
    std::deque<std::string> texts_;

    void add(uint32_t kind, uint32_t action, std::string_view text, double x, double y, double width,
             double height, double font, uint32_t artwork, uint32_t flags, uint32_t rgba) {
        controls.push_back({kind, action, vmod::view(text), static_cast<float>(x), static_cast<float>(1. - y),
            static_cast<float>(width), static_cast<float>(height), static_cast<float>(font), artwork, flags, rgba});
    }
};

void Store::frame() {
    vmod_menu_surface surface{};
    const auto status = api_.get_menu_surface(api_.context, &surface);
    if (status == VMOD_NOT_FOUND || (status == VMOD_OK && surface.screen != VMOD_MENU_SCREEN_STORE)) {
        close();
        return;
    }
    if (stock_handoff_) {
        if (std::chrono::steady_clock::now() < stock_handoff_->deadline) {
            return;
        }
        failed_stock_action_ = stock_handoff_->action;
        stock_handoff_.reset();
    }
    if (status != VMOD_OK || !std::isfinite(surface.width) || !std::isfinite(surface.height)
        || surface.width <= 0. || surface.height <= 0.) {
        carousel_.cancel_pointer();
        return;
    }
    if (page_ != Page::categories) {
        move({surface.width, surface.height}, entries().count);
    }
    show(surface);
}

void Store::close() noexcept {
    if (mounted_) {
        mounted_ = false;
        if (api_.show_styled_menu_page(api_.context, nullptr) != VMOD_OK && api_.log)
            api_.log(api_.context, vmod::view("Vector Appearance failed to close the Store page."));
    }
    enter(Page::categories);
    stock_handoff_.reset();
    save_failed_ = false;
}

uintptr_t Store::focused_window() noexcept {
    if (vmod::supports(&api_, VMOD_CAP_INPUT) && api_.sample_input) {
        const vmod_input_request request{};
        vmod_input_sample sample{};
        if (api_.sample_input(api_.context, &request, &sample) == VMOD_OK) {
            if ((focus_generation_ && *focus_generation_ != sample.focus_generation) || !sample.focused) {
                carousel_.cancel_pointer();
            }
            focus_generation_ = sample.focus_generation;
            if (!sample.focused) {
                return 0;
            }
        }
    }
    uintptr_t window{};
    if (api_.get_game_window(api_.context, &window) == VMOD_OK && window
        && GetForegroundWindow() == reinterpret_cast<HWND>(window)) {
        return window;
    }
    carousel_.cancel_pointer();
    return 0;
}

void Store::move(StoreDimensions dimensions, std::size_t count) noexcept {
    const auto window = focused_window();
    const auto pointer = window ? cursor(reinterpret_cast<HWND>(window), dimensions) : std::nullopt;
    index_ = carousel_.update(index_, count, dimensions, pointer, pointer && pressed(VK_LBUTTON), now_seconds());
}

Store::Entries Store::entries() const noexcept {
    Entries result;
    if (page_ == Page::characters) {
        for (const auto& body : bodies()) {
            if (!selectable(body.body)) {
                continue;
            }
            const auto value = static_cast<std::uint8_t>(body.body);
            result.values[result.count++] = {value, character_names[value], VMOD_MENU_ART_NONE};
        }
    } else {
        const auto body = selection_.selected().body();
        for (const auto& entry : gear_catalog) {
            if (customizable(body, entry.item)) {
                result.values[result.count++] = {static_cast<std::uint8_t>(entry.item), entry.caption, entry.artwork};
            }
        }
    }
    return result;
}

void Store::enter(Page page) noexcept {
    page_ = page;
    index_ = 0;
    if (page == Page::characters) {
        const auto catalog = entries();
        for (std::size_t index = 0; index < catalog.count; ++index) {
            if (equipped(catalog.values[index].value)) {
                index_ = index;
                break;
            }
        }
    }
    carousel_.reset(index_);
    focus_generation_.reset();
    failed_stock_action_.reset();
}

void Store::stock(uint32_t action) noexcept {
    if (api_.invoke_store_action(api_.context, action) == VMOD_OK) {
        mounted_ = false;
        failed_stock_action_.reset();
        stock_handoff_ = StockHandoff{action, std::chrono::steady_clock::now() + stock_timeout};
    } else {
        failed_stock_action_ = action;
    }
}

void VMOD_CALL Store::action(void* context, uint32_t value, vmod_string) noexcept {
    static_cast<Store*>(context)->handle(value);
}

void Store::handle(uint32_t action) noexcept {
    if (!mounted_) {
        return;
    }
    if (page_ != Page::categories && (action == VMOD_MENU_PREVIOUS || action == VMOD_MENU_NEXT)) {
        const auto count = entries().count;
        if (action == VMOD_MENU_PREVIOUS && index_) --index_;
        if (action == VMOD_MENU_NEXT && index_ + 1 < count) ++index_;
        return;
    }
    if (action == VMOD_MENU_BACK) action = back;
    if (action == 0) {
        mounted_ = false;
    } else if (action == back) {
        if (page_ == Page::categories) {
            stock(VMOD_STORE_BACK);
        } else {
            enter(Page::categories);
        }
    } else if (page_ == Page::categories) {
        switch (action) {
        case gadgets: stock(VMOD_STORE_GADGETS); break;
        case tricks: stock(VMOD_STORE_TRICKS); break;
        case gear: enter(Page::gear); break;
        case characters: enter(Page::characters); break;
        default: break;
        }
    } else {
        const auto catalog = entries();
        if (action == apply_item && index_ < catalog.count) {
            const auto value = catalog.values[index_].value;
            if (!equipped(value) || removable(value)) {
                apply(value);
            }
        } else if (action >= pick && action - pick < catalog.count) {
            focused_window();
            if (!carousel_.ignore_click(now_seconds())) {
                index_ = action - pick;
            }
        }
    }
}

bool Store::equipped(std::uint8_t entry) const noexcept {
    const auto outfit = selection_.selected();
    return page_ == Page::characters ? outfit.body() == static_cast<Body>(entry)
                                     : outfit.wearing(static_cast<Item>(entry));
}

bool Store::removable(std::uint8_t entry) const noexcept {
    const auto outfit = selection_.selected();
    return page_ == Page::gear && (outfit.code() & entry) != 0 && (outfit.stock().layers() & entry) == 0;
}

void Store::apply(std::uint8_t entry) noexcept {
    const auto outfit = selection_.selected();
    const auto changing_body = page_ == Page::characters;
    const auto next = changing_body ? transferable_gear_.with_body(static_cast<Body>(entry))
                                    : outfit.toggle(static_cast<Item>(entry));
    if (next == outfit) {
        return;
    }
    save_failed_ = !save_(context_, next);
    if (!save_failed_ && !changing_body) {
        transferable_gear_ = transferable_gear_.toggle(static_cast<Item>(entry));
    }
}

void Store::show(const vmod_menu_surface& surface) {
    const vmod::Translator translator(localization_, vmod::menu_language(api_));
    StoreLayout layout({surface.width, surface.height});
    layout.button(back, VMOD_MENU_ART_BACK, .085, .10, layout.dx(104.), 104.);
    layout.label(translator.text("Back"), .20, .10, .20, 36.);
    auto title = translator.text("Store");
    if (page_ == Page::categories) {
        struct Category {
            std::string_view text;
            uint32_t action;
            uint32_t art;
            double x, y;
        };
        const std::array categories{
            Category{"Gadgets", gadgets, VMOD_MENU_ART_SHOP_GADGETS, .335, .55},
            Category{"Tricks", tricks, VMOD_MENU_ART_SHOP_TRICKS, .665, .55},
            Category{"Gear", gear, VMOD_MENU_ART_SHOP_GEAR, .335, .385},
            Category{"Characters", characters, VMOD_MENU_ART_SHOP_GEAR, .665, .385},
        };
        for (const auto& category : categories) {
            layout.button(category.action, VMOD_MENU_ART_ACTION, category.x, category.y, .305, 94.);
            layout.art(category.art, category.x - .075, category.y, layout.dx(46.), 46.);
            layout.label(translator.text(category.text), category.x + .035, category.y, .22, 28.);
        }
        if (failed_stock_action_) {
            const auto notice = *failed_stock_action_ == VMOD_STORE_BACK
                ? "Could not leave the Store" : "Could not open the Store page";
            layout.label(translator.text(notice), .50, .25, .88, 27.);
        }
    } else {
        title = translator.text(page_ == Page::gear ? "Gear" : "Characters");
        catalog(layout, translator);
    }
    const vmod_styled_menu_page view{vmod::view(title), layout.controls.data(), static_cast<uint32_t>(layout.controls.size()),
                                    action, this, VMOD_MENU_LEGACY_FRAME | VMOD_MENU_NO_BACK | VMOD_MENU_NAVIGATE | VMOD_MENU_CUSTOM_BACK};
    mounted_ = api_.show_styled_menu_page(api_.context, &view) == VMOD_OK;
}

void Store::catalog(StoreLayout& layout, const vmod::Translator& translator) const {
    const auto catalog = entries();
    if (!catalog.count) {
        layout.label(translator.text("This character cannot wear gear"), .50, .48, .88, 27.);
    } else {
        cards(layout, translator, catalog);
        const StoreCarouselGeometry geometry(layout.dimensions);
        const auto left = geometry.x(-StoreCarousel::scroll_half_travel) / layout.dimensions.width;
        const auto right = geometry.x(StoreCarousel::scroll_half_travel) / layout.dimensions.width;
        const auto y = geometry.y(StoreCarousel::scroll_y) / layout.dimensions.height;
        const auto fraction = carousel_.position() / std::max(1., static_cast<double>(catalog.count - 1));
        layout.art(VMOD_MENU_ART_SCROLL_LINE, .5, y, layout.native_dx(1930.), layout.native_size(22.));
        layout.art(VMOD_MENU_ART_SCROLL_THUMB, left + (right - left) * fraction, y,
                   layout.native_dx(113.), layout.native_size(29.));
        const auto entry = catalog.values[index_].value;
        const auto current = equipped(entry);
        const auto can_remove = removable(entry);
        const std::string_view caption = can_remove ? "UNEQUIP"
            : current ? "Selected"
            : page_ == Page::characters ? "Select" : "EQUIP";
        layout.button(apply_item, VMOD_MENU_ART_SHOP_BUY, .915, .10, layout.dx(104.), 104.,
                      !current || can_remove);
        layout.label(translator.text(caption), .80, .10, .20, 36.);
    }
    if (save_failed_) {
        layout.label(translator.text("Could not save"), .50, .295, .88, 27.);
    } else if (selection_.selected() != selection_.active()) {
        layout.label(translator.text("Outfit change pending"), .50, .295, .88, 27.);
    }
}

void Store::cards(StoreLayout& layout, const vmod::Translator& translator, const Entries& entries) const {
    const StoreCarouselGeometry geometry(layout.dimensions);
    const auto spacing = layout.native_dx(StoreCarousel::card_step);
    for (int index = -10; index < static_cast<int>(entries.count) + 10; ++index) {
        const auto x = .5 + (index - carousel_.position()) * spacing;
        if (index >= 0 && index < static_cast<int>(entries.count)) {
            card(layout, translator, entries.values[index], static_cast<std::size_t>(index), x);
        } else {
            layout.art(VMOD_MENU_ART_SHOP_EMPTY, x, geometry.y(15.) / layout.dimensions.height,
                       layout.native_dx(394. * StoreCarousel::normal_scale),
                       layout.native_size(StoreCarousel::card_height * StoreCarousel::normal_scale));
        }
    }
}

void Store::card(StoreLayout& layout, const vmod::Translator& translator, const Entry& entry, std::size_t index, double x) const {
    const StoreCarouselGeometry geometry(layout.dimensions);
    const auto y = geometry.y(StoreCarousel::card_y) / layout.dimensions.height;
    const auto proximity = std::max(0., 1. - std::abs(static_cast<double>(index) - carousel_.position()));
    const auto scale = StoreCarousel::normal_scale
        + (StoreCarousel::selected_scale - StoreCarousel::normal_scale) * proximity;
    const auto width = StoreCarousel::card_width * scale;
    const auto height = StoreCarousel::card_height * scale;
    layout.button(pick + static_cast<uint32_t>(index), VMOD_MENU_ART_SHOP_CARD, x, y,
                  layout.native_dx(width), layout.native_size(height));
    if (entry.artwork != VMOD_MENU_ART_NONE) {
        layout.art(entry.artwork, x, y, layout.native_dx(256. * 1.32 * scale), layout.native_size(226. * 1.32 * scale));
    }
    layout.label(translator.text(entry.caption), x, y - layout.native_dy(height / 2. + 30. * scale), layout.native_dx(width * 1.12),
                 layout.native_size(50. * scale), index == index_ ? selected_color : 0);
    if (equipped(entry.value)) {
        layout.art(VMOD_MENU_ART_SHOP_SELECTED, x + layout.native_dx(136. * scale),
                   y - layout.native_dy(117. * scale), layout.native_dx(104. * scale), layout.native_size(104. * scale));
    }
}

}