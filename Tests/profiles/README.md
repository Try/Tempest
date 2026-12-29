# Descriptor heap profile

With the Vulkan SDK Profiles layer installed, run this from the testsuite directory.

```powershell
./TempestTests.exe --null-gpu --profile=descriptor_heap --gtest_filter=VulkanApi.Vbo
```

The build copies each JSON profile alongside the tests in the profiles directory.
`--profile=<name>` selects `VP_TEMPEST_<name>` from `<name>.json` and disables
portability emulation for this process. Omit `--null-gpu` to keep the normal driver.

The SDK 1.4.357.0 layer warns about capabilities missing from the underlying
mock driver but reports the configured features and descriptor heap sizes.
The mock driver still supplies physical memory types and heaps.
VulkanApi.Vbo checks device startup. It does not exercise descriptor heap commands.
