#if defined(TEMPEST_BUILD_VULKAN)

#include "vtexture.h"

#include <Tempest/Pixmap>
#include "vdevice.h"

using namespace Tempest;
using namespace Tempest::Detail;

VTexture::VTexture(VTexture&& other) {
  std::swap(impl,           other.impl);
  std::swap(imgView,        other.imgView);
  std::swap(format,         other.format);
  std::swap(nonUniqId,      other.nonUniqId);
  std::swap(mipCnt,         other.mipCnt);
  std::swap(alloc,          other.alloc);
  std::swap(page,           other.page);
  std::swap(isStorageImage, other.isStorageImage);
  std::swap(is3D,           other.is3D);
  std::swap(isFilterable,   other.isFilterable);
  std::swap(extViews,       other.extViews);
  std::swap(extDescr,       other.extDescr);
  }

VTexture::~VTexture() {
  if(alloc!=nullptr) {
    alloc->device()->descPool.notifyDestroy(this);
    alloc->free(*this);
    }
  }

VkImageView VTexture::view(const ComponentMapping& m, uint32_t mipLevel, bool is3D, bool isUAV) {
  if(isUAV && mipLevel==uint32_t(-1))
    mipLevel = 0;

  if(m.r==ComponentSwizzle::Identity &&
     m.g==ComponentSwizzle::Identity &&
     m.b==ComponentSwizzle::Identity &&
     m.a==ComponentSwizzle::Identity &&
     (mipLevel==uint32_t(-1) || mipCnt==1) &&
     this->is3D==is3D) {
    return imgView;
    }

  std::lock_guard<Detail::SpinLock> guard(syncViews);
  VkDevice dev = alloc->device()->device.impl;

  for(auto& i:extViews) {
    if(i.m==m && i.mip==mipLevel && i.is3D==is3D) {
      return i.v;
      }
    }
  View v;
  createView(v.v, dev, format, &m, mipLevel, is3D);
  v.m    = m;
  v.mip  = mipLevel;
  v.is3D = is3D;
  try {
    extViews.push_back(v);
    }
  catch (...) {
    vkDestroyImageView(dev,v.v,nullptr);
    throw;
    }
  return v.v;
  }

void VTexture::descriptor(void* dest, const ComponentMapping& m, uint32_t mipLevel, bool is3D, bool isUAV) {
  VDevice& dev = *alloc->device();
  auto vkWriteResourceDescriptorsEXT = dev.vkWriteResourceDescriptorsEXT;

  if(isUAV && mipLevel==uint32_t(-1))
    mipLevel = 0;

  std::lock_guard<Detail::SpinLock> guard(syncViews);
  for(size_t i=0; i<extViews.size(); ++i) {
    auto& v = extViews[i];
    if(v.m==m && v.mip==mipLevel && v.is3D==is3D && v.v==VK_NULL_HANDLE) {
      auto ptr = extDescr.data() + i*dev.props.resourceDescriptorSize;
      std::memcpy(dest, ptr, dev.props.resourceDescriptorSize);
      return;
      }
    }

  const size_t prevSzDescr = extDescr.size();

  View v;
  v.m     = m;
  v.mip   = mipLevel;
  v.is3D  = is3D;
  v.v     = VK_NULL_HANDLE;
  extDescr.resize(extDescr.size() + dev.props.resourceDescriptorSize);

  VkImageViewCreateInfo view = createInfo(&m, mipLevel, is3D);

  VkImageDescriptorInfoEXT info = {VK_STRUCTURE_TYPE_IMAGE_DESCRIPTOR_INFO_EXT};
  info.pView  = &view;
  info.layout = defaultLayout();

  VkResourceDescriptorInfoEXT res = {VK_STRUCTURE_TYPE_RESOURCE_DESCRIPTOR_INFO_EXT};
  res.type        = isUAV ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  res.data.pImage = &info;

  VkHostAddressRangeEXT host = {extDescr.data() + prevSzDescr, dev.props.resourceDescriptorSize};
  vkAssert(vkWriteResourceDescriptorsEXT(dev.device.impl, 1, &res, &host));
  try {
    extViews.push_back(v);
    }
  catch (...) {
    //leave decriptor memory as-is - not a problem
    throw;
    }
  auto ptr = extDescr.data() + prevSzDescr;
  std::memcpy(dest, ptr, dev.props.resourceDescriptorSize);
  }

VkImageView VTexture::fboView(uint32_t mip) {
  return view(ComponentMapping(),mip,false,false);
  }

void VTexture::createViews(VkDevice device) {
  createView(imgView, device, format, nullptr, uint32_t(-1), is3D);
  }

void VTexture::destroyViews(VkDevice device) {
  vkDestroyImageView(device,imgView,nullptr);
  for(auto& i:extViews)
    vkDestroyImageView(device,i.v,nullptr);
  }

void VTexture::createView(VkImageView& ret, VkDevice device, VkFormat format,
                          const ComponentMapping* cmap, uint32_t mipLevel, bool is3D) {
  VkImageViewCreateInfo viewInfo = createInfo(cmap, mipLevel, is3D);
  vkAssert(vkCreateImageView(device, &viewInfo, nullptr, &ret));
  }

VkImageViewCreateInfo VTexture::createInfo(const ComponentMapping* cmap, uint32_t mipLevel, bool is3D) const {
  VkImageViewCreateInfo viewInfo = {};
  viewInfo.sType    = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  viewInfo.image    = impl;
  viewInfo.viewType = is3D ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format   = format;

  if(cmap!=nullptr) {
    static const VkComponentSwizzle sw[] = {
      VK_COMPONENT_SWIZZLE_IDENTITY,
      VK_COMPONENT_SWIZZLE_R,
      VK_COMPONENT_SWIZZLE_G,
      VK_COMPONENT_SWIZZLE_B,
      VK_COMPONENT_SWIZZLE_A,
      VK_COMPONENT_SWIZZLE_ONE,
      };
    viewInfo.components.r = sw[uint8_t(cmap->r)];
    viewInfo.components.g = sw[uint8_t(cmap->g)];
    viewInfo.components.b = sw[uint8_t(cmap->b)];
    viewInfo.components.a = sw[uint8_t(cmap->a)];
    }

  if(VK_FORMAT_D16_UNORM<=format && format<=VK_FORMAT_D32_SFLOAT_S8_UINT)
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT; else
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  viewInfo.subresourceRange.baseMipLevel   = (mipLevel==uint32_t(-1) ? 0      : mipLevel);
  viewInfo.subresourceRange.levelCount     = (mipLevel==uint32_t(-1) ? mipCnt :        1);
  viewInfo.subresourceRange.baseArrayLayer = 0;
  viewInfo.subresourceRange.layerCount     = 1;
  return viewInfo;
  }

VkImageLayout VTexture::defaultLayout() const {
  if(nativeIsDepthFormat(format))
    return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
  if(isStorageImage)
    return VK_IMAGE_LAYOUT_GENERAL;
  return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  }

VTextureWithFbo::VTextureWithFbo(VTexture&& base)
  :VTexture(std::move(base)) {
  }

VTextureWithFbo::~VTextureWithFbo() {
  auto dev = alloc->device();
  if(!dev->props.hasDynRendering)
    dev->fboMap.notifyDestroy(imgView);
  }

VTextureSwapchain::VTextureSwapchain() {
  }

VTextureSwapchain::~VTextureSwapchain() {
  }

#endif

