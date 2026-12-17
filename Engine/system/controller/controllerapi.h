#pragma once

#include "../gamecontroller.h"

#include <vector>

namespace Tempest {

class ControllerApi final {
  private:
    static std::vector<GameController> controllers();

  friend class Application;
  };

}
