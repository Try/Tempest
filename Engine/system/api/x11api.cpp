#include "x11api.h"

#ifdef __UNIX__
#include <Tempest/Event>
#include <Tempest/TextCodec>
#include <Tempest/Window>
#include <Tempest/Log>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>

#include <X11/X.h>
#include <X11/Xlib.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/Xatom.h>
#include <X11/Xos.h>
#include <X11/keysymdef.h>
#include <X11/Xutil.h>
#include <X11/Xresource.h>
#if defined(TEMPEST_BUILD_XINPUT2)
#include <X11/extensions/XInput2.h>
#endif
#undef CursorShape

struct HWND final {
  ::Window wnd;
  HWND()=default;
  HWND(::Window w):wnd(w) {
    }
  HWND(Tempest::SystemApi::Window* p) {
    std::memcpy(&wnd,&p,sizeof(wnd));
    }

  HWND& operator = (::Window w) { wnd = w; return *this; }

  operator ::Window() { return wnd; }

  Tempest::SystemApi::Window* ptr() {
    static_assert (sizeof(::Window)<=sizeof(void*),"cannot map X11 window handle to pointer");
    Tempest::SystemApi::Window* ret=nullptr;
    std::memcpy(&ret,&wnd,sizeof(wnd));
    return ret;
    }
  };

using namespace Tempest;

static const char*      wndClassName="Tempest.Window";
static Display*         dpy  = nullptr;
static ::Window         root = {};
static std::atomic_bool isExit{0};
static int              activeCursorChange = 0;
static XIM              xim = 0;

static Atom& WM_DELETE_WINDOW(){
  static Atom w  = XInternAtom( dpy, "WM_DELETE_WINDOW", 0);
  return w;
  }

static Atom& _NET_WM_STATE(){
  static Atom w  = XInternAtom( dpy, "_NET_WM_STATE", 0);
  return w;
  }

static Atom& _NET_WM_STATE_MAXIMIZED_HORZ(){
  static Atom w  = XInternAtom( dpy, "_NET_WM_STATE_MAXIMIZED_HORZ", 0);
  return w;
  }

static Atom& _NET_WM_STATE_MAXIMIZED_VERT(){
  static Atom w  = XInternAtom( dpy, "_NET_WM_STATE_MAXIMIZED_VERT", 0);
  return w;
  }

static Atom& _NET_WM_STATE_FULLSCREEN(){
  static Atom w  = XInternAtom( dpy, "_NET_WM_STATE_FULLSCREEN", 0);
  return w;
  }

static bool nativeIsFullscreen(SystemApi::Window *iw) {
  HWND w(iw);

  Atom actualType;
  int actualFormat;
  unsigned long numItems, bytesAfter;
  unsigned char *propertyValue = NULL;
  long maxLength = 1024;

  bool result = false;
  if(XGetWindowProperty(dpy, w, _NET_WM_STATE(),
                        0l, maxLength, False, XA_ATOM, &actualType,
                        &actualFormat, &numItems, &bytesAfter,
                        &propertyValue) == Success) {
    Atom *atoms = reinterpret_cast<Atom*>(propertyValue);
    for(uint32_t i = 0; i < numItems; ++i)
      if(atoms[i] == _NET_WM_STATE_FULLSCREEN()) {
        result = true;
        break;
        }
    }
  XFree(propertyValue);
  return result;
  }

static Event::MouseButton toButton( XButtonEvent& msg ){
  if( msg.button==Button1 )
    return Event::ButtonLeft;

  if( msg.button==Button3 )
    return Event::ButtonRight;

  if( msg.button==Button2 )
    return Event::ButtonMid;

  if( msg.button==8 )
    return Event::ButtonBack;

  if( msg.button==9 )
    return Event::ButtonForward;

  return Event::ButtonNone;
  }

static void maximizeWindow(SystemApi::Window* w) {
  Atom a[2];
  a[0] = _NET_WM_STATE_MAXIMIZED_HORZ();
  a[1] = _NET_WM_STATE_MAXIMIZED_VERT();

  XChangeProperty ( dpy, HWND(w), _NET_WM_STATE(),
    XA_ATOM, 32, PropModeReplace, (unsigned char*)a, 2);
  XSync(dpy,False);
  }

static Cursor invisibleCursor(::Window window) {
  static const char noData[] = {0,0,0,0,0,0,0,0};
  XColor black = {};
  auto   bitmap = XCreateBitmapFromData(dpy,window,noData,8,8);
  auto   cursor = XCreatePixmapCursor(dpy,bitmap,bitmap,&black,&black,0,0);
  XFreePixmap(dpy,bitmap);
  return cursor;
  }

