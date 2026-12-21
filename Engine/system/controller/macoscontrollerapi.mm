#include "macoscontrollerapi.h"
#include "controllerstate.h"
#include <Tempest/Platform>

#if defined(__OSX__)

#import <AppKit/AppKit.h>
#import <GameController/GameController.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <stdexcept>

using namespace Tempest;
using namespace Tempest::Detail;

using Button = GameController::Button;
using Axis   = GameController::Axis;

static auto buttons(GCExtendedGamepad* pad) {
  struct Binding {
    Button                   button;
    GCControllerButtonInput* input;
    };
  return std::to_array<Binding>({
    {Button::South,         pad.buttonA},
    {Button::East,          pad.buttonB},
    {Button::West,          pad.buttonX},
    {Button::North,         pad.buttonY},
    {Button::DpadUp,        pad.dpad.up},
    {Button::DpadDown,      pad.dpad.down},
    {Button::DpadLeft,      pad.dpad.left},
    {Button::DpadRight,     pad.dpad.right},
    {Button::LeftShoulder,  pad.leftShoulder},
    {Button::RightShoulder, pad.rightShoulder},
    {Button::LeftThumb,     pad.leftThumbstickButton},
    {Button::RightThumb,    pad.rightThumbstickButton},
    {Button::LeftTrigger,   pad.leftTrigger},
    {Button::RightTrigger,  pad.rightTrigger},
    {Button::Menu,          pad.buttonMenu},
    {Button::View,          pad.buttonOptions},
    {Button::Home,          pad.buttonHome},
    });
  }

static auto stickAxes(GCExtendedGamepad* pad) -> std::array<GCControllerAxisInput*, 4> {
  return {{pad.leftThumbstick.xAxis, pad.leftThumbstick.yAxis,
           pad.rightThumbstick.xAxis, pad.rightThumbstick.yAxis}};
  }

static GameController::State sample(GCExtendedGamepad* pad) {
  GameController::State state;
  for(auto [button, input] : buttons(pad))
    if(input.isPressed)
      state.buttons |= button;
  auto a = stickAxes(pad);
  for(size_t i = 0; i < a.size(); ++i)
    state.axes[i] = a[i].value;
  state.axes[size_t(Axis::LeftTrigger)]  = pad.leftTrigger.value;
  state.axes[size_t(Axis::RightTrigger)] = pad.rightTrigger.value;
  return state;
  }

static Button supportedButtons(GCController* controller) {
  Button mask = Button::None;
  for(auto [button, input] : buttons(controller.extendedGamepad))
    if(input != nil)
      mask |= button;
  return mask;
  }

static uint32_t supportedAxes(GCController* controller) {
  uint32_t mask = 0;
  auto* pad = controller.extendedGamepad;
  const auto values = stickAxes(pad);
  for(size_t i = 0; i < values.size(); ++i)
    if(values[i] != nil)
      mask |= uint32_t(1) << i;
  if(pad.leftTrigger != nil)
    mask |= uint32_t(1) << size_t(Axis::LeftTrigger);
  if(pad.rightTrigger != nil)
    mask |= uint32_t(1) << size_t(Axis::RightTrigger);
  return mask;
  }

static std::string deviceName(GCController* controller) {
  const char* name = controller.vendorName.UTF8String;
  return name == nullptr ? "Game controller" : name;
  }

class MacosControllerApi::Controller final : public GameController::Impl {
  public:
    Controller(GCController* controller, bool active);
    void bind(const std::shared_ptr<Controller>& self);
    void disconnect();
    void setActive(bool active);

    const GCController* native;
  };

MacosControllerApi::Controller::Controller(GCController* controller, bool active)
  : GameController::Impl(deviceName(controller), supportedButtons(controller), supportedAxes(controller),
                         sample(controller.extendedGamepad), active), native([controller retain]) {
  }

void MacosControllerApi::Controller::bind(const std::shared_ptr<Controller>& self) {
  assert([NSThread isMainThread]);
  // Blocks copy weak_ptr itself, never a reference to a returned stack frame.
  std::weak_ptr<Controller> weak = self;
  for(auto binding : buttons(native.extendedGamepad)) {
    const Button button = binding.button;
    binding.input.valueChangedHandler = ^(GCControllerButtonInput*, float value, BOOL pressed) {
      if(auto state = weak.lock())
        state->button(button, pressed, value);
      };
    }
  const auto a = stickAxes(native.extendedGamepad);
  for(size_t i = 0; i < a.size(); ++i) {
    a[i].valueChangedHandler = ^(GCControllerAxisInput*, float value) {
      if(auto state = weak.lock())
        state->axis(Axis(i), value);
      };
    }
  }

