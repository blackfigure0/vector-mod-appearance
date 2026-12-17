#include "store_carousel.hpp"

#include <algorithm>
#include <cmath>

namespace appearance {
namespace {
constexpr double click_grace_seconds = .25;
constexpr double center_offset = 27.;
constexpr double settle_tolerance_cards = .002;
constexpr double settle_rate_per_second = 22.;
constexpr double max_frame_seconds = .1;
constexpr double drag_threshold = 6.;

bool valid_surface(StoreDimensions size) noexcept {
    return size.width > 0 && size.height > 0 && std::isfinite(size.width) && std::isfinite(size.height);
}
}

double StoreDimensions::unit() const noexcept {
    return std::min(width / 1360., height / 768.);
}

StoreCarouselGeometry::StoreCarouselGeometry(StoreDimensions dimensions) noexcept
    : scale(valid_surface(dimensions) ? std::min(dimensions.width / 2048., dimensions.height / 1536.) : 0.),
      center_x(scale ? dimensions.width / 2. : 0.),
      center_y(scale ? dimensions.height / 2. + center_offset * dimensions.height / dimensions.width * scale : 0.) {}

void StoreCarousel::reset(std::size_t index) noexcept {
    position_ = static_cast<double>(index);
    ignore_until_ = 0.;
    last_time_.reset();
    gesture_ = Gesture::none;
    down_ = dragging_ = awaiting_release_ = false;
}

void StoreCarousel::cancel_pointer() noexcept {
    awaiting_release_ |= down_;
    gesture_ = Gesture::none;
    down_ = dragging_ = false;
}

void StoreCarousel::begin_gesture(StoreDimensions dimensions, StorePointer pointer) noexcept {
    start_x_ = pointer.x;
    start_position_ = position_;
    const StoreCarouselGeometry geometry(dimensions);
    const auto left = geometry.x(-scroll_half_travel);
    const auto right = geometry.x(scroll_half_travel);
    const auto y = geometry.y(scroll_y);
    if (pointer.x >= left - 57. * geometry.scale && pointer.x <= right + 57. * geometry.scale
        && std::abs(pointer.y - y) <= 29. * geometry.scale) {
        gesture_ = Gesture::track;
    } else if (pointer.x >= 0. && pointer.x <= dimensions.width
               && pointer.y >= geometry.y(card_y - 320.) && pointer.y <= geometry.y(card_y + 190.)) {
        gesture_ = Gesture::cards;
    }
}

void StoreCarousel::drag(std::size_t count, StoreDimensions dimensions, double x) noexcept {
    const auto last = static_cast<double>(count - 1);
    const StoreCarouselGeometry geometry(dimensions);
    if (gesture_ == Gesture::track) {
        const auto fraction = (x - geometry.x(-scroll_half_travel)) / (2. * scroll_half_travel * geometry.scale);
        position_ = std::clamp(fraction * last, 0., last);
        dragging_ = true;
    } else if (gesture_ == Gesture::cards && (dragging_ || std::abs(x - start_x_) >= drag_threshold * dimensions.unit())) {
        const auto delta = (x - start_x_) / (card_step * geometry.scale);
        position_ = std::clamp(start_position_ - delta, 0., last);
        dragging_ = true;
    }
}

void StoreCarousel::settle(std::size_t index, double elapsed) noexcept {
    const auto destination = static_cast<double>(index);
    const auto delta = destination - position_;
    position_ = std::abs(delta) < settle_tolerance_cards ? destination
        : position_ + delta * (1. - std::exp(-elapsed * settle_rate_per_second));
}

std::size_t StoreCarousel::update(std::size_t index, std::size_t count, StoreDimensions dimensions,
                                  std::optional<StorePointer> pointer, bool down, double now) noexcept {
    if (!count) {
        reset(0);
        return 0;
    }
    index = std::min(index, count - 1);
    if (!std::isfinite(now) || !valid_surface(dimensions)
        || (pointer && (!std::isfinite(pointer->x) || !std::isfinite(pointer->y)))) {
        cancel_pointer();
        awaiting_release_ |= down;
        last_time_.reset();
        return index;
    }
    const auto elapsed = last_time_ ? std::clamp(now - *last_time_, 0., max_frame_seconds) : 0.;
    last_time_ = now;
    if (!pointer) {
        cancel_pointer();
        settle(index, elapsed);
        return index;
    }
    if (awaiting_release_) {
        if (!down) {
            awaiting_release_ = false;
            ignore_until_ = now + click_grace_seconds;
        }
        settle(index, elapsed);
        return index;
    }
    if (down) {
        if (!down_) {
            begin_gesture(dimensions, *pointer);
        }
        drag(count, dimensions, pointer->x);
    }
    if (dragging_) {
        index = std::min(count - 1, static_cast<std::size_t>(position_ + .5));
    }
    if (down_ && !down) {
        if (dragging_) {
            ignore_until_ = now + click_grace_seconds;
        }
        gesture_ = Gesture::none;
        dragging_ = false;
    }
    down_ = down;
    if (!dragging_) {
        settle(index, elapsed);
    }
    return index;
}

}