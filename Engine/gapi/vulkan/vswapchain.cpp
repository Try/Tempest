#if defined(TEMPEST_BUILD_VULKAN)

#include "vswapchain.h"

#include <Tempest/Application>
#include <Tempest/SystemApi>
#include <Tempest/Platform>

#include "vdevice.h"

#if defined(__ANDROID__)
#include "system/api/androidapi.h"
#elif defined(__UNIX__)
#include "system/api/x11api.h"
#include "system/api/waylandapi.h"
#endif

#if defined(__WINDOWS__)
#  define VK_USE_PLATFORM_WIN32_KHR
#  include <windows.h>
#  include <vulkan/vulkan_win32.h>
#elif defined(__ANDROID__)
#  include <android/native_window.h>
#  include <vulkan/vulkan_android.h>
#elif defined(__UNIX__)
#  if defined(TEMPEST_BUILD_WAYLAND)
#    define VK_USE_PLATFORM_WAYLAND_KHR
#    include <vulkan/vulkan_wayland.h>
#  endif
#  define VK_USE_PLATFORM_XLIB_KHR
#  include <X11/Xlib.h>
#  include <vulkan/vulkan_xlib.h>
#  undef Always
#  undef None
#else
#  error "WSI is not implemented on this platform"
#endif

using namespace Tempest;
using namespace Tempest::Detail;

#if defined(__ANDROID__)
void VSwapchain::WindowRelease::operator()(ANativeWindow* w) const noexcept {
  ANativeWindow_release(w);
  }
#endif

static VkResult VKAPI_CALL vkxRevertFence(VkDevice device, VkFence* pFence) {
  // HACK: revert fence state to signaled
  VkFenceCreateInfo fenceInfo = {};
  fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

  vkDestroyFence(device, *pFence, nullptr);
  *pFence = VK_NULL_HANDLE;
  return vkCreateFence(device,&fenceInfo,nullptr,pFence);
  }

static VkResult vkAcquireNextImageDBG(
    VkDevice                                    device,
    VkSwapchainKHR                              swapchain,
    uint64_t                                    timeout,
    VkSemaphore                                 semaphore,
    VkFence                                     fence,
    uint32_t*                                   pImageIndex) {
#if 1
  return  vkAcquireNextImageKHR(device, swapchain, timeout, semaphore, fence, pImageIndex);
#else
  static std::atomic_uint32_t cnt = {};
  auto id = cnt.fetch_add(1);
  if(id==0)
    return VK_ERROR_OUT_OF_DATE_KHR;

  return  vkAcquireNextImageKHR(device, swapchain, timeout, semaphore, fence, pImageIndex);
#endif
  }


VSwapchain::FenceList::FenceList(VkDevice dev, uint32_t cnt)
  :dev(dev), size(0) {
  data.reset(new VkFence[cnt]);
  for(uint32_t i=0; i<cnt; ++i)
    data[i] = VK_NULL_HANDLE;

  try {
    VkFenceCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for(uint32_t i=0; i<cnt; ++i) {
      vkAssert(vkCreateFence(dev,&info,nullptr,&data[i]));
      ++size;
      }
    }
  catch(...) {
    for(uint32_t i=0; i<cnt; ++i) {
      if(data[i]!=VK_NULL_HANDLE)
        vkDestroyFence(dev,data[i],nullptr);
      }
    throw;
    }
  }

VSwapchain::FenceList::FenceList(VSwapchain::FenceList&& oth)
  :dev(oth.dev), size(oth.size) {
  data     = std::move(oth.data);
  oth.size = 0;
  }

VSwapchain::FenceList& VSwapchain::FenceList::operator =(VSwapchain::FenceList&& oth) {
  std::swap(dev,  oth.dev);
  std::swap(data, oth.data);
  std::swap(size, oth.size);
  return *this;
  }

VSwapchain::FenceList::~FenceList() {
  for(uint32_t i=0; i<size; ++i)
    vkDestroyFence(dev,data[i],nullptr);
  }

void VSwapchain::FenceList::waitAll() {
  if(size>0)
    vkWaitForFences(dev, size, data.get(), VK_TRUE,std::numeric_limits<uint64_t>::max());
  }


