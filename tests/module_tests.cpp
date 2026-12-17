#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <vmod/localization.hpp>
#include <vmod/sdk.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
void check(bool condition, const char* reason) {
    if (!condition) {
        std::cerr << reason << '\n';
        std::exit(EXIT_FAILURE);
    }
}

std::string_view text(vmod_string value) { return {value.data, value.size}; }

std::filesystem::path resource_root;

vmod_status VMOD_CALL resource_path(void*, vmod_string resource, char* output, uint32_t capacity, uint32_t* size) {
    const std::u8string_view relative(reinterpret_cast<const char8_t*>(resource.data), resource.size);
    const auto file = resource_root / std::filesystem::path(relative);
    if (!std::filesystem::is_regular_file(file)) return VMOD_NOT_FOUND;
    const auto path = file.u8string();
    *size = static_cast<uint32_t>(path.size() + 1);
    if (capacity < *size) return VMOD_BUFFER_TOO_SMALL;
    std::memcpy(output, path.c_str(), *size);
    return VMOD_OK;
}

void check_shipped_locales() {
    std::vector<std::string> problems;
    const auto localization = vmod::Localization::load_directory(resource_root / "locales", problems);
    check(problems.empty(), "Every shipped locale file loads");
    const auto* english = localization.find_language("eng");
    check(english && !english->empty(), "English locale lists every Store text");
    for (const auto& [source, translation] : *english) check(source == translation, "English locale repeats its source text");
    for (const auto& language : localization.language_codes()) {
        check(vmod::language_coverage(localization, language).unknown.empty(), "Locale files contain only known Store texts");
    }
    check(vmod::language_coverage(localization, "rus").missing.empty(), "Russian locale is complete");
    check(vmod::Translator(localization, "ger").text("Store") == "Shop", "German Store title is preserved");
}

struct Host {
    struct Subscription {
        vmod_event_callback callback{};
        void* context{};
    };

    std::string outfit = "82";
    std::array<char, 5> language{'e', 'n', 'g', 0, 0};
    std::string saved;
    std::array<Subscription, 24> subscriptions{};
    vmod_menu_surface surface{};
    vmod_menu_callback action{};
    void* action_context{};
    std::string title;
    std::vector<vmod_styled_menu_control> controls;
    std::deque<std::string> control_texts;
    vmod_player_model requested{};
    unsigned added{}, removed{}, models{}, prices{};
    unsigned rejected_models{}, stock_calls{};
    bool free_store{};
    uint32_t fail_event{}, stock_action{};
    vmod_status surface_status = VMOD_OK;
    vmod_status stock_status = VMOD_OK;
    vmod_status save_status = VMOD_OK;
    vmod_status scene_status = VMOD_OK;
    uint32_t scene_state = VMOD_SCENE_MENU;

    void event(uint32_t kind, uint64_t generation = 1) const {
        const auto subscription = subscriptions.at(kind);
        check(subscription.callback != nullptr, "Subscribed to event");
        const vmod_event data{sizeof(vmod_event), kind, generation, 0};
        subscription.callback(subscription.context, &data);
    }

    void show(uint32_t screen) {
        surface.screen = screen;
        surface.width = 1360.f;
        surface.height = 768.f;
        event(VMOD_EVENT_FRAME);
    }

    void click(uint32_t id) const {
        check(action != nullptr, "Native Store owns the menu");
        action(action_context, id, {});
    }

    const auto& control(uint32_t id) const {
        const auto match = std::ranges::find(controls, id, &vmod_styled_menu_control::action);
        check(match != controls.end(), "Native control is present");
        return *match;
    }

    auto artwork(uint32_t id) const { return std::ranges::count(controls, id, &vmod_styled_menu_control::artwork); }
    auto captions(std::string_view caption) const {
        return std::ranges::count_if(controls, [&](const auto& control) { return text(control.text) == caption; });
    }

