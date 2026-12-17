#include <cstdio>
#include <exception>
#include "store.hpp"

#include <vmod/sdk.hpp>

#include <charconv>
#include <memory>

namespace {
using namespace appearance;

static_assert(static_cast<unsigned>(Body::runner) == VMOD_MODEL_RUNNER
    && static_cast<unsigned>(Body::hunter) == VMOD_MODEL_HUNTER
    && static_cast<unsigned>(Body::helper) == VMOD_MODEL_HELPER
    && static_cast<unsigned>(Body::girl) == VMOD_MODEL_GIRL);
static_assert(static_cast<unsigned>(Item::cap) == VMOD_MODEL_CAP
    && static_cast<unsigned>(Item::shirt) == VMOD_MODEL_SHIRT
    && static_cast<unsigned>(Item::layer_2) == VMOD_MODEL_LAYER_2
    && static_cast<unsigned>(Item::shorts) == VMOD_MODEL_SHORTS
    && static_cast<unsigned>(Item::scarf) == VMOD_MODEL_SCARF
    && static_cast<unsigned>(Item::tail) == VMOD_MODEL_TAIL);

constexpr auto setting = "outfit";
constexpr auto required = VMOD_CAP_SAVE_SETTINGS | VMOD_CAP_PLAYER_MODEL | VMOD_CAP_GAME_WINDOW | VMOD_CAP_STYLED_MENU
    | VMOD_CAP_SCENE;

void log(const vmod_api& api, std::string_view message) noexcept {
    if (api.log) {
        api.log(api.context, vmod::view(message));
    }
}

Outfit load_outfit(const vmod_api& api) noexcept {
    std::array<char, 4> value{};
    uint32_t length{};
    if (api.get_setting(api.context, vmod::view(setting), value.data(), value.size(), &length) == VMOD_OK
        && length >= 2 && length <= value.size() && value[length - 1] == '\0') {
        unsigned code{};
        const auto end = value.data() + length - 1;
        const auto result = std::from_chars(value.data(), end, code);
        if (result.ec == std::errc{} && result.ptr == end) {
            if (const auto outfit = decode(code); outfit && selectable(outfit->body())) {
                return *outfit;
            }
        }
    }
    log(api, "Vector Appearance: invalid profile outfit, using Runner");
    return *decode(0);
}

class Module final {
public:
    explicit Module(const vmod_api& api) noexcept
        : api_(api), localization_(vmod::load_localization(api)), selection_(load_outfit(api)),
          store_(api, localization_, selection_, save_outfit, this) {}

    ~Module() {
        store_.close();
        if (store_prices_) {
            if (api_.set_store_prices(api_.context, 0) != VMOD_OK)
                log(api_, "Vector Appearance failed to release Store prices.");
        }
    }

    vmod_status start() noexcept {
        vmod_status status = VMOD_OK;
        for (size_t index = 0; index < lifecycle.size(); ++index) {
            vmod_token token{};
            status = api_.subscribe(api_.context, lifecycle[index], event, this, &token);
            if (status != VMOD_OK) {
                return status;
            }
            subscriptions_[index] = vmod::Registration(api_, token);
        }
        status = request_model(selection_.active());
        if (status == VMOD_OK && vmod::supports(&api_, VMOD_CAP_STORE_PRICES) && api_.set_store_prices) {
            store_prices_ = api_.set_store_prices(api_.context, 1) == VMOD_OK;
        }
        return status;
    }

private:
    static constexpr std::array lifecycle{VMOD_EVENT_LEVEL_LOADING, VMOD_EVENT_LEVEL_READY,
        VMOD_EVENT_LEVEL_UNLOADED, VMOD_EVENT_PLAYER_DIED, VMOD_EVENT_FRAME};

    vmod_status request_model(Outfit outfit) const noexcept {
        const vmod_player_model model{static_cast<uint32_t>(outfit.body()), outfit.layers()};
        return api_.set_player_model(api_.context, &model);
    }

