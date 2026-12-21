#pragma once

#include "../gamecontroller.h"

#include <memory>
#include <vector>

namespace Tempest::Detail {

class MacosControllerApi final {
  public:
    MacosControllerApi() = default;
    MacosControllerApi(const MacosControllerApi&) = delete;
    MacosControllerApi& operator=(const MacosControllerApi&) = delete;

    auto controllers() -> std::vector<GameController>;

  private:
    struct Impl;
    class Controller;

    std::shared_ptr<Impl> impl;
  };

}
