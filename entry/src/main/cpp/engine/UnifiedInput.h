#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <vector>

namespace fvm {

enum class PointerButton : uint8_t {
    None = 0,
    Left = 1,
    Right = 2,
    Middle = 3,
};

enum class InputEventKind : uint8_t {
    PointerDown = 0,
    PointerMove = 1,
    PointerUp = 2,
    PointerCancel = 3,
    HoverEnter = 4,
    HoverExit = 5,
    Wheel = 6,
    KeyDown = 7,
    KeyUp = 8,
};

struct RawInputEvent {
    InputEventKind kind = InputEventKind::PointerMove;
    PointerButton button = PointerButton::Left;
    bool isTouch = false;
    int32_t pointerId = 0;
    float surfaceX = 0.0f;
    float surfaceY = 0.0f;
    float wheelDeltaY = 0.0f;
    float wheelDeltaX = 0.0f;
    int32_t keyCode = 0;
};

struct InputState {
    float mouseX = 960.0f;
    float mouseY = 540.0f;
    bool hovered = false;
    bool lastWasTouch = false;

    bool leftHeld = false;
    bool leftPressed = false;
    bool leftReleased = false;

    bool rightHeld = false;
    bool rightPressed = false;
    bool rightReleased = false;

    float wheelDeltaY = 0.0f;
    float wheelDeltaX = 0.0f;

    // Last click/tap logical coordinates for quick game consumption
    float lastPressX = 960.0f;
    float lastPressY = 540.0f;

    uint32_t totalEventsReceived = 0;
    int32_t lastKeyCode = 0;

    void BeginFrame() {
        leftPressed = false;
        leftReleased = false;
        rightPressed = false;
        rightReleased = false;
        wheelDeltaX = 0.0f;
        wheelDeltaY = 0.0f;
    }
};

class UnifiedInputQueue {
public:
    void Push(const RawInputEvent& ev) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.size() < 256) {
            queue_.push_back(ev);
        }
    }

    void Drain(std::vector<RawInputEvent>& out) {
        out.clear();
        std::lock_guard<std::mutex> lock(mutex_);
        out.swap(queue_);
    }

private:
    std::mutex mutex_;
    std::vector<RawInputEvent> queue_;
};

} // namespace fvm
