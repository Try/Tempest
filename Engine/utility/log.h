#pragma once

#include <mutex>
#include <cstdint>
#include <thread>
#include <concepts>
#include <type_traits>
#include <functional>
#include <string>
#include <string_view>

namespace Tempest{

class Log final {
  public:
    enum Mode : uint8_t {
      Info,
      Error,
      Debug
      };

    template< class ... Args >
    static void i(const Args& ... args){
      Context ctx;
      ctx.mode = Info;
      printImpl(ctx,ctx.buffer,sizeof(ctx.buffer),args...);
      }

    template< class ... Args >
    static void d(const Args& ... args){
      Context ctx;
      ctx.mode = Debug;
      printImpl(ctx,ctx.buffer,sizeof(ctx.buffer),args...);
      }

    template< class ... Args >
    static void e(const Args& ... args){
      Context ctx;
      ctx.mode = Error;
      printImpl(ctx,ctx.buffer,sizeof(ctx.buffer),args...);
      }

    static void setOutputCallback(std::function<void(Mode mode, const char* text)> f);

  private:
    struct Context {
      Mode mode;
      char buffer[256];
      };

    struct Globals {
      std::function<void(Log::Mode, const char*)> outFn;
      std::recursive_mutex                        sync;
      };

    Log() = delete;

    static Globals& globals();

    static void flush(Context& ctx, char*& msg, size_t& count);
    static void write(Context& ctx, char*& out, size_t& count, const std::string& msg);
    static void write(Context& ctx, char*& out, size_t& count, std::string_view   msg);
    static void write(Context& ctx, char*& out, size_t& count, const char*        msg);
    static void write(Context& ctx, char*& out, size_t& count, char               msg);
    static void write(Context& ctx, char*& out, size_t& count, float              msg);
    static void write(Context& ctx, char*& out, size_t& count, double             msg);
    static void write(Context& ctx, char*& out, size_t& count, const void*        msg);
    static void write(Context& ctx, char*& out, size_t& count, std::thread::id    msg);

    template <class T>
      requires(std::integral<T> || (std::is_enum_v<T> && std::is_convertible_v<T, int>))
    static void write(Context& ctx, char*& out, size_t& count, T msg) {
      if constexpr(std::same_as<T, bool>) {
        write(ctx, out, count, msg ? '1' : '0');
        }
      else if constexpr(std::is_enum_v<T>) {
        write(ctx, out, count, +msg);
        }
      else if constexpr(std::signed_integral<T>) {
        writeInt(ctx, out, count, msg);
        }
      else {
        writeUInt(ctx, out, count, msg);
        }
      }

    static void writeInt(Context& ctx, char*& out, size_t& count, int64_t msg) {
      uint64_t value = uint64_t(msg);
      if(msg < 0) {
        write(ctx, out, count, '-');
        value = 0 - value;
        }
      writeUInt(ctx, out, count, value);
      }

    static void writeUInt(Context& ctx, char*& out, size_t& count, uint64_t msg) {
      char  buf[32];
      char* end = buf + sizeof(buf);
      char* pos = end;
      do {
        *--pos = char('0' + msg % 10);
        msg /= 10;
        } while(msg != 0);
      write(ctx, out, count, std::string_view(pos, size_t(end - pos)));
      }

    template <class... Args>
    static void printImpl(Context& ctx, char* out, size_t count, const Args&... args) {
      (write(ctx, out, count, args), ...);
      flush(ctx, out, count);
      }
  };
}
