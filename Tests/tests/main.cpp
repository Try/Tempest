#include <gtest/gtest.h>
#include <cstdlib>
#include <filesystem>
#include <string_view>

#include "utils/renderdoc.h"
#include "utils/testoptions.h"

int main(int argc, char *argv[]) {
  RenderDoc rdoc;
  ::testing::InitGoogleTest(&argc, argv);

  for(int i=1; i<argc; ++i)
    if(std::string_view(argv[i])=="--null-gpu")
      TestOptions::nullGpu = true;

  if(TestOptions::nullGpu) {
    auto icd = std::filesystem::absolute(argv[0]).parent_path() / "VkICD_mock_icd.json";
#ifdef _WIN32
    if(_wputenv_s(L"VK_DRIVER_FILES",icd.c_str()) != 0)
      return EXIT_FAILURE;
#else
    if(setenv("VK_DRIVER_FILES",icd.c_str(),1) != 0)
      return EXIT_FAILURE;
#endif
    }

  RenderDoc::start();
  auto ret = RUN_ALL_TESTS();
  RenderDoc::stop();
  return ret;
  }
