# Vulkan mock profiles

Run these commands from the testsuite directory with the Vulkan SDK validation and Profiles layers installed.

```powershell
./TempestTests.exe --null-gpu --profile=descriptor_heap '--gtest_filter=VulkanApi.*'
```

- `descriptor_heap` overrides the mock device's heap properties. The 1000-byte sampler reservation and 65568-byte resource reservation each end halfway through a slot.

The build copies the JSON files into the profiles directory beside the executable.
The mock driver provides physical memory types and heaps. Tests validate Vulkan calls and skip GPU result comparisons.