struct WPayload {
  Tempest::Window* owner      = nullptr;
  XIC              xic        = nullptr;
  bool             fullscreen = false;
#if defined(TEMPEST_BUILD_XINPUT2)
  std::chrono::steady_clock::time_point  relativeRetryAfter        = {};
  uint64_t                              relativeCaptureGeneration = 0;
  bool                                  relativeFallback          = false;
#endif
  };

struct X11Api::Private {
  std::unordered_map<SystemApi::Window*,WPayload> windows;

  SystemApi::Window* relativeWindow = nullptr;
  double             relativeX      = 0;
  double             relativeY      = 0;

#if defined(TEMPEST_BUILD_XINPUT2)
  struct RelativeAxes {
    int              x = -1;
    int              y = -1;
    std::vector<int> unsupported;
    };

  std::unordered_map<int,RelativeAxes> relativeAxes;

  bool          xiInitialized       = false;
  bool          xiAvailable         = false;
  int           xiOpcode            = 0;
  int           relativeMaster      = 0;
  unsigned long relativeStartSerial = 0;

  bool supportsRelativeMouseMode() {
    if(xiInitialized)
      return xiAvailable;
    xiInitialized = true;
    if(dpy==nullptr)
      return false;

    int         eventBase = 0;
    int         errorBase = 0;
    int         major     = 2;
    int         minor     = 1;
    const auto* disabled  = std::getenv("TEMPEST_DISABLE_XINPUT2");
    if(disabled!=nullptr && std::strcmp(disabled,"1")==0)
      return false;

    if(XQueryExtension(dpy,"XInputExtension",&xiOpcode,&eventBase,&errorBase) &&
       XIQueryVersion(dpy,&major,&minor)==Success) {
      // XI 2.1 introduced the RawEvent source device ID needed for axis mapping.
      xiAvailable = major>2 || (major==2 && minor>=1);
      }
    return xiAvailable;
    }

  int clientPointer() {
    int master = 0;
    if(XIGetClientPointer(dpy,None,&master))
      return master;

    // A core pointer request assigns the default ClientPointer when none is set.
    ::Window rootWin = None;
    ::Window child   = None;
    int      rootX   = 0;
    int      rootY   = 0;
    int      winX    = 0;
    int      winY    = 0;
    unsigned mask    = 0;
    XQueryPointer(dpy,root,&rootWin,&child,&rootX,&rootY,&winX,&winY,&mask);
    if(XIGetClientPointer(dpy,None,&master))
      return master;

    master = 0;
    int   count = 0;
    auto* info  = XIQueryDevice(dpy,XIAllMasterDevices,&count);
    if(info==nullptr)
      return 0;
    for(int i=0; i<count; ++i) {
      if(info[i].use!=XIMasterPointer || !info[i].enabled)
        continue;
      if(master!=0) {
        master = 0; // No unambiguous ClientPointer, use legacy input.
        break;
        }
      master = info[i].deviceid;
      }
    XIFreeDeviceInfo(info);
    return master;
    }

  bool updateRelativeAxes(int master) {
    relativeAxes.clear();
    static const auto relX       = XInternAtom(dpy,"Rel X",False);
    static const auto relY       = XInternAtom(dpy,"Rel Y",False);
    static const auto absX       = XInternAtom(dpy,"Abs X",False);
    static const auto absY       = XInternAtom(dpy,"Abs Y",False);
    static const auto horizWheel = XInternAtom(dpy,"Rel Horiz Wheel",False);
    static const auto vertWheel  = XInternAtom(dpy,"Rel Vert Wheel",False);

    int   count = 0;
    auto* info  = XIQueryDevice(dpy,XIAllDevices,&count);
    if(info==nullptr)
      return false;

    bool usable = false;
    for(int i=0; i<count; ++i) {
      RelativeAxes axes;
      for(int r=0; r<info[i].num_classes; ++r) {
        auto* cls = info[i].classes[r];
        if(cls->type!=XIValuatorClass)
          continue;
        auto* val    = reinterpret_cast<XIValuatorClassInfo*>(cls);
        bool  scroll = val->label!=None && (val->label==horizWheel || val->label==vertWheel);
#if defined(XIScrollClass)
        for(int s=0; !scroll && s<info[i].num_classes; ++s) {
          auto* other = info[i].classes[s];
          if(other->type==XIScrollClass && reinterpret_cast<XIScrollClassInfo*>(other)->number==val->number)
            scroll = true;
          }
#endif
        if(scroll)
          continue;

        const bool horizontal = (relX!=None && val->label==relX) || (val->label==None && val->number==0);
        const bool vertical   = (relY!=None && val->label==relY) || (val->label==None && val->number==1);
        if(val->mode==XIModeRelative && horizontal) {
          axes.x = val->number;
          } else if(val->mode==XIModeRelative && vertical) {
          axes.y = val->number;
          } else if(horizontal || vertical || val->number==0 || val->number==1 ||
                    (val->label!=None && (val->label==absX || val->label==absY))) {
          axes.unsupported.push_back(val->number);
          }
        }

      if(info[i].enabled && (axes.x>=0 || axes.y>=0) &&
         ((info[i].use==XIMasterPointer && info[i].deviceid==master) ||
          (info[i].use==XISlavePointer && info[i].attachment==master))) {
        usable = true;
        }
      relativeAxes.emplace(info[i].deviceid,std::move(axes));
      }
    XIFreeDeviceInfo(info);
    return usable;
    }

