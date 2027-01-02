#pragma once

#include <Tempest/Platform>
#include <Tempest/Rect>
#include <Tempest/WidgetState>
#include <Tempest/SizePolicy>

#include <memory>
#include <cstdint>

namespace Tempest {

class SizeEvent;
class DisplayMetricsEvent;
class MouseEvent;
class KeyEvent;
class CloseEvent;
class PaintEvent;
class FocusEvent;

class Widget;
class Window;
class UiOverlay;
class Application;

class SystemApi {
  public:
    struct Window;

    enum ShowMode : uint8_t {
      Minimized,
      Normal,
      Maximized,
      FullScreen,

      Hidden, //internal
      };

    enum Orientation : uint8_t {
      Portrait           = 1 << 0,
      PortraitUpsideDown = 1 << 1,
      LandscapeLeft      = 1 << 2,
      LandscapeRight     = 1 << 3,
      Landscape          = LandscapeLeft | LandscapeRight,
      AllOrientations    = Portrait | PortraitUpsideDown | Landscape,
      };

    struct TranslateKeyPair final {
      uint16_t src;
      uint16_t result;
      };

    virtual ~SystemApi()=default;
    static Window*  createWindow(Tempest::Window* owner, uint32_t width, uint32_t height);
    static Window*  createWindow(Tempest::Window* owner, ShowMode sm);
    static void     destroyWindow(Window* w);
    static void     exit();

    static Rect     windowClientRect(SystemApi::Window *w);

    static bool     setAsFullscreen(SystemApi::Window *w, bool fullScreen);
    static bool     isFullscreen(SystemApi::Window *w);

    static void     setWindowTitle(SystemApi::Window *w, const char* utf8);
    static void     setAllowedOrientations(SystemApi::Window *w, Orientation orientations);
    static float    uiScale(SystemApi::Window *w);

    static uint16_t translateKey(uint64_t scancode);
    static void     setupKeyTranslate(const TranslateKeyPair k[], uint16_t funcCount);

    static void     addOverlay (UiOverlay* ui);
    static void     takeOverlay(UiOverlay* ui);

  protected:
    struct AppCallBack {
      virtual ~AppCallBack()=default;
      virtual uint32_t onTimer() = 0;
      virtual uint64_t timeToTimer() const = 0;
      };

    SystemApi();
    virtual Window*  implCreateWindow (Tempest::Window *owner,uint32_t width,uint32_t height) = 0;
    virtual Window*  implCreateWindow (Tempest::Window *owner,ShowMode sm) = 0;
    virtual void     implDestroyWindow(Window* w) = 0;
    virtual void     implExit() = 0;

    virtual Rect     implWindowClientRect(SystemApi::Window *w) = 0;

    virtual bool     implSetAsFullscreen(SystemApi::Window *w, bool fullScreen) = 0;
    virtual bool     implIsFullscreen(SystemApi::Window *w) = 0;

    virtual void     implSetCursorPosition(SystemApi::Window *w, int x, int y) = 0;
    virtual void     implShowCursor(SystemApi::Window *w, CursorShape show) = 0;
    virtual bool     implSupportsRelativeMouseMode();
    virtual bool     implSetRelativeMouseMode(SystemApi::Window* w, bool enable);
    virtual uint64_t implRelativeMouseCaptureGeneration(SystemApi::Window* w);
    virtual PointF   implTakeRelativeMouseDelta(SystemApi::Window* w);

    virtual float    implUiScale(SystemApi::Window* w);

    virtual bool     implIsRunning() = 0;
    virtual int      implExec(AppCallBack& cb) = 0;
    virtual void     implProcessEvents(AppCallBack& cb) = 0;

    virtual void     implSetWindowTitle(SystemApi::Window *w, const char* utf8) = 0;
    virtual void     implSetAllowedOrientations(SystemApi::Window *w, Orientation orientations);

    static void      setCursorPosition(SystemApi::Window *w, int x, int y);
    static void      showCursor(SystemApi::Window *w, CursorShape c);
    static bool      supportsRelativeMouseMode();
    static bool      setRelativeMouseMode(SystemApi::Window* w, bool enable);
    static uint64_t  relativeMouseCaptureGeneration(SystemApi::Window* w);
    static PointF    takeRelativeMouseDelta(SystemApi::Window* w);
    static CursorShape cursorShape(Tempest::Window& cb);

    static void      dispatchOverlayRender(Tempest::Window &w, Tempest::PaintEvent& e);
    static void      dispatchRender    (Tempest::Window& cb);
    static void      dispatchMouseDown (Tempest::Window& cb, MouseEvent& e);
    static void      dispatchMouseUp   (Tempest::Window& cb, MouseEvent& e);
    static void      dispatchMouseMove (Tempest::Window& cb, MouseEvent& e);
    static void      dispatchMouseWheel(Tempest::Window& cb, MouseEvent& e);
    static void      dispatchMouseCancel(Tempest::Window& cb);

    static void      dispatchKeyDown   (Tempest::Window& cb, KeyEvent& e, uint32_t scancode);
    static void      dispatchKeyUp     (Tempest::Window& cb, KeyEvent& e, uint32_t scancode);

    static void      dispatchResize    (Tempest::Window& cb, SizeEvent& e);
    static void      dispatchDisplayMetrics(Tempest::Window& cb, DisplayMetricsEvent& e);
    static void      dispatchClose     (Tempest::Window& cb, CloseEvent& e);

    static void      dispatchFocus     (Tempest::Window& cb, FocusEvent& e);

    static SystemApi& inst();

  private:
    static bool       isRunning();
    static int        exec(AppCallBack& cb);
    static void       processEvent(AppCallBack& cb);

    struct Data;
    static Data m;

  friend class Tempest::Window;
  friend class Tempest::Application;
  };

}