VSwapchain::SemaphoreList::SemaphoreList(VkDevice dev, uint32_t cnt)
  :dev(dev), size(0) {
  data.reset(new VkSemaphore[cnt]);
  for(uint32_t i=0; i<cnt; ++i)
    data[i] = VK_NULL_HANDLE;

  try {
    VkSemaphoreCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    info.flags = 0;
    for(uint32_t i=0; i<cnt; ++i) {
      vkAssert(vkCreateSemaphore(dev,&info,nullptr,&data[i]));
      ++size;
      }
    }
  catch(...) {
    for(uint32_t i=0; i<cnt; ++i) {
      if(data[i]!=VK_NULL_HANDLE)
        vkDestroySemaphore(dev,data[i],nullptr);
      }
    throw;
    }
  }

VSwapchain::SemaphoreList::SemaphoreList(VSwapchain::SemaphoreList&& oth)
  :dev(oth.dev), size(oth.size) {
  data     = std::move(oth.data);
  oth.size = 0;
  }

VSwapchain::SemaphoreList& VSwapchain::SemaphoreList::operator =(VSwapchain::SemaphoreList&& oth) {
  std::swap(dev,  oth.dev);
  std::swap(data, oth.data);
  std::swap(size, oth.size);
  return *this;
  }

VSwapchain::SemaphoreList::~SemaphoreList() {
  for(uint32_t i=0; i<size; ++i)
    vkDestroySemaphore(dev,data[i],nullptr);
  }

VSwapchain::ImageList::ImageList(VDevice& device, VkSwapchainKHR swapChain, VkFormat format)
  : device(&device) {
  try {
    uint32_t imgCount=0;
    vkAssert(vkGetSwapchainImagesKHR(device.device.impl, swapChain, &imgCount, nullptr));
    images.resize(imgCount);
    vkAssert(vkGetSwapchainImagesKHR(device.device.impl, swapChain, &imgCount, images.data()));

    views.resize(images.size());

    for(size_t i=0; i<images.size(); i++) {
      VkImageViewCreateInfo createInfo = {};
      createInfo.sType        = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
      createInfo.image        = images[i];
      createInfo.viewType     = VK_IMAGE_VIEW_TYPE_2D;
      createInfo.format       = format;
      createInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
      createInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
      createInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
      createInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
      createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      createInfo.subresourceRange.baseMipLevel   = 0;
      createInfo.subresourceRange.levelCount     = 1;
      createInfo.subresourceRange.baseArrayLayer = 0;
      createInfo.subresourceRange.layerCount     = 1;

      vkAssert(vkCreateImageView(device.device.impl,&createInfo,nullptr,&views[i]));
      }
    }
  catch(...) {
    cleanup();
    throw;
    }
  }

VSwapchain::ImageList::ImageList(ImageList&& oth) {
  *this = std::move(oth);
  }

VSwapchain::ImageList& VSwapchain::ImageList::operator =(ImageList&& oth) {
  std::swap(views,  oth.views);
  std::swap(images, oth.images);
  std::swap(device, oth.device);
  return *this;
  }

VSwapchain::ImageList::~ImageList() {
  if(device==nullptr)
    return;
  auto& map = device->fboMap;
  for(auto imageView : views)
    if(imageView!=VK_NULL_HANDLE)
      map.notifyDestroy(imageView);
  cleanup();
  }

void VSwapchain::ImageList::cleanup() {
  for(auto imageView : views)
    if(imageView!=VK_NULL_HANDLE)
      vkDestroyImageView(device->device.impl,imageView,nullptr);
  }


VSwapchain::VSwapchain(VDevice &device, SystemApi::Window* hwnd)
  :device(device), hwnd(hwnd) {
  try {
    createSwapchain(device);
    }
  catch(...) {
    cleanup();
    throw;
    }
  }

VSwapchain::~VSwapchain() {
  cleanup();
  }

bool VSwapchain::checkPresentationSupport(VkPhysicalDevice device, uint32_t queueFamilyIndex) {
#if defined(__WINDOWS__)
  const bool presentSupport = vkGetPhysicalDeviceWin32PresentationSupportKHR(device, queueFamilyIndex)!=VK_FALSE;
  return presentSupport;
#elif defined(__ANDROID__)
  // All Android graphics queues support presentation.
  (void)device;
  (void)queueFamilyIndex;
  return true;
#elif defined(__UNIX__)
#if defined(TEMPEST_BUILD_WAYLAND)
  if(auto dpy = WaylandApi::display()){
    return vkGetPhysicalDeviceWaylandPresentationSupportKHR(device,queueFamilyIndex,dpy)!=VK_FALSE;
    }
#endif
  if(auto dpy = reinterpret_cast<Display*>(X11Api::display())){
    auto screen   = DefaultScreen(dpy);
    auto visualId = XVisualIDFromVisual(DefaultVisual(dpy,screen));
    return vkGetPhysicalDeviceXlibPresentationSupportKHR(device,queueFamilyIndex,dpy,visualId)!=VK_FALSE;
    }
  return false;
#else
# warning "wsi for vulkan not implemented on this platform"
  return false;
#endif
  }

