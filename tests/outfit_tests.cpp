#include <appearance/outfit.hpp>

#include <cstdlib>
#include <iostream>
#include <string_view>
#include "../src/store_carousel.hpp"
#include <cmath>
#include <limits>

using namespace appearance;
using namespace std::string_view_literals;

namespace {
void check(bool condition, const char* reason) {
    if (!condition) {
        std::cerr << reason << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void catalog() {
    check(resources(*decode(0)) == Recipe{"0.xml", "1.xml"}, "Runner recipe");
    check(resources(*decode(1)) == Recipe{"0.xml", "hunter.xml"}, "Hunter recipe");
    check(resources(*decode(2)) == Recipe{"0.xml", "helper.xml", "GEAR_CAP.xml", "shirt.xml"}, "Helper defaults");
    check(resources(*decode(3)) == Recipe{"0.xml", "revolution_girl.xml", "tail.xml"}, "Girl defaults");
    check(resources(*decode(82)) == Recipe{"0.xml", "helper.xml", "GEAR_CAP.xml", "GEAR_SCARF.xml", "2.xml"},
          "Top overrides the default and keeps layer order");
    check(resources(*decode(100)) == Recipe{"0.xml", "1.xml", "GEAR_CAP.xml", "GEAR_SHORTS.xml", "GEAR_SCARF.xml"},
          "Runner with cap, shorts and scarf");
}

void wire_codes() {
    for (unsigned code = 0; code < 256; ++code) {
        const auto body = code & 3;
        const bool allowed = (code & 24) != 24
            && (code & 128) == 0
            && (body != 1 || code == 1)
            && (body != 2 || (code & 12) == 0);
        const auto outfit = decode(code);
        check(outfit.has_value() == allowed, "Canonical legacy code");
        if (outfit) {
            check(outfit->code() == code, "Wire round trip");
        }
    }
    check(!decode(256) && !decode(0xffffffffu), "Reject out-of-range wire values");
}

void editing() {
    const auto helper = *decode(2);
    check(helper.toggle(Item::shirt) == helper, "Stock clothes are implicit");
    const auto layered = helper.toggle(Item::layer_2);
    check(layered.code() == 18, "Override helper top");
    check(layered.toggle(Item::layer_2) == helper, "Remove override and restore stock top");
    check(layered.toggle(Item::shirt) == helper, "Restore stock top by selecting it");
    check(decode(100)->with_body(Body::girl).code() == 103, "Keep compatible clothes");
    check(decode(15)->with_body(Body::helper) == decode(2), "Normalize gear already supplied by Helper");
    check(decode(83)->with_body(Body::runner) == decode(80), "Carry optional clothes without default hair");
    check(decode(100)->with_body(Body::hunter).code() == 1, "Remove clothes for hunter");
    check(decode(0)->toggle(Item::tail).code() == 0, "Tail requires Girl");
    check(decode(100)->stock().code() == 0, "Restore stock on the selected body");
    check(compatible(Body::girl, Item::tail) && !customizable(Body::girl, Item::tail), "Hair is permanent on Girl");
    check(!customizable(Body::helper, Item::cap), "Helper has a permanent cap");
    check(customizable(Body::helper, Item::shirt) && customizable(Body::helper, Item::layer_2),
          "Helper can change between the stock and alternate shirt");
}

void imports() {
    check(import_outfit(1, "runner", {"scene_cap_2"sv, "scarf"sv}) == decode(68), "Migrate old cap");
    check(import_outfit(1, "helper", {"cap"sv, "shirt"sv}) == decode(2), "Normalize implicit clothes");
    check(import_outfit(1, "hunter", {"cap"sv}) == decode(1), "Migrate old local Hunter");
    check(!import_outfit(1, "hunter", {"missing"sv}), "Reject unknown clothing before Hunter migration");
    check(!import_outfit(1, "runner", {"scene_cap"sv, "cap"sv}), "Reject duplicate alias");
    check(!import_outfit(1, "runner", {"shirt"sv, "layer_2"sv}), "Reject slot conflict");
    check(!import_outfit(1, "runner", {"tail"sv}), "Reject incompatible clothing");
    check(!import_outfit(2, "girl", {}) && !import_outfit(1, "unknown", {}), "Validate schema and body");
}

void deferred_selection() {
    Selection selection(*decode(0));
    selection.select(*decode(3));
    selection.select(*decode(2));
    check(selection.selected().code() == 2 && selection.active().code() == 0, "Keep the latest choice pending");
    selection.activate();
    check(selection.active().code() == 2, "Activate the latest choice at the safe boundary");
    check(selection.visible(true).code() == 1 && selection.active().code() == 2, "Temporary Hunter and restoration");
}

void hunter_is_reserved_for_the_role() {
    check(!selectable(Body::hunter), "Hunter cannot be selected as a personal outfit");
    for (unsigned code = 0; code < 256; ++code) {
        const auto outfit = decode(code);
        if (!outfit) continue;
        Selection selection(*outfit);
        const auto expected = outfit->body() == Body::hunter ? *decode(0) : *outfit;
        check(selection.selected() == expected && selection.active() == expected,
              "Only a saved Hunter outfit falls back to Runner");
        check(!selection.select(*decode(1)) && selection.selected() == expected,
              "Reject Hunter without changing the saved selection");
        selection.activate();
        check(selection.visible(true).code() == 1, "Hunter role still receives the Hunter costume");
        check(selection.visible(false) == expected, "Leaving the Hunter role restores the personal outfit");
        check(selection.select(*decode(103)), "Ordinary customization remains available");
        check(selection.active() == expected, "Ordinary selection remains deferred");
        check(!selection.select(*decode(1)) && selection.selected().code() == 103,
              "Rejected Hunter selection preserves a pending outfit");
        selection.activate();
        check(selection.visible(false).code() == 103, "Activate the allowed pending outfit");
    }
}
}

namespace carousel {
namespace {

using appearance::StoreCarousel;
using appearance::StoreDimensions;
using appearance::StorePointer;

constexpr StoreDimensions reference{1360., 768.};

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void invalid_samples_cancel_dragging() {
    StoreCarousel carousel;
    carousel.reset(2);
    const StorePointer start{680., 410.};
    const auto invalid = std::numeric_limits<double>::quiet_NaN();
    carousel.update(2, 6, reference, start, true, 0.);
    carousel.update(2, 6, reference, StorePointer{invalid, 410.}, true, .01);
    carousel.update(2, 6, reference, StorePointer{200., 410.}, true, .02);
    check(carousel.position() == 2., "A broken gesture must wait for release");
    carousel.update(2, 6, reference, start, false, invalid);
    carousel.update(2, 6, {0., 0.}, start, false, .03);
    carousel.update(2, 6, reference, start, false, .04);
    check(carousel.position() == 2., "Invalid timing must not corrupt carousel position");
    check(carousel.update(5, 2, reference, {}, false, .05) == 1, "Clamp selection when the list shrinks");
}

void drag_cards() {
    StoreCarousel carousel;
    carousel.reset(2);
    const auto card_y = .535 * reference.height;
    const auto start = StorePointer{680., card_y};
    auto index = carousel.update(2, 6, reference, start, true, 0.);
    index = carousel.update(index, 6, reference, StorePointer{675., card_y}, true, .01);
    check(index == 2 && carousel.position() == 2. && !carousel.ignore_click(.01), "Keep ordinary card clicks under six pixels");

    index = carousel.update(index, 6, reference, StorePointer{539., card_y}, true, .02);
    check(index == 3 && carousel.ignore_click(.02), "Choose the nearest card while dragging");
    const auto dragged = carousel.position();
    check(dragged > 2.5 && dragged < 3., "Move the strip continuously toward the next card");
    index = carousel.update(index, 6, reference, StorePointer{539., card_y}, false, .04);
    check(index == 3 && carousel.ignore_click(.28) && !carousel.ignore_click(.30),
          "Suppress the game click for 250 ms after a drag");
    index = carousel.update(index, 6, reference, StorePointer{539., card_y}, false, .10);
    check(index == 3 && carousel.position() > dragged && carousel.position() < 3.,
          "Settle gradually to the selected card");
}

void focus_loss_requires_a_fresh_press() {
    StoreCarousel carousel;
    carousel.reset(2);
    const auto card_y = .535 * reference.height;
    auto index = carousel.update(2, 6, reference, StorePointer{680., card_y}, true, 0.);
    index = carousel.update(index, 6, reference, StorePointer{539., card_y}, true, .02);
    check(index == 3, "Select the nearest card before focus changes");
    index = carousel.update(index, 6, reference, std::nullopt, false, .04);
    check(index == 3 && carousel.ignore_click(.04), "Cancel the gesture and swallow a late native click");
    index = carousel.update(index, 6, reference, StorePointer{90., card_y}, true, .50);
    index = carousel.update(index, 6, reference, StorePointer{1200., card_y}, true, .55);
    check(index == 3 && carousel.ignore_click(.55), "Refocusing with the button held cannot start another drag");
    index = carousel.update(index, 6, reference, StorePointer{1200., card_y}, false, .60);
    check(index == 3 && carousel.ignore_click(.80) && !carousel.ignore_click(.86),
          "Swallow the canceled release before accepting fresh clicks");
    index = carousel.update(index, 6, reference, StorePointer{680., card_y}, true, .88);
    index = carousel.update(index, 6, reference, StorePointer{460., card_y}, true, .90);
    check(index == 4, "A fresh press resumes normal dragging");

    carousel.cancel_pointer();
    index = carousel.update(index, 6, reference, StorePointer{90., card_y}, true, .92);
    check(index == 4 && carousel.ignore_click(.92), "Cancel a drag after an intervening focus generation change");
}

void drag_thumb() {
    struct NativeTrack {
        StoreDimensions dimensions;
        double left, right, y;
    };
    for (const auto& track : {NativeTrack{{1280., 960.}, 265., 1015., 232.03125},
                              NativeTrack{{1920., 1080.}, 538.125, 1381.875, 257.4755859375}}) {
        StoreCarousel carousel;
        carousel.reset(0);
        auto index = carousel.update(0, 5, track.dimensions, StorePointer{track.left, track.y}, true, 0.);
        check(index == 0 && carousel.position() == 0., "Native inset endpoint selects the first real entry");
        index = carousel.update(index, 5, track.dimensions,
            StorePointer{(track.left + track.right) / 2., track.y}, true, .01);
        check(index == 2 && std::abs(carousel.position() - 2.) < .0001, "Native track midpoint selects the middle entry");
        index = carousel.update(index, 5, track.dimensions, StorePointer{track.right, track.y}, true, .02);
        check(index == 4 && std::abs(carousel.position() - 4.) < .0001, "Native inset endpoint selects the last real entry");
        index = carousel.update(index, 5, track.dimensions, StorePointer{track.dimensions.width, track.y}, true, .03);
        check(index == 4 && carousel.position() == 4., "Dragging beyond the right endpoint cannot select an empty card");
        index = carousel.update(index, 5, track.dimensions, StorePointer{-100., track.y}, true, .04);
        check(index == 0 && carousel.position() == 0., "Dragging beyond the left endpoint cannot select an empty card");
        index = carousel.update(index, 0, track.dimensions, std::nullopt, false, .05);
        check(index == 0 && !carousel.ignore_click(.05), "An empty catalog forgets the prior gesture");
        index = carousel.update(0, 1, track.dimensions, StorePointer{track.right, track.y}, true, .06);
        check(index == 0 && carousel.position() == 0., "A single-entry catalog stays finite and selected");

        carousel.reset(0);
        index = carousel.update(0, 5, track.dimensions, StorePointer{track.dimensions.width - 10., track.y}, true, 0.);
        check(index == 0 && carousel.position() == 0., "The decorative line beyond the native thumb travel is not a track target");
    }
}

}

int run() {
    StoreCarousel coarse, fine;
    coarse.reset(0);
    fine.reset(0);
    coarse.update(1, 2, reference, std::nullopt, false, 0.);
    fine.update(1, 2, reference, std::nullopt, false, 0.);
    coarse.update(1, 2, reference, std::nullopt, false, 3.);
    for (int i = 1; i <= 10; ++i) fine.update(1, 2, reference, std::nullopt, false, i * .01);
    check(std::abs(coarse.position() - fine.position()) < 1e-9, "A stall advances at most 100 ms of settling");
    check(fine.position() > .88 && fine.position() < .90, "One card settles about 89 percent in 100 ms");
    for (int i = 11; i <= 40; ++i) fine.update(1, 2, reference, std::nullopt, false, i * .01);
    check(fine.position() == 1., "Settling snaps to the exact card without residual drift");
    invalid_samples_cancel_dragging();
    drag_cards();
    focus_loss_requires_a_fresh_press();
    drag_thumb();
    return 0;
}
}

int main() {
    const auto carousel_result = carousel::run();
    catalog();
    wire_codes();
    editing();
    imports();
    deferred_selection();
    hunter_is_reserved_for_the_role();
    return carousel_result;
}