  bool selectRelativeMouse(bool enable) {
    unsigned char rawMask[XIMaskLen(XI_RawMotion)]           = {};
    unsigned char deviceMask[XIMaskLen(XI_HierarchyChanged)] = {};
    if(enable) {
      XISetMask(rawMask,XI_RawMotion);
      XISetMask(deviceMask,XI_HierarchyChanged);
      XISetMask(deviceMask,XI_DeviceChanged);
      }
    XIEventMask masks[] = {
      {XIAllMasterDevices,int(sizeof(rawMask)),rawMask},
      {XIAllDevices,int(sizeof(deviceMask)),deviceMask}
      };
    return XISelectEvents(dpy,root,masks,2)==Success;
    }

  void onRawMotion(const XIRawEvent& event) {
    if(relativeWindow==nullptr || event.serial<relativeStartSerial || event.deviceid!=relativeMaster)
      return;
    const int source = event.sourceid!=0 ? event.sourceid : event.deviceid;
    auto      it     = relativeAxes.find(source);
    if(it==relativeAxes.end()) {
      if(!updateRelativeAxes(relativeMaster)) {
        releaseRelativeMouse();
        return;
        }
      it = relativeAxes.find(source);
      }
    if(it==relativeAxes.end()) {
      fallbackRelativeMouse();
      return;
      }

    double        dx    = 0;
    double        dy    = 0;
    const double* value = event.raw_values;
    for(int axis=0; axis<event.valuators.mask_len*8; ++axis) {
      if(!XIMaskIsSet(event.valuators.mask,axis))
        continue;
      for(int unsupported : it->second.unsupported) {
        if(axis==unsupported) {
          fallbackRelativeMouse();
          return;
          }
        }
      if(axis==it->second.x)
        dx = *value;
      if(axis==it->second.y)
        dy = *value;
      ++value;
      }
    relativeX += dx;
    relativeY += dy;
    }

  void fallbackRelativeMouse() {
    // Real absolute motion on a mixed seat retires capture for this request.
    // Immediate retries would repeatedly lose motion from the same source.
    if(auto* p = findWindow(relativeWindow))
      p->relativeFallback = true;
    releaseRelativeMouse();
    }

  void onGenericEvent(XGenericEventCookie& cookie) {
    if(!xiAvailable || cookie.extension!=xiOpcode || !XGetEventData(dpy,&cookie))
      return;
    if(cookie.evtype==XI_RawMotion) {
      onRawMotion(*static_cast<XIRawEvent*>(cookie.data));
      }
    else if(relativeWindow!=nullptr && cookie.evtype==XI_HierarchyChanged) {
      if(clientPointer()!=relativeMaster || !updateRelativeAxes(relativeMaster)) {
        releaseRelativeMouse();
        }
      }
    else if(relativeWindow!=nullptr && cookie.evtype==XI_DeviceChanged) {
      if(!updateRelativeAxes(relativeMaster))
        releaseRelativeMouse();
      }
    XFreeEventData(dpy,&cookie);
    }
#endif

  void releaseRelativeMouse(bool cancelButtons = true) {
    if(relativeWindow==nullptr)
      return;
    auto* p        = findWindow(relativeWindow);
    relativeWindow = nullptr;
    relativeX      = 0;
    relativeY      = 0;
#if defined(TEMPEST_BUILD_XINPUT2)
    if(p!=nullptr)
      ++p->relativeCaptureGeneration;
    relativeMaster = 0;
    selectRelativeMouse(false);
    XUngrabPointer(dpy,CurrentTime);
    XFlush(dpy);
#endif
    if(cancelButtons && p!=nullptr && p->owner!=nullptr)
      SystemApi::dispatchMouseCancel(*p->owner);
    }