void MacosControllerApi::Controller::setActive(bool active) {
  GameController::Impl::setActive(active, active ? sample(native.extendedGamepad) : GameController::State{});
  }

void MacosControllerApi::Controller::disconnect() {
  assert([NSThread isMainThread]);
  if(native == nil)
    return;
  for(auto binding : buttons(native.extendedGamepad))
    binding.input.valueChangedHandler = nil;
  for(auto* axis : stickAxes(native.extendedGamepad))
    axis.valueChangedHandler = nil;
  GameController::Impl::disconnect();
  [native release];
  native = nil;
  }

struct MacosControllerApi::Impl {
  std::vector<std::shared_ptr<Controller>> devices;
  NSMutableArray* observers = [[NSMutableArray alloc] init];
  bool active = NSApp.isActive;

  ~Impl() {
    assert([NSThread isMainThread]);
    for(id observer in observers)
      [[NSNotificationCenter defaultCenter] removeObserver:observer];
    [observers release];
    for(auto& device : devices)
      device->disconnect();
    }

  void setActive(bool next) {
    assert([NSThread isMainThread]);
    if(next == active)
      return;
    active = next;
    for(const auto& device : devices)
      device->setActive(active);
    }

  void connect(GCController* controller) {
    assert([NSThread isMainThread]);
    if(controller.extendedGamepad == nil)
      return;
    for(const auto& device : devices)
      if(device->native == controller)
        return;
    controller.handlerQueue = dispatch_get_main_queue();
    auto input = std::make_shared<Controller>(controller, active);
    input->bind(input);
    devices.push_back(std::move(input));
    }

  void disconnect(GCController* controller) {
    assert([NSThread isMainThread]);
    auto it = std::find_if(devices.begin(), devices.end(), [controller](const auto& device) {
      return device->native == controller;
      });
    if(it == devices.end())
      return;
    (*it)->disconnect();
    devices.erase(it);
    }

  void observe(const std::shared_ptr<Impl>& self) {
    std::weak_ptr<Impl> weak = self;
    auto* center = [NSNotificationCenter defaultCenter];
    id connected = [center addObserverForName:GCControllerDidConnectNotification object:nil
      queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* notification) {
        if(auto self = weak.lock()) {
          auto* controller = static_cast<GCController*>(notification.object);
          if([[GCController controllers] containsObject:controller])
            self->connect(controller);
          }
        }];
    [observers addObject:connected];
    id disconnected = [center addObserverForName:GCControllerDidDisconnectNotification object:nil
      queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification* notification) {
        if(auto self = weak.lock())
          self->disconnect(static_cast<GCController*>(notification.object));
        }];
    [observers addObject:disconnected];
    for(NSString* name in @[NSApplicationDidBecomeActiveNotification, NSApplicationWillResignActiveNotification]) {
      id observer = [center addObserverForName:name object:nil queue:[NSOperationQueue mainQueue]
        usingBlock:^(NSNotification* notification) {
          if(auto self = weak.lock())
            self->setActive([notification.name isEqualToString:NSApplicationDidBecomeActiveNotification]);
          }];
      [observers addObject:observer];
      }
    for(GCController* controller in [GCController controllers])
      connect(controller);
    }
  };

auto MacosControllerApi::controllers() -> std::vector<GameController> {
  if(![NSThread isMainThread])
    throw std::logic_error("Application::controllers must be called on the macOS main thread");

  if(!impl) {
    // GameController is weak-linked on older systems.
    if(@available(macOS 11.0, *)) {
      if(NSClassFromString(@"GCController") == Nil)
        return {};
      impl = std::make_shared<Impl>();
      impl->observe(impl);
      } else {
      return {};
      }
    }

  std::vector<GameController> result;
  result.reserve(impl->devices.size());
  for(const auto& device : impl->devices)
    result.push_back(GameController(device));
  return result;
  }

#endif
