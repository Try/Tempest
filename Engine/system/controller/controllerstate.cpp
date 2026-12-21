#include "controllerstate.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

using namespace Tempest;

constexpr auto buttonMask = GameController::Button((uint32_t(GameController::Button::Home) << 1) - 1);
constexpr auto axisMask   = (uint32_t(1) << uint32_t(GameController::Axis::Count)) - 1;

static float normalized(GameController::Axis axis, float value) {
  const bool trigger = axis == GameController::Axis::LeftTrigger || axis == GameController::Axis::RightTrigger;
  return std::clamp(value, trigger ? 0.f : -1.f, 1.f);
  }

GameController::Impl::Impl(std::string name, Button buttons, uint32_t axes, const State& initial, bool active)
  : info{std::move(name), buttons & buttonMask, axes & axisMask}, active(active) {
  updateState(initial);
  push({Event::Type::Connected});
  }

void GameController::Impl::updateState(const State& sample) {
  current.buttons = sample.buttons & info.supportedButtons;
  for(size_t i = 0; i < sample.axes.size(); ++i)
    if((info.supportedAxes & (uint32_t(1) << i)) != 0 && std::isfinite(sample.axes[i]))
      current.axes[i] = normalized(Axis(i), sample.axes[i]);
  }

GameController::State GameController::Impl::state() const {
  std::lock_guard<std::mutex> guard(sync);
  return current;
  }

void GameController::Impl::pull(const std::function<void(const Event&)>& callback) {
  for(;;) {
    Event event;
    {
      std::lock_guard<std::mutex> guard(sync);
      if(events.empty())
        break;
      event = events.front();
      events.pop_front();
      }
    callback(event);
    }
  }

void GameController::Impl::disconnect() {
  std::lock_guard<std::mutex> guard(sync);
  if(!connected)
    return;
  connected = false;
  current = {};
  events.clear();
  push({Event::Type::Reset, Button::None, Event::ResetReason::Disconnected});
  push({Event::Type::Disconnected});
  }

void GameController::Impl::setActive(bool value, const State& sample) {
  std::lock_guard<std::mutex> guard(sync);
  if(!connected || active == value)
    return;
  active = value;
  if(!active) {
    events.clear();
    push({Event::Type::Reset, Button::None, Event::ResetReason::FocusLost});
    } else {
    updateState(sample);
    push({Event::Type::Reset, Button::None, Event::ResetReason::FocusGained});
    }
  }

void GameController::Impl::button(Button button, bool pressed, float value) {
  if(!std::has_single_bit(uint32_t(button)))
    return;
  std::lock_guard<std::mutex> guard(sync);
  if(!connected || (info.supportedButtons & button) == Button::None)
    return;
  if(button == Button::LeftTrigger || button == Button::RightTrigger) {
    const auto axis = button == Button::LeftTrigger ? Axis::LeftTrigger : Axis::RightTrigger;
    if((info.supportedAxes & (uint32_t(1) << uint32_t(axis))) != 0 && std::isfinite(value))
      current.axes[size_t(axis)] = normalized(axis, value);
    }
  if(((current.buttons & button) != Button::None) == pressed)
    return;
  if(pressed)
    current.buttons |= button;
  else
    current.buttons &= ~button;
  if(active)
    push({pressed ? Event::Type::ButtonDown : Event::Type::ButtonUp, button});
  }

void GameController::Impl::axis(Axis axis, float value) {
  if(uint32_t(axis) >= uint32_t(Axis::Count) || !std::isfinite(value))
    return;
  std::lock_guard<std::mutex> guard(sync);
  if(connected && (info.supportedAxes & (uint32_t(1) << uint32_t(axis))) != 0)
    current.axes[size_t(axis)] = normalized(axis, value);
  }

void GameController::Impl::push(const Event& event) {
  if(events.size() < MaxEvents) {
    events.push_back(event);
    return;
    }
  events.clear();
  // The current native snapshot survives loss of history. Rearming is game policy.
  events.push_back({Event::Type::Reset, Button::None, Event::ResetReason::Overflow});
  }