  bool setRelativeMouseMode(SystemApi::Window* w, bool enable) {
    auto* p = findWindow(w);
    if(p==nullptr)
      return false;
    if(!enable) {
#if defined(TEMPEST_BUILD_XINPUT2)
      p->relativeRetryAfter = {};
      p->relativeFallback  = false;
#endif
      if(relativeWindow==w)
        releaseRelativeMouse();
      return false;
      }
    if(relativeWindow==w)
      return true;
#if defined(TEMPEST_BUILD_XINPUT2)
    if(!supportsRelativeMouseMode() || p->relativeFallback)
      return false;
    const auto now = std::chrono::steady_clock::now();
    if(now<p->relativeRetryAfter)
      return false;
    // Temporary pointer grabs must not cause a synchronous X round trip each frame.
    p->relativeRetryAfter = now + std::chrono::milliseconds(250);

    ::Window focus    = None;
    int      revertTo = 0;
    XGetInputFocus(dpy,&focus,&revertTo);
    if(focus!=HWND(w))
      return false;

    if(relativeWindow!=nullptr) {
      releaseRelativeMouse();
      if(relativeWindow!=nullptr || findWindow(w)==nullptr)
        return relativeWindow==w;
      // Cancellation callbacks may change focus or destroy a window.
      XGetInputFocus(dpy,&focus,&revertTo);
      if(focus!=HWND(w))
        return false;
      }
    const int master = clientPointer();
    if(master==0)
      return false;
    if(!updateRelativeAxes(master))
      return false;
    const auto cursor = invisibleCursor(HWND(w));
    if(!selectRelativeMouse(true)) {
      XFreeCursor(dpy,cursor);
      return false;
      }
    // Select first, so no raw reports are lost between the grab and event selection.
    relativeStartSerial = NextRequest(dpy);
    // With owner_events=True, X11 may deliver the same raw event through both routes.
    const int status = XGrabPointer(dpy,HWND(w),False,ButtonPressMask|ButtonReleaseMask|PointerMotionMask,
                                    GrabModeAsync,GrabModeAsync,HWND(w),cursor,CurrentTime);
    XFreeCursor(dpy,cursor);
    if(status!=GrabSuccess) {
      selectRelativeMouse(false);
      XFlush(dpy);
      return false;
      }

    relativeMaster = master;
    relativeWindow = w;
    relativeX      = 0;
    relativeY      = 0;
    XFlush(dpy);
    return true;
#else
    return false;
#endif
    }

  void onFocus(SystemApi::Window* w, bool focused) {
#if defined(TEMPEST_BUILD_XINPUT2)
    if(auto* p = findWindow(w))
      p->relativeRetryAfter = {};
#endif
    if(!focused && relativeWindow==w)
      releaseRelativeMouse();
    }

  void onCreateWindow(SystemApi::Window* w, Tempest::Window *owner) {
    WPayload p;
    p.owner = owner;
    windows[w] = p;
    }

  void onDestroyWindow(SystemApi::Window* w){
    if(relativeWindow==w)
      releaseRelativeMouse(false);
    if(auto p = findWindow(w)) {
      XDestroyIC(p->xic);
      }
    windows.erase(w); //NOTE: X11 can send events to dead window
    }

  void setXIC(SystemApi::Window* w, XIC xic) {
    if(auto p = findWindow(w)) {
      p->xic = xic;
      }
    }

  XIC xicOf(SystemApi::Window* w) {
    if(auto p = findWindow(w)) {
      return p->xic;
      }
    return nullptr;
    }

  WPayload* findWindow(SystemApi::Window* w) {
    auto it = windows.find(w);
    if(it==windows.end())
      return nullptr;
    return &it->second;
    }

  void trackFullscreen(SystemApi::Window *w) {
    if(auto p = findWindow(w)) {
      p->fullscreen = nativeIsFullscreen(w);
      }
    }

  bool isFullscreen(SystemApi::Window *w) {
    if(auto p = findWindow(w)) {
      return p->fullscreen;
      }
    return false;
    }
  };