    void activate_in_menu() noexcept {
        if (selection_.selected() == selection_.active()) {
            return;
        }
        vmod_scene_frame scene{};
        if (api_.get_scene_frame(api_.context, &scene) != VMOD_OK) {
            return;
        }
        if (scene.state != VMOD_SCENE_MENU) {
            attempted_in_menu_ = false;
            return;
        }
        if (attempted_in_menu_) {
            return;
        }
        attempted_in_menu_ = true;
        if (request_model(selection_.selected()) == VMOD_OK) {
            selection_.activate();
        } else {
            log(api_, "Vector Appearance: platform rejected the selected outfit");
        }
    }

    static void VMOD_CALL event(void* context, const vmod_event* value) noexcept {
        if (value && value->size >= sizeof(vmod_event)) {
            static_cast<Module*>(context)->on_event(value->kind);
        }
    }

    void on_event(uint32_t kind) noexcept {
        switch (kind) {
        case VMOD_EVENT_LEVEL_READY:
        case VMOD_EVENT_LEVEL_LOADING:
        case VMOD_EVENT_LEVEL_UNLOADED:
        case VMOD_EVENT_PLAYER_DIED:
            attempted_in_menu_ = false;
            store_.close();
            break;
        case VMOD_EVENT_FRAME:
            activate_in_menu();
            try {
                store_.frame();
                frame_failed_ = false;
            } catch (const std::exception& error) {
                frame_failure(error.what());
            } catch (...) {
                frame_failure("Unknown exception");
            }
            break;
        default:
            break;
        }
    }

    static bool save_outfit(void* context, Outfit outfit) noexcept {
        auto& self = *static_cast<Module*>(context);
        if (!selectable(outfit.body())) {
            return false;
        }
        char json[16] = "{\"outfit\":";
        constexpr size_t prefix_length = sizeof("{\"outfit\":") - 1;
        const auto number = std::to_chars(json + prefix_length, json + sizeof(json) - 1,
                                          static_cast<unsigned>(outfit.code()));
        *number.ptr = '}';
        const std::string_view object(json, number.ptr + 1);
        if (self.api_.save_settings(self.api_.context, vmod::view(object)) != VMOD_OK) {
            return false;
        }
        self.selection_.select(outfit);
        self.attempted_in_menu_ = false;
        self.activate_in_menu();
        return true;
    }

    void frame_failure(const char* detail) noexcept {
        store_.close();
        if (frame_failed_) return;
        frame_failed_ = true;
        char message[384]{};
        std::snprintf(message, sizeof(message), "Vector Appearance native Store presentation failed (%s)", detail);
        log(api_, message);
    }

    bool frame_failed_{};
    const vmod_api& api_;
    vmod::Localization localization_;
    Selection selection_;
    Store store_;
    bool store_prices_ = false;
    bool attempted_in_menu_ = false;
    std::array<vmod::Registration, lifecycle.size()> subscriptions_;
};

std::unique_ptr<Module> module;

}

extern "C" vmod_status VMOD_CALL vmod_start(const vmod_api* api) noexcept {
    if (!vmod::supports(api, required | VMOD_CAP_MENU_LAYOUT) || !api->get_setting || !api->subscribe || !api->remove
        || !api->save_settings || !api->set_player_model || !api->get_menu_language || !api->get_game_window
        || !api->show_styled_menu_page || !api->get_menu_surface || !api->invoke_store_action || !api->get_scene_frame) {
        return VMOD_NOT_SUPPORTED;
    }
    if (module) {
        return VMOD_DUPLICATE;
    }
    try {
        auto candidate = std::make_unique<Module>(*api);
        const auto status = candidate->start();
        if (status == VMOD_OK) {
            module = std::move(candidate);
        }
        return status;
    } catch (...) {
        return VMOD_START_FAILED;
    }
}

extern "C" void VMOD_CALL vmod_stop() noexcept {
    module.reset();
}