# Vulkan mock profiles

Run these commands from the testsuite directory with the Vulkan SDK validation and Profiles layers installed.

```powershell
./TempestTests.exe --null-gpu --profile=descriptor_heap '--gtest_filter=VulkanApi.*'
./TempestTests.exe --null-gpu --profile=vulkan_1_0_minimal '--gtest_filter=VulkanApi.*'
./TempestTests.exe --null-gpu --profile=no_null_descriptor --gtest_filter=VulkanApi.SsboEmpty
```

- `descriptor_heap` overrides the mock device's heap properties. The 1000-byte sampler reservation and 65568-byte resource reservation each end halfway through a slot.
- `vulkan_1_0_minimal` reports Vulkan 1.0 with `robustBufferAccess` deliberately disabled to expose assumptions about buffer access. Tempest requires `VK_KHR_swapchain` during device selection, so it remains the only device extension.
- `no_null_descriptor` exercises the dummy SSBO fallback with `VK_EXT_robustness2` present, `robustImageAccess2` enabled and `nullDescriptor` disabled. CI runs only `SsboEmpty` for this profile.

The build copies the JSON files into the profiles directory beside the executable.
The runner selects `VP_TEMPEST_<name>` from `<name>.json`. For `vulkan_1_0_minimal` and
`no_null_descriptor`, it also restricts device extensions and disables unspecified features.
The mock driver provides physical memory types and heaps. Tests validate Vulkan calls and skip GPU result comparisons.