X11Api::X11Api() {
  static const TranslateKeyPair k[] = {
    { XK_Control_L, Event::K_LControl },
    { XK_Control_R, Event::K_RControl },

    { XK_Shift_L,   Event::K_LShift   },
    { XK_Shift_R,   Event::K_RShift   },

    { XK_Alt_L,     Event::K_LAlt     },
    { XK_Alt_R,     Event::K_RAlt     },

    { XK_Insert,    Event::K_Insert   },
    { XK_Delete,    Event::K_Delete   },
    { XK_Home,      Event::K_Home     },
    { XK_End,       Event::K_End      },
    { XK_Page_Up,   Event::K_PageUp   },
    { XK_Page_Down, Event::K_PageDown },

    { XK_Left,      Event::K_Left     },
    { XK_Right,     Event::K_Right    },
    { XK_Up,        Event::K_Up       },
    { XK_Down,      Event::K_Down     },

    { XK_Escape,    Event::K_ESCAPE   },
    { XK_Tab,       Event::K_Tab      },
    { XK_BackSpace, Event::K_Back     },
    { XK_Pause,     Event::K_Pause    },
    { XK_Return,    Event::K_Return   },
    { XK_space,     Event::K_Space    },
    { XK_Caps_Lock, Event::K_CapsLock },

    { XK_F1,        Event::K_F1       },
    {   48,         Event::K_0        },
    {   97,         Event::K_A        },

    { 0,            Event::K_NoKey    }
    };
  setupKeyTranslate(k,24);

  impl.reset(new Private());

  XInitThreads();
  XrmInitialize();
  dpy = XOpenDisplay(nullptr);

  if(dpy != nullptr) {
    root = DefaultRootWindow(dpy);
    }

  // X input method setup, only strictly necessary for intl key text
  // loads the XMODIFIERS environment variable to see what IME to use
  XSetLocaleModifiers("");

  xim = XOpenIM(dpy, 0, 0, 0);
  if(xim==nullptr){
    // fallback to internal input method
    XSetLocaleModifiers("@im=none");
    xim = XOpenIM(dpy, 0, 0, 0);
    }
  }

X11Api::~X11Api() {
  impl->releaseRelativeMouse(false);
  impl.reset();
  }

void* X11Api::display() {
  SystemApi::inst();
  return dpy;
  }

void X11Api::alignGeometry(SystemApi::Window *w, Tempest::Window& owner) {
  XWindowAttributes xwa={};
  if(XGetWindowAttributes(dpy, HWND(w), &xwa)) {
    owner.setPosition(xwa.x,xwa.y);
    Tempest::SizeEvent e(xwa.width, xwa.height);
    SystemApi::dispatchResize(owner,e);
    }
  }

SystemApi::Window *X11Api::implCreateWindow(Tempest::Window *owner, uint32_t w, uint32_t h) {
  if(dpy==nullptr)
    return nullptr;

  long visualMask = VisualScreenMask;
  int numberOfVisuals;
  XVisualInfo vInfoTemplate = {};
  vInfoTemplate.screen = DefaultScreen(dpy);
  XVisualInfo * vi = XGetVisualInfo(dpy, visualMask, &vInfoTemplate, &numberOfVisuals);

  Colormap cmap;
  cmap = XCreateColormap(dpy, root, vi->visual, AllocNone);

  XSetWindowAttributes swa={};
  swa.colormap   = cmap;
  swa.event_mask = PointerMotionMask | EnterWindowMask | ExposureMask |
                   ButtonPressMask | ButtonReleaseMask |
                   KeyPressMask | KeyReleaseMask |
                   FocusChangeMask | StructureNotifyMask |
                   PropertyChangeMask;

  HWND win = XCreateWindow( dpy, root, 0, 0, w, h,
                            0, vi->depth, InputOutput, vi->visual,
                            CWColormap | CWEventMask, &swa );
  if(win==0)
    return nullptr;

  Atom prot[] = {WM_DELETE_WINDOW()};
  XSetWMProtocols(dpy, win, prot, 1);

  XStoreName(dpy, win, "");

  XFreeColormap( dpy, cmap );
  XFree(vi);

  auto ret = reinterpret_cast<SystemApi::Window*>(win.ptr());
  impl->onCreateWindow(ret, owner);
  XMapWindow(dpy, win);
  XSync(dpy,False);

  // X input context, you can have multiple for text boxes etc, but having a
  // single one is the easiest.
  XIC xic = XCreateIC(xim,
                      XNInputStyle,   XIMPreeditNothing | XIMStatusNothing,
                      XNClientWindow, win,
                      XNFocusWindow,  win,
                      NULL);
  XSetICFocus(xic);
  impl->setXIC(ret, xic);

  if(owner!=nullptr)
    alignGeometry(win.ptr(),*owner);
  return ret;
  }

