#pragma once

#include "store_carousel.hpp"
#include <appearance/outfit.hpp>
#include <vmod/localization.hpp>
#include <vmod/sdk.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace appearance {

class Store final {
public:
    using Save = bool (*)(void*, Outfit) noexcept;

    Store(const vmod_api& api, const vmod::Localization& localization, Selection& selection, Save save, void* context) noexcept
        : api_(api), localization_(localization), selection_(selection), save_(save), context_(context),
          transferable_gear_(selection.selected().with_body(Body::runner)) {}

    void frame();
    void close() noexcept;

private:
    enum class Page { categories, gear, characters };
    struct Entry {
        std::uint8_t value;
        std::string_view caption;
        uint32_t artwork;
    };
    struct Entries {
        std::array<Entry, 6> values{};
        std::size_t count{};
    };
    struct StockHandoff {
        uint32_t action;
        std::chrono::steady_clock::time_point deadline;
    };

    static void VMOD_CALL action(void* context, uint32_t value, vmod_string) noexcept;
    Entries entries() const noexcept;
    void handle(uint32_t action) noexcept;
    void enter(Page page) noexcept;
    void show(const vmod_menu_surface& surface);
    void catalog(class StoreLayout& layout, const vmod::Translator& translator) const;
    void cards(class StoreLayout& layout, const vmod::Translator& translator, const Entries& entries) const;
    void card(class StoreLayout& layout, const vmod::Translator& translator, const Entry& entry, std::size_t index,
              double x) const;
    void stock(uint32_t action) noexcept;
    uintptr_t focused_window() noexcept;
    void move(StoreDimensions dimensions, std::size_t count) noexcept;
    void apply(std::uint8_t entry) noexcept;

    bool equipped(std::uint8_t entry) const noexcept;
    bool removable(std::uint8_t entry) const noexcept;

    const vmod_api& api_;
    const vmod::Localization& localization_;
    Selection& selection_;
    Save save_;
    void* context_;
    Outfit transferable_gear_;
    StoreCarousel carousel_;
    std::optional<uint32_t> focus_generation_;
    std::optional<StockHandoff> stock_handoff_;
    std::optional<uint32_t> failed_stock_action_;
    Page page_ = Page::categories;
    std::size_t index_ = 0;
    bool mounted_ = false;
    bool save_failed_ = false;
};

}