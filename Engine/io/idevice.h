#pragma once

#include <cstddef>
#include <cstdint>

namespace Tempest {

class IDevice {
  public:
    IDevice()=default;
    IDevice(const IDevice&)=delete;
    IDevice& operator = (const IDevice&)=delete;

    virtual ~IDevice();
    [[nodiscard]] virtual size_t  read(void* to, size_t sz) = 0;
    [[nodiscard]] virtual size_t  size() const              = 0;
    [[nodiscard]] virtual uint8_t peek()                    = 0;
    [[nodiscard]] virtual size_t  seek(size_t advance)      = 0;
    [[nodiscard]] virtual size_t  unget(size_t advance)     = 0;
  };

}