SystemApi::Window *X11Api::implCreateWindow(Tempest::Window *owner, SystemApi::ShowMode sm) {
  if(dpy==nullptr)
    return nullptr;

  Screen* s = DefaultScreenOfDisplay(dpy);
  if(s==nullptr)
    return nullptr;

  int width = s->width;
  int height = s->height;
  SystemApi::Window* hwnd = nullptr;

  switch(sm) {
    case Hidden:
      hwnd = implCreateWindow(owner,1, 1);
      // TODO: make window invisible
      break;
    case Normal:
      hwnd = implCreateWindow(owner,800, 600);
      break;
    case Minimized:
      // TODO
      hwnd = implCreateWindow(owner,width, height);
      break;
    case Maximized:
      // TODO
      hwnd = implCreateWindow(owner,width, height);
      if(hwnd!=nullptr)
        maximizeWindow(hwnd);
      break;
    case FullScreen:
      hwnd = implCreateWindow(owner,width, height);
      if(hwnd!=nullptr)
        implSetAsFullscreen(hwnd,true);
      break;
    }
  if(hwnd!=nullptr)
    impl->trackFullscreen(hwnd);
  return hwnd;
  }

void X11Api::implDestroyWindow(SystemApi::Window *w) {
  impl->onDestroyWindow(w);
  XDestroyWindow(dpy, HWND(w));
  }

bool X11Api::implSetAsFullscreen(SystemApi::Window *w, bool fullScreen) {
  // https://specifications.freedesktop.org/wm-spec/1.3/ar01s05.html#idm45164785855248
  const int _NET_WM_STATE_REMOVE = 0;
  const int _NET_WM_STATE_ADD    = 1;

  XEvent e = {};
  e.xclient.type         = ClientMessage;
  e.xclient.window       = HWND(w);
  e.xclient.message_type = _NET_WM_STATE();
  e.xclient.format       = 32;
  e.xclient.data.l[0]    = fullScreen ? _NET_WM_STATE_ADD : _NET_WM_STATE_REMOVE;
  e.xclient.data.l[1]    = _NET_WM_STATE_FULLSCREEN();
  e.xclient.data.l[2]    = 0;    // no second property to toggle
  e.xclient.data.l[3]    = 0;

  XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
  XSync(dpy, False);
  impl->trackFullscreen(w);
  return true;
  }

bool X11Api::implIsFullscreen(SystemApi::Window *w) {
  return impl->isFullscreen(w);
  }

float X11Api::implUiScale(SystemApi::Window *w) {
#if 1
  // no working implementation yet
  return 1.0;
#elif 0
  const Screen* screen = DefaultScreenOfDisplay(dpy);
  if(screen==nullptr)
    return 1;

  const float mm_per_inc = 25.4f;
  const float xscale = float(screen->width *mm_per_inc) / float(screen->mwidth);
  const float yscale = float(screen->height*mm_per_inc) / float(screen->mheight);

  Log::d(screen->width, " ", screen->mwidth);
  return std::min(xscale, yscale) / 96.f;
#else
  // Based on GLFW getSystemContentScale

  // Start by assuming the default X11 DPI
  // NOTE: Some desktop environments (KDE) may remove the Xft.dpi field when it
  //       would be set to 96, so assume that is the case if we cannot find it
  float dpi = 96.f;

  // NOTE: Basing the scale on Xft.dpi where available should provide the most
  //       consistent user experience (matches Qt, Gtk, etc), although not
  //       always the most accurate one
  const char* rms = XResourceManagerString(dpy);
  if(rms!=nullptr) {
    XrmDatabase db = XrmGetStringDatabase(rms);
    if(db!=nullptr) {
      XrmValue value;
      char* type = NULL;

      if(XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value)) {
        if(type && strcmp(type, "String") == 0) {
          dpi = std::atof(value.addr);
          }
        }

      XrmDestroyDatabase(db);
      }
    }

  return dpi/96.f;
#endif
  }

void X11Api::implSetWindowTitle(SystemApi::Window *w, const char *utf8) {
  // XStoreName(dpy, HWND(w), utf8);
  Xutf8SetWMProperties(dpy, HWND(w), utf8, nullptr, nullptr, 0, nullptr, nullptr, nullptr);
  }

void X11Api::implSetCursorPosition(SystemApi::Window *w, int x, int y) {
  if(impl->relativeWindow==w)
    return;
  // activeCursorChange = 1;
  XWarpPointer(dpy, None, HWND(w), 0, 0, 0, 0, x, y);
  XFlush(dpy);

  // remove mouse evennts generated in between previous MotionNotify and XWarpPointer
  XEvent evt = {};
  while(XCheckMaskEvent(dpy, PointerMotionMask, &evt)) {
    (void)evt;
    // Log::d("");
    }
  }

