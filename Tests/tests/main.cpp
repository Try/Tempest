#include <gtest/gtest.h>
#include <Tempest/Log>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

#include "utils/renderdoc.h"
#include "utils/testoptions.h"

class VulkanValidation final : public testing::EmptyTestEventListener {
  public:
    void OnTestStart(const testing::TestInfo& test) override {
      if(std::string_view(test.test_case_name())!="VulkanApi")
        return;

      Tempest::Log::setOutputCallback([this](Tempest::Log::Mode, const char* text) {
        const std::string_view msg = text;
        if(msg.starts_with("VulkanApi: ") || msg.starts_with("Skipping graphics testcase: "))
          if(failure[0]=='\0')
            std::snprintf(failure,sizeof(failure),"%s",text);
        });
      }

    void OnTestEnd(const testing::TestInfo& test) override {
      if(std::string_view(test.test_case_name())!="VulkanApi")
        return;

      // Report outside the driver callback, after device teardown.
      Tempest::Log::setOutputCallback(nullptr);
      if(failure[0]!='\0') {
        ADD_FAILURE() << failure;
        failure[0] = '\0';
        }
      }

  private:
    char failure[256] = {};
  };

static bool setEnv(const char* name, const std::filesystem::path& value) {
#ifdef _WIN32
  const auto key = std::filesystem::path(name);
  const auto ret = _wputenv_s(key.c_str(),value.c_str());
#else
  const auto ret = setenv(name,value.c_str(),1);
#endif
  if(ret!=0)
    std::fprintf(stderr,"Failed to set %s\n",name);
  return ret==0;
  }

int main(int argc, char *argv[]) {
  RenderDoc rdoc;
  ::testing::InitGoogleTest(&argc, argv);

  constexpr std::string_view prefix = "--profile=";
  std::string profile;
  for(int i=1; i<argc; ++i) {
    const std::string_view arg = argv[i];
    if(arg=="--null-gpu")
      TestOptions::nullGpu = true;
    if(arg=="--profile" || arg.starts_with(prefix)) {
      if(arg.size()<=prefix.size()) {
        std::fprintf(stderr,"Expected --profile=<name>\n");
        return EXIT_FAILURE;
        }
      profile = arg.substr(prefix.size());
      }
    }

  const auto dir = std::filesystem::absolute(argv[0]).parent_path();
  if(TestOptions::nullGpu && !setEnv("VK_DRIVER_FILES",dir / "VkICD_mock_icd.json"))
    return EXIT_FAILURE;

  if(!profile.empty()) {
    const auto profiles = dir / "profiles";
    if(profile.find_first_of("/\\:")!=std::string::npos ||
       !std::filesystem::is_regular_file(profiles / (profile+".json"))) {
      std::fprintf(stderr, "Unknown Vulkan profile: %s\n",profile.c_str());
      return EXIT_FAILURE;
      }
#ifdef _WIN32
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    if(profile=="vulkan_1_0_minimal" || profile=="no_null_descriptor") {
      // Use only the device extensions and features specified by these profiles.
      if(!setEnv("VK_KHRONOS_PROFILES_SIMULATE_CAPABILITIES",
                 "SIMULATE_API_VERSION_BIT,SIMULATE_FEATURES_BIT,SIMULATE_PROPERTIES_BIT,SIMULATE_EXTENSIONS_BIT") ||
         !setEnv("VK_KHRONOS_PROFILES_DEFAULT_FEATURE_VALUES","DEFAULT_FEATURE_VALUES_FALSE"))
        return EXIT_FAILURE;
      }

    // Validation must query the limits reported by the profile.
    std::string layers = "VK_LAYER_KHRONOS_validation";
    layers += separator;
    layers += "VK_LAYER_KHRONOS_profiles";
    if(auto prev = std::getenv("VK_INSTANCE_LAYERS"); prev!=nullptr && prev[0]!='\0') {
      layers += separator;
      layers += prev;
      }
    if(!setEnv("VK_INSTANCE_LAYERS",layers) ||
       !setEnv("VK_KHRONOS_PROFILES_PROFILE_DIRS",profiles) ||
       !setEnv("VK_KHRONOS_PROFILES_PROFILE_NAME","VP_TEMPEST_"+profile) ||
       !setEnv("VK_KHRONOS_PROFILES_EMULATE_PORTABILITY","false") ||
       !setEnv("VK_KHRONOS_PROFILES_DEBUG_REPORTS","DEBUG_REPORT_ERROR_BIT")) {
      return EXIT_FAILURE;
      }
    }

  if(TestOptions::nullGpu)
    testing::UnitTest::GetInstance()->listeners().Append(new VulkanValidation());

  RenderDoc::start();
  auto ret = RUN_ALL_TESTS();
  RenderDoc::stop();
  return ret;
  }
