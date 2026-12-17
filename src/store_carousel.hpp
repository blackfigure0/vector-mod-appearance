#pragma once

#include <cstddef>
#include <optional>

namespace appearance {

struct StoreDimensions {
    double width;
    double height;

    double unit() const noexcept;
};

struct StorePointer {
    double x;
    double y;
};

struct StoreCarouselGeometry {
    explicit StoreCarouselGeometry(StoreDimensions dimensions) noexcept;

    double x(double offset) const noexcept { return center_x + offset * scale; }
    double y(double offset) const noexcept { return center_y + offset * scale; }

    double scale;
    double center_x;
    double center_y;
};

class StoreCarousel final {
public:
    static constexpr double card_width = 386.;
    static constexpr double card_height = 346.;
    static constexpr double normal_scale = .9;
    static constexpr double selected_scale = 1.05;
    static constexpr double card_step = card_width * selected_scale;
    static constexpr double card_y = 40.;
    static constexpr double scroll_half_travel = 600.;
    static constexpr double scroll_y = -417.;

    void reset(std::size_t index) noexcept;
    void cancel_pointer() noexcept;
    std::size_t update(std::size_t index, std::size_t count, StoreDimensions dimensions,
                       std::optional<StorePointer> pointer, bool down, double now) noexcept;
    double position() const noexcept { return position_; }
    bool ignore_click(double now) const noexcept { return dragging_ || awaiting_release_ || now < ignore_until_; }

private:
    enum class Gesture { none, track, cards };

    void begin_gesture(StoreDimensions dimensions, StorePointer pointer) noexcept;
    void drag(std::size_t count, StoreDimensions dimensions, double x) noexcept;
    void settle(std::size_t index, double elapsed) noexcept;

    double position_{};
    double start_position_{};
    double start_x_{};
    double ignore_until_{};
    std::optional<double> last_time_;
    Gesture gesture_ = Gesture::none;
    bool down_{};
    bool dragging_{};
    bool awaiting_release_{};
};

}