void X11Api::implShowCursor(SystemApi::Window *w, CursorShape show) {
  HWND hwnd(w);

  if(show==CursorShape::Hidden) {
    const auto cursor = invisibleCursor(hwnd);
    XDefineCursor(dpy,hwnd,cursor);
    XFreeCursor(dpy,cursor);
    } else {
    const char* name = nullptr;
    switch(show) {
      case CursorShape::Arrow:
      case CursorShape::Hidden:
        break;
      case CursorShape::IBeam:
        name = "xterm";
        break;
      case CursorShape::SizeHor:
        name = "size_hor";
        break;
      case CursorShape::SizeVer:
        name = "size_ver";
        break;
      case CursorShape::SizeFDiag:
        name = "size_fdiag";
        break;
      case CursorShape::SizeBDiag:
        name = "size_bdiag";
        break;
      case CursorShape::SizeAll:
        name = "size_all";
        break;
      }
    Cursor c = name==nullptr ? 0 : XcursorLibraryLoadCursor(dpy,name);
    if(c==0) {
      XUndefineCursor(dpy, hwnd);
      } else {
      XDefineCursor(dpy, hwnd, c);
      XFreeCursor(dpy, c);
      }
    }

  XSync(dpy, False);
  }

bool X11Api::implSupportsRelativeMouseMode() {
#if defined(TEMPEST_BUILD_XINPUT2)
  return impl->supportsRelativeMouseMode();
#else
  return false;
#endif
  }

bool X11Api::implSetRelativeMouseMode(SystemApi::Window* w, bool enable) {
  return impl->setRelativeMouseMode(w,enable);
  }

uint64_t X11Api::implRelativeMouseCaptureGeneration(SystemApi::Window* w) {
#if defined(TEMPEST_BUILD_XINPUT2)
  if(auto* p = impl->findWindow(w))
    return p->relativeCaptureGeneration;
#endif
  return 0;
  }

PointF X11Api::implTakeRelativeMouseDelta(SystemApi::Window* w) {
  if(impl->relativeWindow!=w)
    return {};
  const PointF delta(float(impl->relativeX),float(impl->relativeY));
  impl->relativeX = 0;
  impl->relativeY = 0;
  return delta;
  }

Rect X11Api::implWindowClientRect(SystemApi::Window *w) {
  XWindowAttributes xwa;
  XGetWindowAttributes(dpy, HWND(w), &xwa);

  return Rect( xwa.x, xwa.y, xwa.width, xwa.height );
  }

void X11Api::implExit() {
  isExit.store(true);
  }

bool X11Api::implIsRunning() {
  return !isExit.load();
  }

int X11Api::implExec(SystemApi::AppCallBack &cb) {
  // main message loop
  while (!isExit.load()) {
    implProcessEvents(cb);
    }
  impl->releaseRelativeMouse();
  return 0;
  }