VkResult VSwapchain::createSurface(VkInstance instance, void* hwnd, VkSurfaceKHR* pSurface) {
#ifdef __WINDOWS__
  VkWin32SurfaceCreateInfoKHR createInfo={};
  createInfo.sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
  createInfo.hinstance = GetModuleHandleA(nullptr);
  createInfo.hwnd      = HWND(hwnd);
  return vkCreateWin32SurfaceKHR(instance,&createInfo,nullptr,pSurface);
#elif defined(__ANDROID__)
  VkAndroidSurfaceCreateInfoKHR createInfo = {};
  createInfo.sType  = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
  createInfo.window = AndroidApi::nativeWindow(reinterpret_cast<SystemApi::Window*>(hwnd));
  return vkCreateAndroidSurfaceKHR(instance,&createInfo,nullptr,pSurface);
#elif defined(__UNIX__)
#if defined(TEMPEST_BUILD_WAYLAND)
  if(auto dpy = WaylandApi::display()) {
    VkWaylandSurfaceCreateInfoKHR createInfo = {};
    createInfo.sType   = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
    createInfo.display = dpy;
    createInfo.surface = reinterpret_cast<wl_surface*>(hwnd);
    return vkCreateWaylandSurfaceKHR(instance, &createInfo, nullptr, pSurface);
    }
#endif
  if(auto dpy = reinterpret_cast<Display*>(X11Api::display())) {
    VkXlibSurfaceCreateInfoKHR createInfo = {};
    createInfo.sType  = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    createInfo.dpy    = dpy;
    createInfo.window = ::Window(hwnd);
    return vkCreateXlibSurfaceKHR(instance, &createInfo, nullptr, pSurface);
    }
  return VK_ERROR_UNKNOWN;
#else
# warning "wsi for vulkan not implemented on this platform"
  return VK_ERROR_UNKNOWN;
#endif
  }

void VSwapchain::cleanupSwapchain() noexcept {
  // aquire is not a 'true' queue operation - have to wait explicitly on it
  aquireFence.waitAll();
  // wait for vkQueuePresent to finish, so we can delete semaphores
  // NOTE: maybe update to VK_KHR_present_wait ?
  device.presentQueue->waitIdle();
  aquireFence  = FenceList();
  presentFence = FenceList();
  aquireSem    = SemaphoreList();
  presentSem   = SemaphoreList();
  imageList    = ImageList();

  if(swapChain!=VK_NULL_HANDLE)
    vkDestroySwapchainKHR(device.device.impl,swapChain,nullptr);

  swapChain            = VK_NULL_HANDLE;
  swapChainImageFormat = VK_FORMAT_UNDEFINED;
  swapChainExtent      = {};
  imgIndex             = 0;
  frameId              = 0;
  }

void VSwapchain::cleanupSurface() noexcept {
  if(surface!=VK_NULL_HANDLE)
    vkDestroySurfaceKHR(device.instance,surface,nullptr);
  surface = VK_NULL_HANDLE;
#if defined(__ANDROID__)
  window.reset();
#endif
  }

void VSwapchain::reset() {
  cleanupSwapchain();
  createSwapchain(device);
  }

void VSwapchain::cleanup() noexcept {
  cleanupSwapchain();
  cleanupSurface();
  }

VkSurfaceKHR VSwapchain::createSurface(VkInstance instance, void* hwnd) {
  if(hwnd==nullptr)
    return VK_NULL_HANDLE;
#if defined(__ANDROID__)
  // NativeActivity gives a new window after the activity was hidden
  if(window.get()!=AndroidApi::nativeWindow(this->hwnd))
    cleanupSurface();
#endif
  if(surface!=VK_NULL_HANDLE)
    return surface;
  VkSurfaceKHR ret = VK_NULL_HANDLE;
  if(createSurface(instance, hwnd, &ret)!=VK_SUCCESS)
    throw std::system_error(Tempest::GraphicsErrc::NoDevice);
#if defined(__ANDROID__)
  // The reference keeps the old window alive, so its replacement can't get the same address
  ANativeWindow* current = AndroidApi::nativeWindow(this->hwnd);
  ANativeWindow_acquire(current);
  window.reset(current);
#endif
  return ret;
  }

