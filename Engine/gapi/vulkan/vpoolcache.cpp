#if defined(TEMPEST_BUILD_VULKAN)

#include "vpoolcache.h"
#include "vdevice.h"
#include "vdescriptorarray.h"

#include <algorithm>
#include <bit>

using namespace Tempest;
using namespace Tempest::Detail;

static void addPoolSize(VkDescriptorPoolSize *p, size_t &sz, uint32_t cnt, VkDescriptorType elt) {
  for(size_t i=0; i<sz; ++i){
    if(p[i].type==elt) {
      p[i].descriptorCount += cnt;
      return;
      }
    }
  p[sz].type            = elt;
  p[sz].descriptorCount = cnt;
  sz++;
  }

static bool matchesActive(const Bindings& a, const Bindings& b, uint32_t active) {
  if(((a.array ^ b.array) & active)!=0)
    return false;
  for(uint32_t mask = active; mask!=0;) {
    const int i = std::countr_zero(mask);
    mask ^= (1u << i);
    if(a.data[i]!=b.data[i] || a.smp[i]!=b.smp[i] || a.map[i]!=b.map[i] || a.offset[i]!=b.offset[i])
      return false;
    }
  return true;
  }


VPoolCache::Shared::Shared(VPoolCache& owner, const LayoutDesc& lx, VkDescriptorSetLayout dLay) : owner(owner) {
  try {
    pool = owner.allocPool(lx);
    set  = owner.allocDescSet(pool, dLay);
    }
  catch(...) {
    if(pool!=VK_NULL_HANDLE)
      vkDestroyDescriptorPool(owner.dev.device.impl, pool, nullptr);
    throw;
    }
  }

VPoolCache::Shared::~Shared() {
  vkDestroyDescriptorPool(owner.dev.device.impl, pool, nullptr);
  }

VPoolCache::VPoolCache(VDevice& dev)
  : dev(dev) {
  cache.reserve(MaxCache);
  }

VPoolCache::~VPoolCache() {
  for(auto& i:cache)
    vkDestroyDescriptorPool(dev.device.impl, i, nullptr);
  }

void VPoolCache::setupLimits() {
  if(dev.hasDeviceFeatures2) {
    VkPhysicalDeviceAccelerationStructurePropertiesKHR rtas = {};
    rtas.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;

    VkPhysicalDeviceProperties2 properties = {};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR;
    properties.pNext = &rtas;

    auto vkGetPhysicalDeviceProperties2 = PFN_vkGetPhysicalDeviceProperties2(vkGetInstanceProcAddr(dev.instance,"vkGetPhysicalDeviceProperties2KHR"));
    vkGetPhysicalDeviceProperties2(dev.physicalDevice, &properties);

    limits   = properties.properties.limits;
    rtLimits = rtas;
    } else {
    VkPhysicalDeviceProperties prop = {};
    vkGetPhysicalDeviceProperties(dev.physicalDevice, &prop);
    limits = prop.limits;
    }
  }

void VPoolCache::notifyDestroy(const AbstractGraphicsApi::NoCopy* res) {
  std::lock_guard<std::mutex> guard(sync);

  for(size_t i=0; i<descriptors.size();) {
    auto& d = descriptors[i];
    if(!d.bindings.contains(res)) {
      ++i;
      continue;
      }
    d = std::move(descriptors.back());
    descriptors.pop_back();
    }
  }

bool VPoolCache::PoolCapacity::consume(const LayoutDesc& layout) {
  if(sets==0)
    return false;

  const auto end = descriptors + count;
  for(size_t i=0; i<MaxBindings; ++i) {
    if((layout.active & (1u << i))==0 || layout.bindings[i]==ShaderReflection::Count)
      continue;

    const auto type = nativeFormat(layout.bindings[i]);
    const auto need = std::max<uint32_t>(1, layout.count[i]);
    auto*      slot = std::find_if(descriptors, end, [type](const VkDescriptorPoolSize& size) {
      return size.type==type;
      });
    if(slot==end || slot->descriptorCount<need)
      return false;
    slot->descriptorCount -= need;
    }
  --sets;
  return true;
  }

