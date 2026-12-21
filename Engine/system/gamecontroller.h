#pragma once

#include <Tempest/Vec>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Tempest {

namespace Detail {
class MacosControllerApi;
}

class GameController final {
  public:
    enum class Button : uint32_t {
      None          = 0,
      South         = 1u << 0,
      East          = 1u << 1,
      West          = 1u << 2,
      North         = 1u << 3,
      DpadUp        = 1u << 4,
      DpadDown      = 1u << 5,
      DpadLeft      = 1u << 6,
      DpadRight     = 1u << 7,
      LeftShoulder  = 1u << 8,
      RightShoulder = 1u << 9,
      LeftThumb     = 1u << 10,
      RightThumb    = 1u << 11,
      LeftTrigger   = 1u << 12,
      RightTrigger  = 1u << 13,
      Menu          = 1u << 14,
      View          = 1u << 15,
      Home          = 1u << 16,
      };

    friend constexpr Button operator|(Button a, Button b) {
      return Button(uint32_t(a) | uint32_t(b));
      }

    friend constexpr Button operator&(Button a, Button b) {
      return Button(uint32_t(a) & uint32_t(b));
      }

    friend constexpr Button operator~(Button a) {
      return Button(~uint32_t(a));
      }

    friend constexpr Button& operator|=(Button& a, Button b) {
      return a = a | b;
      }

    friend constexpr Button& operator&=(Button& a, Button b) {
      return a = a & b;
      }

    enum class Axis : uint8_t {
      LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, Count
      };

    enum class Stick : uint8_t { Left, Right };

    struct Device {
      std::string name;
      Button      supportedButtons = Button::None;
      uint32_t    supportedAxes    = 0;
      };

    struct State {
      Button buttons = Button::None;
      // Sticks: [-1,1], positive Y up. Triggers: [0,1]. Native filtering applies.
      std::array<float, size_t(Axis::Count)> axes = {};
      };

    struct Event {
      enum class Type : uint8_t { Connected, Disconnected, ButtonDown, ButtonUp, Reset };
      enum class ResetReason : uint8_t { None, FocusLost, Disconnected, Overflow, FocusGained };

      Type        type = Type::Reset;
      Button      button = Button::None;
      ResetReason reason = ResetReason::None;
      };

    const Device& device() const;
    State state() const;
    Vec2  axis(Stick stick) const;

    bool operator==(const GameController& other) const { return impl == other.impl; }
    bool operator!=(const GameController& other) const { return impl != other.impl; }

    // Caller-thread callbacks; serialize pulls across copies without reentry.
    // See docs/game-controller.md for cancellation, capacity and lifetime rules.
    void pull(const std::function<void(const Event&)>& callback) const;

  private:
    struct Impl;
    explicit GameController(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> impl;

  friend class Detail::MacosControllerApi;
  };

}