void VSwapchain::createSwapchain(VDevice& device) {
  for(uint32_t attempt=0; ; ++attempt) {
    if(attempt>1) {
      // Window keep changing due to external factor (user resize, KDE animations, etc) - slow down now
      std::this_thread::yield();
      }
    Rect rect = SystemApi::windowClientRect(hwnd);
    if(rect.isEmpty())
      return;

    try {
      surface = createSurface(device.instance, hwnd);
      auto     support  = device.querySwapChainSupport(surface);
      VkResult code     = createSwapchain(device,support,rect);
      if(isSwapchainLost(code)) {
        cleanupSwapchain();
        continue;
        }
      vkAssert(code);
      break;
      }
    catch(...) {
      cleanupSwapchain();
      throw;
      }
    }
  }

VkResult VSwapchain::createSwapchain(VDevice& device, const SwapChainSupport& swapChainSupport, const Rect& rect) {
  VkBool32 support=false;
  auto code = vkGetPhysicalDeviceSurfaceSupportKHR(device.physicalDevice,device.presentQueue->family,surface,&support);
  vkAssert(code);
  if(!support)
    throw std::system_error(Tempest::GraphicsErrc::NoDevice);

  VkSurfaceFormatKHR surfaceFormat = findSwapSurfaceFormat(swapChainSupport.formats);
  VkPresentModeKHR   presentMode   = findSwapPresentMode  (swapChainSupport.presentModes);
  VkExtent2D         extent        = findSwapExtent       (swapChainSupport.capabilities,uint32_t(rect.w),uint32_t(rect.h));
  auto               alphaMode     = findAlphaMode        (swapChainSupport.capabilities.supportedCompositeAlpha);
  uint32_t           imgCount      = findImageCount       (swapChainSupport);

  VkSwapchainCreateInfoKHR createInfo = {};
  createInfo.sType            = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  createInfo.surface          = surface;
  createInfo.minImageCount    = imgCount;
  createInfo.imageFormat      = surfaceFormat.format;
  createInfo.imageColorSpace  = surfaceFormat.colorSpace;
  createInfo.imageExtent      = extent;
  createInfo.imageArrayLayers = 1;
  createInfo.imageUsage       = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  createInfo.imageUsage      &= swapChainSupport.capabilities.supportedUsageFlags;

  const uint32_t qidx[] = {device.graphicsQueue->family, device.presentQueue->family};

  if(device.graphicsQueue!=device.presentQueue) {
    createInfo.imageSharingMode      = VK_SHARING_MODE_CONCURRENT;
    createInfo.queueFamilyIndexCount = 2;
    createInfo.pQueueFamilyIndices   = qidx;
    } else {
    createInfo.imageSharingMode      = VK_SHARING_MODE_EXCLUSIVE;
    }

  createInfo.preTransform   = swapChainSupport.capabilities.currentTransform;
  if(swapChainSupport.capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
    createInfo.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  createInfo.compositeAlpha = alphaMode;
  createInfo.presentMode    = presentMode;
  createInfo.clipped        = VK_FALSE;

  code = vkCreateSwapchainKHR(device.device.impl, &createInfo, nullptr, &swapChain);
  if(code!=VK_SUCCESS)
    return code;

  swapChainImageFormat = surfaceFormat.format;
  swapChainExtent      = extent;
  swapChaincurrentCaps = swapChainSupport.capabilities;

  imageList = ImageList(device, swapChain, swapChainImageFormat);

  aquireFence  = FenceList(device.device.impl,     imageList.size());
  presentFence = FenceList(device.device.impl,     imageList.size());
  presentSem   = SemaphoreList(device.device.impl, imageList.size());
  aquireSem    = SemaphoreList(device.device.impl, imageList.size());

  currentSyncState = SyncState::S_Idle;

  return VK_SUCCESS;
  }

VkSurfaceFormatKHR VSwapchain::findSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& availableFormats) const {
  if(availableFormats.size()==1 && availableFormats[0].format==VK_FORMAT_UNDEFINED)
    return {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};

  for(const auto& availableFormat : availableFormats) {
    if(availableFormat.format==VK_FORMAT_B8G8R8A8_UNORM &&
       availableFormat.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      return availableFormat;
    }

  return availableFormats[0];
  }

VkPresentModeKHR VSwapchain::findSwapPresentMode(const std::vector<VkPresentModeKHR> &availablePresentModes) const {
  /** intel says mailbox is better option for games
    * https://software.intel.com/content/www/us/en/develop/articles/api-without-secrets-introduction-to-vulkan-part-2.html
    **/
  std::initializer_list<VkPresentModeKHR> modes={
    VK_PRESENT_MODE_FIFO_KHR,         // vsync; optimal
    VK_PRESENT_MODE_MAILBOX_KHR,      // vsync; wait until vsync
    VK_PRESENT_MODE_FIFO_RELAXED_KHR, // vsync; optimal, but tearing
    VK_PRESENT_MODE_IMMEDIATE_KHR,    // no vsync
    };

  for(auto mode:modes){
    for(const auto available:availablePresentModes)
      if(available==mode)
        return mode;
    }

  // no good modes
  return VK_PRESENT_MODE_FIFO_KHR;
  }

VkCompositeAlphaFlagBitsKHR VSwapchain::findAlphaMode(VkCompositeAlphaFlagsKHR supported) const {
  std::initializer_list<VkCompositeAlphaFlagBitsKHR> modes={
    VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
    VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
    VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
    VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
    };

  for(auto alpha : modes) {
    if((supported & alpha)!=0)
      return alpha;
    }
  throw std::system_error(Tempest::GraphicsErrc::NoDevice);
  }

VkExtent2D VSwapchain::findSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t w, uint32_t h) const {
  if(capabilities.currentExtent.width!=std::numeric_limits<uint32_t>::max()) {
    return capabilities.currentExtent;
    }

  VkExtent2D actualExtent = {uint32_t(w), uint32_t(h) };

  actualExtent.width  = std::clamp(actualExtent.width,  capabilities.minImageExtent.width,  capabilities.maxImageExtent.width );
  actualExtent.height = std::clamp(actualExtent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);

  return actualExtent;
  }

