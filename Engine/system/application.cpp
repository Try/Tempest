#include "application.h"

#include <Tempest/SystemApi>
#include <Tempest/Timer>
#include <Tempest/Style>
#include <Tempest/Font>

#include <vector>
#include <thread>
#include <chrono>

#include "utility/spinlock.h"
#include "builtin_fonts.h"

#if defined(__OSX__)
#include "system/controller/macoscontrollerapi.h"
#endif

using namespace Tempest;
using namespace Tempest::Detail;

struct Application::Impl : SystemApi::AppCallBack {
  std::vector<Timer*> timer;
  size_t              timerI=size_t(-1);

  const Style*        style=nullptr;
  Font                font;

  SpinLock            fontSync;
  Font                fontDef;

  Font& defaultFont() {
    std::lock_guard<SpinLock> guard(fontSync);
    if(!fontDef.isEmpty())
      return fontDef;
    auto regular = AppFonts::get("Roboto-Regular.ttf");
    auto bold    = AppFonts::get("Roboto-Bold.ttf");
    auto italic  = AppFonts::get("Roboto-Italic.ttf");
    auto bItalic = AppFonts::get("Roboto-BoldItalic.ttf");

    fontDef = Font(FontElement(regular.data, regular.len),
                   FontElement(bold.data, bold.len),
                   FontElement(italic.data, italic.len),
                   FontElement(bItalic.data, bItalic.len));
    return fontDef;
    }

  void addTimer(Timer& t){
    timer.push_back(&t);
    }

  void delTimer(Timer& t){
    for(size_t i=0;i<timer.size();++i)
      if(timer[i]==&t){
        timer.erase(timer.begin()+int(i));
        if(timerI>=i)
          timerI--;
        return;
        }
    }

  uint32_t onTimer() override {
    auto now = Application::tickCount();
    size_t count=0;
    for(timerI=0;timerI<timer.size();++timerI){
      Timer& t = *timer[timerI];
      if(t.process(now))
        count++;
      }
    return uint32_t(count);
    }

  uint64_t timeToTimer() const override {
    auto     now = Application::tickCount();
    uint64_t ret = std::numeric_limits<uint64_t>::max();
    for(size_t i=0; i<timer.size(); ++i) {
      Timer& t = *timer[i];
      if(!t.m.running)
        continue;
      const uint64_t due = t.m.lastEmit+t.m.interval;
      if(now>=due)
        return 0;
      ret = std::min(ret, due-now);
      }
    return ret;
    }

  void setStyle(const Style* s) {
    if(style!=nullptr)
      style->implDecRef();
    style = s;
    if(style!=nullptr)
      style->implAddRef();
    }
  };

Application::Impl Application::impl = {};

Application::Application() {
  }

Application::~Application(){
  impl.fontDef = Font();
  impl.font    = Font();
  }

void Application::sleep(const uint32_t msecIn) {
  // partially based on : https://blog.bearcats.nl/perfect-sleep-function/
  const auto     wtime         = std::chrono::milliseconds(msecIn);
  const auto     start         = std::chrono::steady_clock::now();
  const auto     end           = start + wtime;
  const uint32_t wtGranularity = 8;

  if(msecIn > wtGranularity) {
    std::this_thread::sleep_for(std::chrono::milliseconds(msecIn-wtGranularity));
    }

  using namespace std::chrono_literals;

  auto step     = std::chrono::duration_cast<std::chrono::steady_clock::duration>(2ms);
  auto now      = std::chrono::steady_clock::now();
  auto fineStep = step;
  if(end-now > 2*step) {
    const auto t = now;
    std::this_thread::sleep_for(500us);
    now      = std::chrono::steady_clock::now();
    fineStep = now-t + 250us;
    }

  while(end-now > step) {
    const auto t = now;
    std::this_thread::sleep_for(1ms);
    now  = std::chrono::steady_clock::now();
    step = std::max(step, now-t);
    }

  while(fineStep < step && end-now > fineStep) {
    const auto t = now;
    std::this_thread::sleep_for(500us);
    now      = std::chrono::steady_clock::now();
    fineStep = std::max(fineStep, now-t + 250us);
    }

  while(true) {
    if(std::chrono::steady_clock::now() >= end)
      break;
    }
  }

uint64_t Application::tickCount() {
  auto now = std::chrono::steady_clock::now();
  auto ms  = std::chrono::time_point_cast<std::chrono::milliseconds>(now);
  return uint64_t(ms.time_since_epoch().count())-uint64_t(INT64_MIN);
  }

int Application::exec(){
  return SystemApi::exec(impl);
  }

bool Application::isRunning() {
  return SystemApi::isRunning();
  }

void Application::processEvents() {
  SystemApi::processEvent(impl);
  }

void Application::setStyle(const Style* stl) {
  impl.setStyle(stl);
  }

const Style& Application::style() {
  if(impl.style!=nullptr) {
    return *impl.style;
    }
  static Style def;
  return def;
  }

void Application::setFont(const Font& fnt) {
  impl.font = fnt;
  }

const Font& Application::font() {
  return impl.font;
  }

const Font& Application::defaultFont() {
  return impl.defaultFont();
  }

void Application::implAddTimer(Timer &t) {
  impl.addTimer(t);
  }

void Application::implDelTimer(Timer &t) {
  impl.delTimer(t);
  }

std::vector<GameController> Application::controllers() {
#if defined(__OSX__)
  MacosControllerApi::requireMainThread();
  static MacosControllerApi api;
  std::vector<GameController> result;
  for(auto& state : api.controllers())
    result.push_back(GameController(std::move(state)));
  return result;
#else
  return {};
#endif
}