void X11Api::implProcessEvents(SystemApi::AppCallBack &cb) {
  // main message loop
  if(XPending(dpy)>0) {
    XEvent xev={};
    XNextEvent(dpy, &xev);

    if(xev.type==GenericEvent) {
#if defined(TEMPEST_BUILD_XINPUT2)
      impl->onGenericEvent(xev.xcookie);
#endif
      return;
      }

    HWND hWnd = xev.xclient.window;
    auto it = impl->findWindow(hWnd.ptr());
    if(it==nullptr || it->owner==nullptr)
      return;
    Tempest::Window& cb = *it->owner;
    switch( xev.type ) {
      case ClientMessage: {
        if(xev.xclient.data.l[0] == long(WM_DELETE_WINDOW())){
          SystemApi::exit();
          }
        break;
        }
      case ConfigureNotify: {
        cb.setPosition(xev.xconfigure.x, xev.xconfigure.y);
        if(xev.xconfigure.width !=cb.w() || xev.xconfigure.height!=cb.h()) {
          Tempest::SizeEvent e(xev.xconfigure.width, xev.xconfigure.height);
          SystemApi::dispatchResize(cb,e);
          }
        break;
        }
      case UnmapNotify:
      case DestroyNotify: {
        impl->onFocus(hWnd.ptr(),false);
        break;
        }
      case PropertyNotify:{
        impl->trackFullscreen(hWnd.ptr());
        break;
        }
      case MappingNotify:
        XRefreshKeyboardMapping(&xev.xmapping);
        break;
      case ButtonPress:
      case ButtonRelease: {
        if(xev.xbutton.button==Button4 || xev.xbutton.button==Button5) {
          int ticks = 0;
          if( xev.xbutton.button == Button4 ) {
            ticks = 120;
            }
          else if ( xev.xbutton.button == Button5 ) {
            ticks = -120;
            }
          if(xev.type==ButtonPress) {
            Tempest::MouseEvent e( xev.xbutton.x,
                                   xev.xbutton.y,
                                   Tempest::Event::ButtonNone,
                                   Event::M_NoModifier,
                                   ticks,
                                   0,
                                   Event::MouseWheel );
            SystemApi::dispatchMouseWheel(cb, e);
            }
          } else {
          MouseEvent e( xev.xbutton.x,
                        xev.xbutton.y,
                        toButton( xev.xbutton ),
                        Event::M_NoModifier,
                        0,
                        0,
                        xev.type==ButtonPress ? Event::MouseDown : Event::MouseUp );
          if(xev.type==ButtonPress)
            SystemApi::dispatchMouseDown(cb, e); else
            SystemApi::dispatchMouseUp(cb, e);
          }
        break;
        }
      case EnterNotify: {
        if(impl->relativeWindow==hWnd.ptr())
          break;
        MouseEvent e( xev.xcrossing.x,
                      xev.xcrossing.y,
                      Event::ButtonNone,
                      Event::M_NoModifier,
                      0,
                      0,
                      Event::MouseMove );
        SystemApi::dispatchMouseMove(cb,e);
        implShowCursor(hWnd.ptr(),SystemApi::cursorShape(cb));
        break;
        }
      case FocusIn: {
        impl->onFocus(hWnd.ptr(),true);
        FocusEvent e(true, Event::UnknownReason);
        SystemApi::dispatchFocus(cb, e);
        break;
        }
      case FocusOut: {
        impl->onFocus(hWnd.ptr(),false);
        if(auto* p = impl->findWindow(hWnd.ptr())) {
          if(p->owner!=nullptr) {
            FocusEvent e(false, Event::UnknownReason);
            SystemApi::dispatchFocus(*p->owner,e);
            }
          }
        break;
        }
      case MotionNotify: {
        if(impl->relativeWindow==hWnd.ptr())
          break;
        if(activeCursorChange == 1) {
          // FIXME: mouse behave crazy in OpenGothic
          activeCursorChange = 0;
          break;
          }
        MouseEvent e( xev.xmotion.x,
                      xev.xmotion.y,
                      Event::ButtonNone,
                      Event::M_NoModifier,
                      0,
                      0,
                      Event::MouseMove  );
        SystemApi::dispatchMouseMove(cb, e);
        break;
        }
      case KeyPress:
      case KeyRelease: {
        KeySym ksym = XLookupKeysym(&xev.xkey,0);
        KeySym base = ksym; // without modifiers, Xutf8LookupString returns upper-case keysym with shift
        XIC    xic  = impl->xicOf(hWnd.ptr());

        char txt[64]={};
        if(xic!=nullptr) {
          XEvent xev2 = xev;
          xev2.type = KeyPress; // HACK: Their behavior when a client passes a KeyRelease event is undefined.
          Status status = {};
          Xutf8LookupString(xic, &xev2.xkey, txt, sizeof(txt)-1, &ksym, &status);
          if(status == XBufferOverflow) {
            txt[0] = '\0';
            }
          // XLookupString(&xev.xkey, txt, sizeof(txt)-1, ksym, nullptr );
          }

        auto u16 = TextCodec::toUtf16(txt); // TODO: remove dynamic allocation
        auto key = SystemApi::translateKey(base);

        uint32_t scan = xev.xkey.keycode;
        // printf("%s\n",txt);

        Tempest::KeyEvent e(Event::KeyType(key),uint32_t(u16.size()>0 ? u16[0] : 0),Event::M_NoModifier,(xev.type==KeyPress) ? Event::KeyDown : Event::KeyUp);
        if(xev.type==KeyPress)
          SystemApi::dispatchKeyDown(cb,e,scan); else
          SystemApi::dispatchKeyUp  (cb,e,scan);
        break;
        }
      }

    std::this_thread::yield();
    } else {
    if(cb.onTimer()==0)
      std::this_thread::yield();
    for(auto& i:impl->windows) {
      if(i.second.owner==nullptr)
        continue;
      SystemApi::dispatchRender(*i.second.owner);
      }
    }
  }

#endif