uint32_t VSwapchain::findImageCount(const SwapChainSupport& support) const {
  const uint32_t maxImages = support.capabilities.maxImageCount==0 ? uint32_t(-1) : support.capabilities.maxImageCount;
  const uint32_t minImages = support.capabilities.minImageCount;

  /* NOTE: https://github.com/KhronosGroup/Vulkan-Docs/issues/1158#issuecomment-573874821
   * It's not clear how many images make a good fit
   */
  uint32_t imageCount = minImages + 1;

  imageCount = std::clamp(imageCount, minImages, maxImages);
  return imageCount;
  }

bool VSwapchain::isSwapchainLost(VkResult code) const {
  if(code==VK_SUBOPTIMAL_KHR) {
    // WA for issues on some linux distros (https://github.com/Try/OpenGothic/issues/977)
    // probably would have to exclude currentTransform soon due to android
    VkSurfaceCapabilitiesKHR capabilities = {};
    if(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physicalDevice, surface, &capabilities)!=VK_SUCCESS)
      return true;

    capabilities.currentExtent = findSwapExtent(capabilities, swapChainExtent.width, swapChainExtent.height);

    if(capabilities.currentExtent.width     != swapChainExtent.width ||
       capabilities.currentExtent.height    != swapChainExtent.height ||
       capabilities.supportedTransforms     != swapChaincurrentCaps.supportedTransforms ||
       capabilities.currentTransform        != swapChaincurrentCaps.currentTransform ||
       capabilities.supportedCompositeAlpha != swapChaincurrentCaps.supportedCompositeAlpha) {
      return true;
      }
    return false;
    }
  return code==VK_ERROR_OUT_OF_DATE_KHR;
  }

AbstractGraphicsApi::Texture* VSwapchain::currentBackBuffer(uint64_t timeoutMs) {
  if(currentSyncState == SyncState::S_Idle) {
#if defined(__ANDROID__)
    // Drivers may keep presenting to a window Android has already replaced
    if(window.get()!=AndroidApi::nativeWindow(hwnd))
      throw SwapchainSuboptimal();
#endif
    const uint64_t maxMs   = std::numeric_limits<uint64_t>::max() / 1000000;
    const uint64_t timeout = timeoutMs < maxMs ? timeoutMs * 1000000 : std::numeric_limits<uint64_t>::max();
    const VkResult code    = implAcquireNextImage(timeout);
    if(code == VK_TIMEOUT || code == VK_NOT_READY)
      return nullptr;
    if(code==VK_ERROR_DEVICE_LOST || code==VK_ERROR_SURFACE_LOST_KHR)
      vkAssert(code);
    if(isSwapchainLost(code))
      throw SwapchainSuboptimal();
    currentSyncState = SyncState::S_Aquired;
    }

  currentAtt.impl      = imageList.images[imgIndex];
  currentAtt.imgView   = imageList.views [imgIndex];
  currentAtt.format    = format();
  currentAtt.nonUniqId = NonUniqResId(0x1);
  currentAtt.owner     = this;
  return &currentAtt;
  }