VkDescriptorPool VPoolCache::allocPool(PoolCapacity& capacity) {
  capacity = {};

  const uint32_t maxResources = 8096;
  const uint32_t maxSamplers  = 1024;

  for(size_t i=0; i<ShaderReflection::Class::Count; ++i) {
    if(i==ShaderReflection::Push)
      continue;
    if(i==ShaderReflection::Tlas && !dev.props.raytracing.rayQuery)
      continue;
    VkDescriptorPoolSize sz = {};

    switch(ShaderReflection::Class(i)) {
      case ShaderReflection::Ubo: {
        sz.type            = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        sz.descriptorCount = std::min(limits.maxDescriptorSetUniformBuffers, maxResources);
        break;
        }
      case ShaderReflection::Texture: {
        sz.type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        sz.descriptorCount = std::min(limits.maxDescriptorSetSampledImages, maxResources);
        sz.descriptorCount = std::min(limits.maxDescriptorSetSamplers, sz.descriptorCount);
        sz.descriptorCount = std::min(maxSamplers, sz.descriptorCount);
        break;
        }
      case ShaderReflection::Image: {
        sz.type            = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        sz.descriptorCount = std::min(limits.maxDescriptorSetSampledImages, maxResources);
        break;
        }
      case ShaderReflection::Sampler: {
        sz.type            = VK_DESCRIPTOR_TYPE_SAMPLER;
        sz.descriptorCount = std::min(limits.maxDescriptorSetSamplers, maxSamplers);
        break;
        }
      case ShaderReflection::SsboR:
      case ShaderReflection::SsboRW: {
        sz.type            = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        sz.descriptorCount = std::min(limits.maxDescriptorSetStorageBuffers, maxResources);
        break;
        }
      case ShaderReflection::ImgR:
      case ShaderReflection::ImgRW: {
        sz.type            = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        sz.descriptorCount = std::min(limits.maxDescriptorSetStorageImages, maxResources);
        break;
        }
      case ShaderReflection::Tlas: {
        if(dev.props.raytracing.rayQuery) {
          sz.type            = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
          sz.descriptorCount = std::min(rtLimits.maxDescriptorSetAccelerationStructures, maxSamplers); // note: can be less than 32
          }
        break;
        }
      case ShaderReflection::Push:    break;
      case ShaderReflection::Count:   break;
      }

    addPoolSize(capacity.descriptors, capacity.count, sz.descriptorCount, sz.type);
    }
  capacity.sets = std::max(maxResources, maxSamplers);

  {
    std::lock_guard<std::mutex> guard(sync);
    if(!cache.empty()) {
      auto ret = cache.back();
      cache.pop_back();
      return ret;
      }
  }

  VkDescriptorPoolCreateInfo poolInfo = {};
  poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  poolInfo.maxSets       = capacity.sets;
  poolInfo.flags         = 0;
  poolInfo.poolSizeCount = uint32_t(capacity.count);
  poolInfo.pPoolSizes    = capacity.descriptors;

  VkDescriptorPool ret = VK_NULL_HANDLE;
  vkAssert(vkCreateDescriptorPool(dev.device.impl, &poolInfo, nullptr, &ret));
  return ret;
  }

void VPoolCache::freePool(VkDescriptorPool p) {
  std::lock_guard<std::mutex> guard(sync);
  if(cache.size()>=MaxCache) {
    vkDestroyDescriptorPool(dev.device.impl, p, nullptr);
    return;
    }

  try {
    cache.push_back(p);
    vkResetDescriptorPool(dev.device.impl, p, 0);
    }
  catch(...) {
    vkDestroyDescriptorPool(dev.device.impl, p, nullptr);
    }
  }

VkDescriptorPool VPoolCache::allocPool(const LayoutDesc &l) {
  VkDescriptorPoolSize poolSize[int(ShaderReflection::Class::Count)] = {};
  size_t               pSize   = 0;

  for(size_t i=0; i<MaxBindings; ++i) {
    if(l.stage[i]==Tempest::Detail::ShaderReflection::None)
      continue;
    auto     cls = l.bindings[i];
    uint32_t cnt = l.count[i];
    if((l.runtime & (1u << i))!=0)
      cnt = std::max<uint32_t>(1, l.count[i]);
    switch(cls) {
      case ShaderReflection::Ubo:     addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);             break;
      case ShaderReflection::Texture: addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);     break;
      case ShaderReflection::Image:   addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);              break;
      case ShaderReflection::Sampler: addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_SAMPLER);                    break;
      case ShaderReflection::SsboR:
      case ShaderReflection::SsboRW:  addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);             break;
      case ShaderReflection::ImgR:
      case ShaderReflection::ImgRW:   addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);              break;
      case ShaderReflection::Tlas:    addPoolSize(poolSize,pSize,cnt,VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR); break;
      case ShaderReflection::Push:    break;
      case ShaderReflection::Count:   break;
      }
    }

  VkDescriptorPoolCreateInfo poolInfo = {};
  poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  poolInfo.maxSets       = 1;
  poolInfo.flags         = 0;
  poolInfo.poolSizeCount = uint32_t(pSize);
  poolInfo.pPoolSizes    = poolSize;

  if(l.isUpdateAfterBind())
    poolInfo.flags |= VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;

  VkDevice dev = this->dev.device.impl;
  VkDescriptorPool ret = VK_NULL_HANDLE;
  vkAssert(vkCreateDescriptorPool(dev,&poolInfo,nullptr,&ret));
  return ret;
  }

