#pragma once

#include <Tempest/Size>
#include <Tempest/SizePolicy>
#include <cstdint>

namespace Tempest {

class PaintDevice;
class TextureAtlas;
class Painter;

class Event {
  public:
    Event()=default;
    virtual ~Event(){}

    void accept(){ accepted = true;  }
    void ignore(){ accepted = false; }

    bool isAccepted() const {
      return accepted;
      }

    enum Type : uint16_t {
      NoEvent = 0,
      MouseDown,
      MouseUp,
      MouseMove,
      MouseDrag,
      MouseWheel,
      MouseEnter,
      MouseLeave,
      KeyDown,
      KeyRepeat,
      KeyUp,
      Focus,
      Resize,
      Shortcut,
      Paint,
      Close,
      Polish,
      Gesture,
      DisplayMetricsChanged,

      Custom = 512
      };

    enum MouseButton : uint8_t {
      ButtonNone = 0,
      ButtonLeft,
      ButtonRight,
      ButtonMid,
      ButtonBack,
      ButtonForward,
      ButtonLast
      };

    enum KeyType : uint8_t {
      K_NoKey = 0,
      K_ESCAPE,

      K_RControl,
      K_LControl,

      K_RCommand, // APPLE command key
      K_LCommand,

      K_RShift,
      K_LShift,

      K_LAlt,
      K_RAlt,

      K_Insert,
      K_Delete,
      K_Home,
      K_End,
      K_PageUp,
      K_PageDown,

      K_Left,
      K_Up,
      K_Right,
      K_Down,

      K_Back,
      K_Tab,
      K_Return,
      K_Pause,
      K_Space,
      K_CapsLock,

      K_F1,
      K_F2,
      K_F3,
      K_F4,
      K_F5,
      K_F6,
      K_F7,
      K_F8,
      K_F9,
      K_F10,
      K_F11,
      K_F12,
      K_F13,
      K_F14,
      K_F15,
      K_F16,
      K_F17,
      K_F18,
      K_F19,
      K_F20,
      K_F21,
      K_F22,
      K_F23,
      K_F24,

      K_A,
      K_B,
      K_C,
      K_D,
      K_E,
      K_F,
      K_G,
      K_H,
      K_I,
      K_J,
      K_K,
      K_L,
      K_M,
      K_N,
      K_O,
      K_P,
      K_Q,
      K_R,
      K_S,
      K_T,
      K_U,
      K_V,
      K_W,
      K_X,
      K_Y,
      K_Z,

      K_0,
      K_1,
      K_2,
      K_3,
      K_4,
      K_5,
      K_6,
      K_7,
      K_8,
      K_9,

      K_Last
      };

    enum Modifier : uint8_t {
      M_NoModifier = 0,
      M_Shift      = 1<<0,
      M_Alt        = 1<<1,
      M_Ctrl       = 1<<2,
      M_Command    = 1<<3, // APPLE command key
      };

    enum FocusReason : uint8_t {
      TabReason,
      ClickReason,
      WheelReason,
      UnknownReason
      };

    Type type () const{ return etype; }

  protected:
    Event(Type t):etype(t) {}

  private:
    bool       accepted = true;
    const Type etype    = NoEvent;
  };

class PaintEvent: public Event {
  public:
    PaintEvent(PaintDevice & p,TextureAtlas& ta,uint32_t w,uint32_t h)
      : PaintEvent(p,ta,int(w),int(h)) {
      }
    PaintEvent(PaintDevice & p,TextureAtlas& ta,int32_t w,int32_t h)
      : Event(Paint),dev(p),ta(ta),outW(uint32_t(w)),outH(uint32_t(h)),
        vp(0,0,w,h) {
      }

    PaintEvent(PaintEvent& parent,int32_t dx,int32_t dy,int32_t x,int32_t y,int32_t w,int32_t h)
      : Event(Paint),dev(parent.dev),ta(parent.ta),outW(parent.outW),outH(parent.outH),
        dp(parent.dp.x+dx,parent.dp.y+dy),vp(x,y,w,h){
      }

    PaintDevice& device()  { return dev;  }
    uint32_t     w() const { return outW; }
    uint32_t     h() const { return outH; }

    const Point& orign()    const { return dp; }
    const Rect&  viewPort() const { return vp; }

  private:
    PaintDevice&  dev;
    TextureAtlas& ta;
    uint32_t      outW=0;
    uint32_t      outH=0;

    Point         dp;
    Rect          vp;

    using Event::accept;

  friend class Painter;
  };

/*!
 * \brief The SizeEvent class contains event parameters for resize events.
 */
class SizeEvent : public Event {
  public:
    SizeEvent(int w, int h): Event(Resize), w(uint32_t(std::max(w,0))), h(uint32_t(std::max(h,0))) {
      }
    SizeEvent(uint32_t w, uint32_t h): Event(Resize), w(w), h(h) {
      }

    const uint32_t w, h;

    Tempest::Size size() const { return Size(int(w),int(h)); }
  };

/*!
 * \brief The MouseEvent class contains event parameters for mouse and touch events.
 */
class MouseEvent : public Event {
  public:
    MouseEvent(int mx = -1, int my = -1,
               MouseButton b = ButtonNone,
               Modifier m = M_NoModifier,
               int mdelta = 0,
               int mouseID = 0,
               Type t = MouseMove,
               bool canceled = false)
      :Event(t), x(mx), y(my), delta(mdelta), button(b), modifier(m), mouseID(mouseID), canceled(canceled) {
      }

    const int x, y, delta;
    const MouseButton button;
    const Modifier    modifier = M_NoModifier;

    const int mouseID;

    Point pos() const { return Point(x,y); }
    // A canceled mouse-up ends a held press or drag without activating it.
    bool  isCanceled() const { return canceled; }

  private:
    const bool canceled;
  };

class KeyEvent: public Event {
  public:
    KeyEvent(KeyType  k = K_NoKey, Modifier m = M_NoModifier, Type t = KeyDown):Event(t), key(k), modifier(m){
      }
    KeyEvent(uint32_t k, Modifier m = M_NoModifier, Type t = KeyDown ):Event(t), key(K_NoKey), code(k), modifier(m){
      }
    KeyEvent(KeyType k, uint32_t k1, Modifier m = M_NoModifier, Type t = KeyDown):Event(t), key(k), code(k1), modifier(m){
      }

    const KeyType  key      = K_NoKey;
    const uint32_t code     = 0;
    const Modifier modifier = M_NoModifier;
  };

class FocusEvent: public Event {
  public:
    FocusEvent(bool in, FocusReason reason): Event(Focus), in(in), reason(reason) {}

    const bool        in;
    const FocusReason reason;
  };

class CloseEvent: public Event {
  public:
    CloseEvent() : Event(Close) {}
  };

class PolishEvent: public Event {
  public:
    PolishEvent() : Event(Polish) {}
  };

class DisplayMetricsEvent : public Event {
  public:
    DisplayMetricsEvent(const Margin& margins, float scale)
      : Event(DisplayMetricsChanged), safeAreaMargins(margins), uiScale(scale) {
      }

    const Margin safeAreaMargins;
    const float  uiScale;
  };
}