VkSemaphore VSwapchain::aquireSemaphore() {
  //NOTE: commandbuffer submisson from different threads may cause race here in theory
  std::lock_guard<SpinLock> guard(sync);
  if(currentSyncState == SyncState::S_Aquired) {
    currentSyncState = SyncState::S_Draw;
    return aquireSem[frameId];
    }
  return VK_NULL_HANDLE;
  }

VkResult VSwapchain::implAcquireNextImage(uint64_t timeout) {
  auto dev = device.device.impl;

  const uint64_t start = Application::tickCount();
  const VkFence  fences[2] = {aquireFence[frameId], presentFence[frameId]};
  // We need to wait for any command-buffer that may reference aquireSem[] in the past
  if(vkWaitForFences(dev, 2, fences, VK_TRUE, timeout) == VK_TIMEOUT)
    return VK_TIMEOUT;
  vkResetFences(dev, 1, &aquireFence[frameId]);

  if(timeout != std::numeric_limits<uint64_t>::max()) {
    const uint64_t spent = (Application::tickCount() - start) * 1000000;
    timeout              = spent < timeout ? timeout - spent : 0;
    }

  uint32_t id   = uint32_t(-1);
  VkResult code = vkAcquireNextImageDBG(device.device.impl,
                                        swapChain,
                                        timeout,
                                        aquireSem[frameId],
                                        aquireFence[frameId],
                                        &id);
  if(code!=VK_SUCCESS && code!=VK_SUBOPTIMAL_KHR) {
    // Failed acquisition leaves the fence unsignaled, including on fatal errors.
    auto rc = vkxRevertFence(device.device.impl, &aquireFence[frameId]);
    if(rc!=VK_SUCCESS)
      std::terminate(); // unrecoverable
    return code;
    }
  // presentFence is reset only once an image is acquired: a failed acquire leaves it signaled for the next one
  vkResetFences(dev, 1, &presentFence[frameId]);

  imgIndex = id;
  return code;
  }

void VSwapchain::present() {
  assert(currentSyncState==Detail::VSwapchain::S_Draw || currentSyncState==S_Aquired);

  auto& pf = presentFence[frameId];
  auto  ps = presentSem  [imgIndex];
  if(currentSyncState==S_Aquired) {
    // empty frame with no command buffer. TODO: test
    ps = aquireSem[frameId];
    }

  if(false && device.vkQueueSubmit2!=nullptr) {
    VkSemaphoreSubmitInfoKHR signal = {};
    signal.sType     = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO_KHR;
    signal.semaphore = ps;
    signal.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT_KHR;

    VkSubmitInfo2KHR submitInfo = {};
    submitInfo.sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR;
    submitInfo.signalSemaphoreInfoCount = (currentSyncState==S_Draw) ? 1 : 0;
    submitInfo.pSignalSemaphoreInfos    = &signal;

    device.graphicsQueue->submit(1, &submitInfo, pf, device.vkQueueSubmit2);
    } else {
    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.signalSemaphoreCount = (currentSyncState==S_Draw) ? 1 : 0;
    submitInfo.pSignalSemaphores    = &ps;
    device.graphicsQueue->submit(1, &submitInfo, pf);
    }

  VkPresentInfoKHR presentInfo = {};
  presentInfo.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores    = &ps;
  presentInfo.swapchainCount     = 1;
  presentInfo.pSwapchains        = &swapChain;
  presentInfo.pImageIndices      = &imgIndex;

  frameId          = (frameId + 1)%imageList.size();
  currentSyncState = S_Idle;

  auto tx = Application::tickCount();
  VkResult code = device.presentQueue->present(presentInfo);
  if(isSwapchainLost(code))
    throw SwapchainSuboptimal();
  tx = Application::tickCount()-tx;
  if(tx > 2) {
    // std::chrono::system_clock::time_point p = std::chrono::system_clock::now();
    // time_t t = std::chrono::system_clock::to_time_t(p);
    // char str[26] = {};
    // strftime(str, sizeof(str), "%H:%M.%S", localtime(&t));
    // Log::i(str," : vkQueuePresentKHR[",imgIndex,"] = ", tx);
    }
  //Log::i("vkQueuePresentKHR[",imgIndex,"] = ", tx);
  Detail::vkAssert(code);
  }

#endif