VkDescriptorSet VPoolCache::allocDescSet(VkDescriptorPool pool, VkDescriptorSetLayout lay) {
  VkDescriptorSetAllocateInfo allocInfo = {};
  allocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocInfo.descriptorPool     = pool;
  allocInfo.descriptorSetCount = 1;
  allocInfo.pSetLayouts        = &lay;

  VkDevice        dev  = this->dev.device.impl;
  VkDescriptorSet desc = VK_NULL_HANDLE;
  VkResult        ret  = vkAllocateDescriptorSets(dev,&allocInfo,&desc);
  vkAssert(ret);
  return desc;
  }

VPoolCache::Inst VPoolCache::allocBindless(const PushBlock& pb, const LayoutDesc& layout, const Bindings& binding) {
  auto lx = layout;
  for(uint32_t mask = lx.runtime; mask!=0;) {
    const int i = std::countr_zero(mask);
    mask ^= (1u << i);
    auto* a = reinterpret_cast<const VDescriptorArray*>(binding.data[i]);
    // same as in VDescriptorArray: every new count is a new layout, and recompiles the pipelines
    lx.count[i] = dev.roundUpDescriptorCount(lx.bindings[i], a->size());
    }

  Inst ret;
  ret.dLay = dev.setLayouts.findLayout(lx);
  ret.pLay = dev.psoLayouts.findLayout(pb, ret.dLay);

  std::lock_guard<std::mutex> guard(sync);
  for(size_t i = descriptors.size(); i-->0;) {
    auto& d = descriptors[i];
    if(d.dLay!=ret.dLay || d.bindings!=binding)
      continue;
    ret.set = d.ptr->set;
    return ret;
    }

  for(size_t i = descriptors.size(); i-->0;) {
    auto& d = descriptors[i];
    if(d.dLay!=ret.dLay || !matchesActive(d.bindings, binding, layout.active))
      continue;
    auto  ptr     = d.ptr;
    auto& desc    = descriptors.emplace_back();
    desc.dLay     = ret.dLay;
    desc.bindings = binding;
    desc.ptr      = ptr;
    ret.set       = desc.ptr->set;
    return ret;
    }

  auto& desc = descriptors.emplace_back();
  try {
    desc.dLay     = ret.dLay;
    desc.bindings = binding;
    desc.ptr      = std::make_shared<Shared>(*this, lx, ret.dLay);
    initDescriptorSet(desc.ptr->set, binding, lx);
    }
  catch(...) {
    descriptors.pop_back();
    throw;
    }

  ret.set = desc.ptr->set;
  return ret;
  }

void VPoolCache::initDescriptorSet(VkDescriptorSet dset, const Bindings &binding, const LayoutDesc& l) {
  VkCopyDescriptorSet    cpy[MaxBindings] = {};
  uint32_t               cntCpy = 0;

  VPushDescriptor::WriteInfo winfo[MaxBindings] = {};
  VkWriteDescriptorSet       wr   [MaxBindings] = {};
  uint32_t                   cntWr = 0;

  for(size_t i=0; i<MaxBindings; ++i) {
    if((l.active & (1u << i))==0)
      continue;

    VkCopyDescriptorSet& cx = cpy[cntCpy];
    if((binding.array & (1u << i))!=0) {
      // assert((l.runtime & (1u << i))!=0);
      auto arr = reinterpret_cast<const VDescriptorArray*>(binding.data[i]);
      cx.sType           = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET;
      cx.pNext           = nullptr;
      cx.srcSet          = arr->set();
      cx.srcBinding      = 0;
      cx.srcArrayElement = 0;
      cx.dstSet          = dset;
      cx.dstBinding      = uint32_t(i);
      cx.dstArrayElement = 0;
      cx.descriptorCount = uint32_t(arr->size());
      if(cx.descriptorCount>0)
        ++cntCpy;
      continue;
      }

    VPushDescriptor::write(dev, wr[cntWr], winfo[cntWr], uint32_t(i), l.bindings[i],
                           binding.data[i], binding.offset[i], binding.map[i], binding.smp[i]);

    VkWriteDescriptorSet& wx = wr[cntWr];
    wx.dstSet = dset;
    if(wx.descriptorCount>0)
      ++cntWr;
    }

  vkUpdateDescriptorSets(dev.device.impl, cntWr, wr, cntCpy, cpy);
  }

#endif