    static vmod_status VMOD_CALL get_setting(void* ctx, vmod_string name, char* output, uint32_t capacity,
                                             uint32_t* size) {
        const auto outfit = static_cast<Host*>(ctx)->outfit;
        check(text(name) == "outfit", "Read the outfit setting");
        *size = static_cast<uint32_t>(outfit.size() + 1);
        if (capacity < *size) { return VMOD_BUFFER_TOO_SMALL; }
        std::memcpy(output, outfit.data(), outfit.size());
        output[outfit.size()] = '\0';
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL subscribe(void* ctx, uint32_t event, vmod_event_callback callback, void* data,
                                           vmod_token* token) {
        auto& host = *static_cast<Host*>(ctx);
        if (event == host.fail_event) { return VMOD_LIMIT; }
        check(event < host.subscriptions.size() && callback && data, "Register a lifecycle callback");
        host.subscriptions[event] = {callback, data};
        *token = ++host.added;
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL remove(void* ctx, vmod_token token) {
        auto& host = *static_cast<Host*>(ctx);
        check(token > 0 && token <= host.added, "Only remove owned tokens");
        ++host.removed;
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL save(void* ctx, vmod_string content) {
        auto& host = *static_cast<Host*>(ctx);
        if (host.save_status == VMOD_OK) {
            host.saved = text(content);
            host.outfit = text(content).substr(std::string_view{"{\"outfit\":"}.size());
            host.outfit.pop_back();
        }
        return host.save_status;
    }

    static vmod_status VMOD_CALL model(void* ctx, const vmod_player_model* value) {
        auto& host = *static_cast<Host*>(ctx);
        check(value != nullptr, "Publish a concrete outfit");
        ++host.models;
        if (host.rejected_models) {
            --host.rejected_models;
            return VMOD_LIMIT;
        }
        host.requested = *value;
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL game_window(void*, uintptr_t* window) {
        *window = 0;
        return VMOD_NOT_FOUND;
    }

    static vmod_status VMOD_CALL menu_language(void* ctx, char* language) {
        const auto& code = static_cast<Host*>(ctx)->language;
        std::memcpy(language, code.data(), code.size());
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL store_prices(void* ctx, uint32_t enabled) {
        auto& host = *static_cast<Host*>(ctx);
        check(enabled <= 1, "Set or release free stock Store items");
        host.free_store = enabled != 0;
        ++host.prices;
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL menu_page(void* ctx, const vmod_styled_menu_page* page) {
        auto& host = *static_cast<Host*>(ctx);
        host.controls.clear();
        host.control_texts.clear();
        if (!page) {
            host.title.clear();
            host.action = nullptr;
            host.action_context = nullptr;
            return VMOD_OK;
        }
        check(page->flags == (VMOD_MENU_LEGACY_FRAME | VMOD_MENU_NO_BACK | VMOD_MENU_NAVIGATE | VMOD_MENU_CUSTOM_BACK), "Use the legacy frame and Back");
        check(page->controls && page->count && page->callback && page->userdata, "Present native controls");
        host.title = text(page->title);
        host.action = page->callback;
        host.action_context = page->userdata;
        host.controls.assign(page->controls, page->controls + page->count);
        for (auto& control : host.controls) {
            const auto& copied = host.control_texts.emplace_back(text(control.text));
            control.text = vmod::view(copied);
        }
        return VMOD_OK;
    }

    static vmod_status VMOD_CALL menu_surface(void* ctx, vmod_menu_surface* value) {
        const auto& host = *static_cast<Host*>(ctx);
        *value = host.surface;
        return host.surface_status;
    }

    static vmod_status VMOD_CALL scene_frame(void* ctx, vmod_scene_frame* value) {
        const auto& host = *static_cast<Host*>(ctx);
        value->state = host.scene_state;
        return host.scene_status;
    }

    static vmod_status VMOD_CALL stock_command(void* ctx, uint32_t action) {
        auto& host = *static_cast<Host*>(ctx);
        ++host.stock_calls;
        host.stock_action = action;
        if (host.stock_status == VMOD_OK) {
            menu_page(ctx, nullptr);
        }
        return host.stock_status;
    }

    vmod_api api() {
        vmod_api value{};
        value.abi_version = VMOD_ABI_VERSION;
        value.size = sizeof(value);
        value.capabilities = VMOD_CAP_MENU_LAYOUT | VMOD_CAP_SAVE_SETTINGS | VMOD_CAP_PLAYER_MODEL | VMOD_CAP_GAME_WINDOW
            | VMOD_CAP_STYLED_MENU | VMOD_CAP_STORE_PRICES | VMOD_CAP_SCENE;
        value.context = this;
        value.get_setting = get_setting;
        value.subscribe = subscribe;
        value.remove = remove;
        value.save_settings = save;
        value.set_player_model = model;
        value.get_game_window = game_window;
        value.show_styled_menu_page = menu_page;
        value.get_menu_surface = menu_surface;
        value.get_scene_frame = scene_frame;
        value.invoke_store_action = stock_command;
        value.get_menu_language = menu_language;
        value.set_store_prices = store_prices;
        value.resource_path = resource_path;
        return value;
    }
};

void check_stock_handoff(Host& host) {
    host.stock_status = VMOD_NOT_FOUND;
    host.click(2001);
    host.event(VMOD_EVENT_FRAME);
    check(host.action && host.captions("Could not open the Store page") == 1,
          "A rejected stock action leaves the category page usable and shows a notice");
    host.stock_status = VMOD_OK;

    const auto old_action = host.action;
    const auto old_context = host.action_context;
    host.click(2001);
    check(!host.action, "Release the overlay when the native handoff is accepted");
    const auto calls = host.stock_calls;
    old_action(old_context, 2002, {});
    host.event(VMOD_EVENT_FRAME);
    check(!host.action && host.stock_calls == calls,
          "Wait through a delayed transition without remounting or dispatching a stale overlay action");
    host.show(VMOD_MENU_SCREEN_MAIN);
    host.show(VMOD_MENU_SCREEN_STORE);
    check(host.action && host.captions("Could not open the Store page") == 0,
          "Immediately remount a clean category page on return after an observed departure");

    host.click(static_cast<uint32_t>(VMOD_MENU_BACK));
    host.event(VMOD_EVENT_FRAME);
    check(!host.action && host.stock_action == VMOD_STORE_BACK, "Use native Back while waiting for Store to close");
    std::this_thread::sleep_for(std::chrono::milliseconds{1100});
    host.event(VMOD_EVENT_FRAME);
    check(host.action && host.captions("Could not leave the Store") == 1 && host.stock_calls == calls + 1,
          "Recover from a native no-op and let the player retry without automatic resubmission");
    host.click(2002);
    host.surface_status = VMOD_NOT_FOUND;
    host.event(VMOD_EVENT_FRAME);
    check(!host.action, "Keep the overlay closed while a stock submenu owns the surface");
    host.surface_status = VMOD_OK;
    host.show(VMOD_MENU_SCREEN_STORE);
    check(host.action && host.captions("Could not leave the Store") == 0,
          "Returning from a native submenu clears the previous attempt");
}

void check_gear_entries(Host& host, uint32_t body) {
    struct GearCard {
        std::string_view caption;
        uint32_t art;
    };
    constexpr std::array cards{
        GearCard{"Cap", VMOD_MENU_ART_GEAR_CAP},
        GearCard{"Shorts", VMOD_MENU_ART_GEAR_SHORTS},
        GearCard{"Scarf", VMOD_MENU_ART_GEAR_SCARF},
        GearCard{"Shirt", VMOD_MENU_ART_SHOP_GEAR},
        GearCard{"Alternate shirt", VMOD_MENU_ART_SHOP_GEAR},
    };
    const auto first = body == VMOD_MODEL_HELPER ? size_t{1} : size_t{0};
    const auto count = cards.size() - first;
    check(static_cast<size_t>(host.artwork(VMOD_MENU_ART_SHOP_CARD)) == count,
          "Gear shows only items that can be changed on the body");
    check(host.captions("Hair") == 0, "Permanent hair has no Gear card");
    for (size_t index = 0; index < cards.size(); ++index) {
        const auto& [caption, art] = cards[index];
        check(host.captions(caption) == (index >= first ? 1 : 0), "Each available item has exactly one caption");
        if (index >= first) {
            const auto& card = host.control(2020 + static_cast<uint32_t>(index - first));
            const auto pictures = std::ranges::count_if(host.controls, [&](const auto& control) {
                return control.artwork == art && control.x == card.x && control.y == card.y;
            });
            check(pictures == 1, "Each available item has exactly one corresponding picture");
        }
    }
}

void check_store(Host& host) {
    host.show(VMOD_MENU_SCREEN_OPTIONS);
    check(!host.action, "Appearance never mounts on Options");
    host.show(VMOD_MENU_SCREEN_STORE);
    const auto& gear = host.control(2003);
    check(host.title == "Store" && host.controls.size() == 14, "Store opens four categories");
    check(gear.x == .335f && gear.y == .615f && gear.width == .305f && gear.height == 94.f,
          "Preserve the original category positions and size");
    check(host.control(2000).artwork == VMOD_MENU_ART_BACK && host.control(2000).y == .90f,
          "Use stock Back artwork and position");
    for (const auto [action, command] : std::array{
        std::pair{2001u, uint32_t{VMOD_STORE_GADGETS}}, std::pair{2002u, uint32_t{VMOD_STORE_TRICKS}},
        std::pair{2000u, uint32_t{VMOD_STORE_BACK}},
    }) {
        host.click(action);
        check(host.stock_action == command, "Delegate stock pages and Back to Vector");
        host.show(VMOD_MENU_SCREEN_MAIN);
        check(!host.action, "Leaving Store restores the stock screen");
        host.show(VMOD_MENU_SCREEN_STORE);
    }
    check_stock_handoff(host);

    host.click(2003);
    host.event(VMOD_EVENT_FRAME);
    check(host.title == "Gear", "Show the mod Gear page");
    check_gear_entries(host, VMOD_MODEL_HELPER);
    check(host.artwork(VMOD_MENU_ART_GEAR_CAP) == 0 && host.artwork(VMOD_MENU_ART_GEAR_SHORTS) == 1
        && host.artwork(VMOD_MENU_ART_GEAR_SCARF) == 1, "Hide the stock cap and use the original gear thumbnails");
    check(host.artwork(VMOD_MENU_ART_SCROLL_LINE) == 1 && host.artwork(VMOD_MENU_ART_SCROLL_THUMB) == 1,
          "Place the native track and thumb below the cards");
    check(host.artwork(VMOD_MENU_ART_SHOP_EMPTY) == 20, "Retain the native ten decorative empty slots at each end");
    for (const auto& control : host.controls) {
        if (control.artwork == VMOD_MENU_ART_SHOP_EMPTY) {
            check(control.kind == VMOD_MENU_LABEL && control.action == 0, "Empty slots have no selection or purchase action");
        }
        if (control.artwork == VMOD_MENU_ART_SCROLL_THUMB) {
            check(std::abs(control.x * 1360.f - 380.f) < .01f
                && std::abs(control.width * 1360.f - 56.5f) < .01f
                && std::abs(control.height - 14.5f) < .01f, "Use the observed native thumb bounds at the first real item");
        }
    }
    check(!(host.control(2007).flags & VMOD_MENU_DISABLED), "The first visible item can be equipped");
    host.click(2000);
    host.event(VMOD_EVENT_FRAME);
    check(host.title == "Store", "Catalog Back returns to the four categories");

    host.language = {'r', 'u', 's', 0, 0};
    host.click(2004);
    host.event(VMOD_EVENT_FRAME);
    check(host.title == "Персонажи" && host.artwork(VMOD_MENU_ART_SHOP_CARD) == 3, "Localized Characters strip");
    check(std::ranges::any_of(host.controls, [](const auto& control) { return text(control.text) == "Революционерка"; }),
          "Translate the added character caption in Russian");
    const auto& helper = host.control(2021);
    check(helper.x == .5f && std::abs(helper.width * 1360.f - 202.65f) < .01f, "Center the selected card at the native Tricks size");
    host.click(2022);
    host.event(VMOD_EVENT_FRAME);
    check(!(host.control(2007).flags & VMOD_MENU_DISABLED), "Enable selection without a main-menu-ready event");
    host.click(2007);
    check(host.saved == "{\"outfit\":83}" && host.requested.body == VMOD_MODEL_GIRL && host.models == 2,
          "Submit Revolution Girl with alternate shirt and scarf before the next frame");
    host.click(2021);
    host.save_status = VMOD_LIMIT;
    host.click(2007);
    check(host.outfit == "83", "A rejected save leaves the persisted outfit selected");
    host.save_status = VMOD_OK;
    host.click(2007);
    check(host.saved == "{\"outfit\":82}" && host.requested.body == VMOD_MODEL_HELPER,
          "Carry alternate shirt and scarf back to Helper");
    const auto menu_models = host.models;
    host.scene_state = VMOD_SCENE_PLAYING;
    host.event(VMOD_EVENT_LEVEL_READY, 2);
    check(!host.action && host.models == menu_models, "Close the Store and keep its accepted outfit on level entry");
    host.show(VMOD_MENU_SCREEN_STORE);
    host.click(2004);
    host.click(2020);
    host.event(VMOD_EVENT_FRAME);
    check(!(host.control(2007).flags & VMOD_MENU_DISABLED), "A reachable Store still accepts a choice during gameplay");
    host.click(2007);
    check(host.outfit == "80" && host.models == menu_models, "Persist the carried gear without changing the live model");
    host.event(VMOD_EVENT_FRAME);
    const auto hint = std::ranges::find_if(host.controls, [](const auto& control) {
        return text(control.text) == "Костюм ещё не применён";
    });
    check(hint != host.controls.end() && hint->font_size >= 27.f, "Show a readable pending notice");
    host.click(2022);
    host.click(2007);
    for (const auto state : {VMOD_SCENE_PAUSED, VMOD_SCENE_LOADING, VMOD_SCENE_PLAYING, VMOD_SCENE_DEAD, VMOD_SCENE_FINISHED}) {
        host.scene_state = state;
        if (state == VMOD_SCENE_PLAYING) host.event(VMOD_EVENT_LEVEL_READY, 3);
        host.show(VMOD_MENU_SCREEN_NONE);
        check(host.models == menu_models, "Keep the live model through pause, loading, restart, death and finish");
    }

    host.scene_state = VMOD_SCENE_MENU;
    host.scene_status = VMOD_NOT_FOUND;
    host.show(VMOD_MENU_SCREEN_MAIN);
    check(host.models == menu_models, "An unavailable scene cannot activate a pending outfit");
    host.scene_status = VMOD_OK;
    host.rejected_models = 1;
    host.event(VMOD_EVENT_FRAME);
    host.event(VMOD_EVENT_FRAME);
    check(host.outfit == "83" && host.requested.body == VMOD_MODEL_HELPER && host.models == menu_models + 1,
          "A rejected submission keeps the latest saved choice and last accepted outfit without retrying every frame");
    host.scene_state = VMOD_SCENE_LOADING;
    host.event(VMOD_EVENT_LEVEL_LOADING, 4);
    host.scene_state = VMOD_SCENE_MENU;
    host.event(VMOD_EVENT_FRAME);
    check(host.requested.body == VMOD_MODEL_GIRL
        && host.requested.layers == (VMOD_MODEL_LAYER_2 | VMOD_MODEL_SCARF | VMOD_MODEL_TAIL)
        && host.models == menu_models + 2,
          "Submit the latest pending outfit when the frontend is observed again");
    host.scene_state = VMOD_SCENE_PLAYING;
    host.event(VMOD_EVENT_LEVEL_READY, 5);
    check(host.models == menu_models + 2, "Carry the accepted request into the next level");
}

void check_restarted_profile(Host& host) {
    check(host.outfit == "83" && host.requested.body == VMOD_MODEL_GIRL,
          "Reload the one persisted outfit after restarting the module");
    host.scene_state = VMOD_SCENE_MENU;
    host.show(VMOD_MENU_SCREEN_STORE);
    host.click(2003);
    host.event(VMOD_EVENT_FRAME);
    check_gear_entries(host, VMOD_MODEL_GIRL);
    host.click(static_cast<uint32_t>(VMOD_MENU_BACK));
    host.event(VMOD_EVENT_FRAME);
    host.click(2004);
    host.event(VMOD_EVENT_FRAME);
    host.click(static_cast<uint32_t>(VMOD_MENU_PREVIOUS));
    host.click(2007);
    check(host.outfit == "82", "Carry reloaded alternate shirt and scarf to Helper");
    host.click(static_cast<uint32_t>(VMOD_MENU_NEXT));
    host.click(2007);
    check(host.outfit == "83", "Navigate and carry the selected gear using Platform menu actions");
    host.click(2000);
    host.event(VMOD_EVENT_FRAME);
    host.click(2003);
    host.event(VMOD_EVENT_FRAME);
    check_gear_entries(host, VMOD_MODEL_GIRL);
    host.click(2000);
    host.event(VMOD_EVENT_FRAME);
    host.click(2004);
    host.event(VMOD_EVENT_FRAME);
    host.click(2020);
    host.click(2007);
    host.click(2000);
    host.event(VMOD_EVENT_FRAME);
    host.click(2003);
    host.event(VMOD_EVENT_FRAME);
    check_gear_entries(host, VMOD_MODEL_RUNNER);
}

void check_character_gear_transfer(vmod_start_fn start, vmod_stop_fn stop) {
    constexpr std::array<uint32_t, 3> bodies{VMOD_MODEL_RUNNER, VMOD_MODEL_HELPER, VMOD_MODEL_GIRL};
    constexpr auto helper_defaults = VMOD_MODEL_CAP | VMOD_MODEL_SHIRT;
    unsigned checked{};
    for (unsigned code = 0; code < 128; ++code) {
        const auto body = code & 3u;
        const auto layers = code & ~3u;
        if (body == VMOD_MODEL_HUNTER || (layers & 24u) == 24u
            || (body == VMOD_MODEL_HELPER && (layers & 12u))) {
            continue;
        }
        Host host;
        host.outfit = std::to_string(code);
        auto api = host.api();
        check(start(&api) == VMOD_OK, "Load every allowed personal outfit");
        const auto model_layers = [&](uint32_t character, uint32_t overrides) {
            if (character == VMOD_MODEL_GIRL) return overrides | VMOD_MODEL_TAIL;
            if (character == VMOD_MODEL_HELPER) {
                return overrides | VMOD_MODEL_CAP | ((overrides & VMOD_MODEL_LAYER_2) ? 0u : VMOD_MODEL_SHIRT);
            }
            return overrides;
        };
        check(host.requested.body == body && host.requested.layers == model_layers(body, layers),
              "Preserve the body and effective gear of every personal profile");
        host.show(VMOD_MENU_SCREEN_STORE);
        host.click(2004);
        host.event(VMOD_EVENT_FRAME);
        const auto original_index = body == VMOD_MODEL_RUNNER ? 0u : body - 1;
        check(host.control(2020 + original_index).x == .5f, "Center every equipped character including layered profiles");
        for (unsigned index = 0; index < bodies.size(); ++index) {
            if (index == original_index) continue;
            host.click(2020 + index);
            host.save_status = VMOD_LIMIT;
            host.click(2007);
            host.event(VMOD_EVENT_FRAME);
            check(host.outfit == std::to_string(code) && host.requested.body == body
                && host.requested.layers == model_layers(body, layers) && host.captions("Could not save") == 1,
                "A failed character change preserves the full profile and live model");
            host.save_status = VMOD_OK;
            host.click(2007);
            const auto target = bodies[index];
            const auto target_layers = target == VMOD_MODEL_HELPER ? layers & ~helper_defaults : layers;
            check(host.outfit == std::to_string(target | target_layers) && host.requested.body == target
                && host.requested.layers == model_layers(target, target_layers),
                "Keep current optional gear and apply target defaults");
            host.click(2020 + original_index);
            host.click(2007);
            check(host.outfit == std::to_string(code) && host.requested.body == body
                && host.requested.layers == model_layers(body, layers),
                "A character's defaults cannot erase gear that was explicitly chosen");
        }
        host.click(2000);
        host.event(VMOD_EVENT_FRAME);
        host.click(2003);
        host.event(VMOD_EVENT_FRAME);
        check_gear_entries(host, body);
        stop();
        check(host.removed == host.added && !host.free_store && !host.action,
              "Repeated profile tests release all Store ownership");
        ++checked;
    }
    check(checked == 56, "Exercise all 56 personal outfits without the reserved Hunter byte");
}

void check_gear_edits_on_helper(vmod_start_fn start, vmod_stop_fn stop) {
    Host host;
    host.outfit = "12";
    auto api = host.api();
    check(start(&api) == VMOD_OK, "Start with a Cap and Shirt on Runner");
    host.show(VMOD_MENU_SCREEN_STORE);

    const auto select_body = [&](uint32_t card, std::string_view expected) {
        host.click(2004);
        host.event(VMOD_EVENT_FRAME);
        host.click(card);
        host.click(2007);
        check(host.outfit == expected, "Switch bodies with the latest explicitly selected gear");
        host.click(2000);
    };
    const auto edit_gear = [&](uint32_t card) {
        host.click(2003);
        host.event(VMOD_EVENT_FRAME);
        host.click(card);
        host.click(2007);
        host.click(2000);
    };

    select_body(2021, "2");
    host.save_status = VMOD_LIMIT;
    edit_gear(2023);
    check(host.outfit == "2", "A rejected alternate shirt edit preserves Helper's selected outfit");
    host.save_status = VMOD_OK;
    select_body(2022, "15");
    select_body(2021, "2");
    edit_gear(2023);
    check(host.outfit == "18", "Replace the stock shirt with the alternate shirt");
    select_body(2020, "20");
    select_body(2021, "18");
    edit_gear(2022);
    check(host.outfit == "2", "Select the stock shirt again");
    select_body(2020, "12");
    edit_gear(2020);
    check(host.outfit == "8", "Unequip the cap on Runner");
    select_body(2021, "2");
    select_body(2022, "11");
    stop();
}
}

int main(int argc, char** argv) {
    check(argc == 3, "Expected mod.dll and the resource directory");
    resource_root = argv[2];
    check_shipped_locales();
    const auto dll = LoadLibraryA(argv[1]);
    check(dll != nullptr, "Load Windows x86 DLL");
    const auto start = reinterpret_cast<vmod_start_fn>(GetProcAddress(dll, "vmod_start"));
    const auto stop = reinterpret_cast<vmod_stop_fn>(GetProcAddress(dll, "vmod_stop"));
    check(start && stop, "Undecorated entry points");

    Host host;
    auto api = host.api();
    auto old_api = api;
    old_api.size = offsetof(vmod_api, show_styled_menu_page);
    check(start(&old_api) == VMOD_NOT_SUPPORTED && host.added == 0, "Reject the old SDK table");
    host.fail_event = VMOD_EVENT_LEVEL_READY;
    check(start(&api) == VMOD_LIMIT && host.removed == host.added && host.models == 0 && host.prices == 0,
          "Roll back failed start");
    host.fail_event = 0;
    check(start(&api) == VMOD_OK && host.models == 1 && host.free_store && host.prices == 1,
          "Start the module and request free stock Store items");
    check(host.requested.body == VMOD_MODEL_HELPER
        && host.requested.layers == (VMOD_MODEL_CAP | VMOD_MODEL_LAYER_2 | VMOD_MODEL_SCARF), "Send effective layers");
    check(start(&api) == VMOD_DUPLICATE && host.models == 1, "Start only one instance");
    check_store(host);
    stop();
    check(host.removed == host.added && !host.action && !host.free_store && host.prices == 2,
          "Release page, prices and registrations at shutdown");

    host.language = {'e', 'n', 'g', 0, 0};
    check(start(&api) == VMOD_OK, "Restart with the same profile");
    check_restarted_profile(host);
    stop();

    for (const auto saved : {"0", "1", "2", "3"}) {
        host.outfit = saved;
        host.saved.clear();
        host.scene_state = VMOD_SCENE_MENU;
        check(start(&api) == VMOD_OK, "Load each stock profile including legacy Hunter");
        const auto expected = saved[0] == '1' ? VMOD_MODEL_RUNNER : static_cast<unsigned>(saved[0] - '0');
        check(host.requested.body == expected, "A legacy Hunter profile requests Runner instead");
        host.show(VMOD_MENU_SCREEN_STORE);
        host.click(2004);
        host.event(VMOD_EVENT_FRAME);
        check(host.artwork(VMOD_MENU_ART_SHOP_CARD) == 3 && host.captions("Hunter") == 0,
              "Characters contains exactly three choices and no Hunter");
        const auto selected_index = expected == VMOD_MODEL_RUNNER ? 0u : expected - 1;
        check(host.control(2020 + selected_index).x == .5f,
              "Center the selected body after filtering out Hunter");
        host.click(2023);
        host.click(2007);
        check(host.saved.empty() && host.requested.body == expected,
              "An obsolete fourth card cannot change or save the outfit");
        host.click(2020);
        host.click(2007);
        host.click(static_cast<uint32_t>(VMOD_MENU_NEXT));
        host.click(2007);
        check(host.outfit == "2" && host.requested.body == VMOD_MODEL_HELPER,
              "Next after Runner selects Helper without a hidden Hunter slot");
        host.click(static_cast<uint32_t>(VMOD_MENU_NEXT));
        host.click(2007);
        check(host.outfit == "3" && host.requested.body == VMOD_MODEL_GIRL,
              "The final visible card selects Revolution Girl");
        stop();
    }

    host.outfit = "255";
    check(start(&api) == VMOD_OK && host.requested.body == VMOD_MODEL_RUNNER && host.requested.layers == 0,
          "Recover invalid saved outfits with Runner");
    stop();
    check_character_gear_transfer(start, stop);
    check_gear_edits_on_helper(start, stop);
    FreeLibrary(dll);
}