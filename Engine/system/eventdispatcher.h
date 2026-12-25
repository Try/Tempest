#pragma once

#include <Tempest/Window>
#include <Tempest/Event>

#include <unordered_map>
#include <vector>

namespace Tempest {

class EventDispatcher final {
  public:
    EventDispatcher();
    EventDispatcher(Widget& root);

    void dispatchMouseDown (Widget& wnd, Tempest::MouseEvent& event);
    void dispatchMouseUp   (Widget& wnd, Tempest::MouseEvent& event);
    void dispatchMouseMove (Widget& wnd, Tempest::MouseEvent& event);
    void dispatchMouseWheel(Widget& wnd, Tempest::MouseEvent& event);
    void dispatchMouseCancel(Widget& wnd);

    void dispatchKeyDown   (Widget& wnd, Tempest::KeyEvent&   event, uint32_t scancode);
    void dispatchKeyUp     (Widget& wnd, Tempest::KeyEvent&   event, uint32_t scancode);

    void dispatchResize    (Widget& wnd, Tempest::SizeEvent&  event);
    void dispatchDisplayMetrics(Widget& wnd, Tempest::DisplayMetricsEvent& event);
    void dispatchClose     (Widget& wnd, Tempest::CloseEvent& event);

    void dispatchFocus     (Widget& wnd, Tempest::FocusEvent& event);

    void dispatchRender    (Window& wnd);
    void dispatchOverlayRender(Window& wnd,Tempest::PaintEvent& e);
    void addOverlay        (UiOverlay* ui);
    void takeOverlay       (UiOverlay* ui);

    void dispatchDestroyWindow(SystemApi::Window* w);

  private:
    struct MouseCapture {
      Event::MouseButton          button = {};
      int                         id     = 0;
      std::weak_ptr<Widget::Ref>  ref    = {};
      std::weak_ptr<Widget::Ref>  root   = {};
      };

    struct MouseDownDispatch {
      MouseDownDispatch(MouseDownDispatch*& active, const std::shared_ptr<Widget::Ref>& root)
        :active(active), previous(active), root(root) {
        active = this;
        }
      ~MouseDownDispatch() {
        active = previous;
        }

      MouseDownDispatch*&         active;
      MouseDownDispatch* const    previous;
      const std::weak_ptr<Widget::Ref> root;
      bool                        canceled = false;
      };

    std::shared_ptr<Widget::Ref> implDispatch(Tempest::Widget &w, Tempest::MouseEvent& event);
    std::shared_ptr<Widget::Ref> implDispatch(Tempest::Widget &w, Tempest::FocusEvent& event);
    void                         implReleaseKeys();
    void                         implMouseWheel(Widget &w, MouseEvent &event);
    void                         cancelMouseButton(MouseCapture& capture);

    bool                         implShortcut(Tempest::Widget &w, Tempest::KeyEvent& event);
    std::shared_ptr<Widget::Ref> implDispatch(Tempest::Widget &w, Tempest::KeyEvent&   event);
    void                         implSetMouseOver(const std::shared_ptr<Widget::Ref>& s, MouseEvent& orig);
    void                         implExcMouseOver(Widget *w, Widget *old);
    void                         handleModKey(const KeyEvent& e);

    void                         implMetrics(Tempest::Widget &w, Tempest::DisplayMetricsEvent& event);

    std::shared_ptr<Widget::Ref> lock(std::weak_ptr<Widget::Ref>& w);
    std::shared_ptr<Widget::Ref> lock(int id, Event::MouseButton button);
    std::weak_ptr<Widget::Ref>   reset(int id, Event::MouseButton button, const std::weak_ptr<Widget::Ref>& w = {},
                                      const std::weak_ptr<Widget::Ref>& root = {});

    Widget*                      customRoot = nullptr;
    std::vector<MouseCapture>    mouseUp;
    std::weak_ptr<Widget::Ref>   mouseLast;
    std::weak_ptr<Widget::Ref>   mouseOver;
    MouseDownDispatch*           mouseDownInProgress = nullptr;

    std::weak_ptr<Widget::Ref>   focusLast;

    std::vector<UiOverlay*>      overlays;
    Event::MouseButton           mouseLastBtn  = Event::MouseButton::ButtonNone;
    int                          mouseLastId   = 0;
    uint64_t                     mouseLastTime = 0;
    uint64_t                     mouseEvCount  = 0;


    struct Modify final {
      bool ctrlL   = false;
      bool ctrlR   = false;

#ifdef __OSX__
      bool cmdL    = false;
      bool cmdR    = false;
#endif

      bool altL    = false;
      bool altR    = false;

      bool shiftL  = false;
      bool shiftR  = false;
      };
    Modify keyMod;
    KeyEvent::Modifier mkModifier() const;

    struct KeyHold {
      std::weak_ptr<Widget::Ref> ref;
      Event::KeyType             key  = Event::K_NoKey;
      uint32_t                   code = 0;
      };
    std::unordered_map<uint32_t, KeyHold> keyUp;
  };

}

