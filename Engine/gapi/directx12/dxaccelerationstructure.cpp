#if defined(TEMPEST_BUILD_DIRECTX12)

#include "dxaccelerationstructure.h"

#include "dxdevice.h"
#include "dxbuffer.h"

#include "guid.h"

using namespace Tempest;
using namespace Tempest::Detail;

void DxBlasBuildCtx::pushGeometry(DxDevice& dx,
                                  const DxBuffer& ivbo, size_t vboSz, size_t stride,
                                  const DxBuffer& iibo, size_t iboSz, size_t ioffset, IndexClass icls) {
  auto& vbo = const_cast<DxBuffer&>(ivbo);
  auto& ibo = const_cast<DxBuffer&>(iibo);

  D3D12_RAYTRACING_GEOMETRY_DESC geometryDesc = {};
  geometryDesc.Type                                 = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
  geometryDesc.Flags                                = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
  geometryDesc.Triangles.Transform3x4               = 0;
  geometryDesc.Triangles.IndexFormat                = nativeFormat(icls);
  geometryDesc.Triangles.VertexFormat               = DXGI_FORMAT_R32G32B32_FLOAT;
  geometryDesc.Triangles.IndexCount                 = UINT(iboSz);
  geometryDesc.Triangles.VertexCount                = UINT(vboSz);
  geometryDesc.Triangles.IndexBuffer                = ibo.impl->GetGPUVirtualAddress() + ioffset*sizeofIndex(icls);
  geometryDesc.Triangles.VertexBuffer.StartAddress  = vbo.impl->GetGPUVirtualAddress();
  geometryDesc.Triangles.VertexBuffer.StrideInBytes = stride;

  geometry.push_back(geometryDesc);
  }

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO DxBlasBuildCtx::buildSizes(DxDevice& dx) const {
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS  blasInputs     = buildCmd(dx, nullptr);
  D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO buildSizesInfo = {};

  ComPtr<ID3D12Device5> m_dxrDevice;
  dx.device->QueryInterface(uuid<ID3D12Device5>(), reinterpret_cast<void**>(&m_dxrDevice));
  m_dxrDevice->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &buildSizesInfo);

  return buildSizesInfo;
  }

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS DxBlasBuildCtx::buildCmd(DxDevice& dx, DxBuffer* scratch) const {
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
  blasInputs.Type           = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
  blasInputs.Flags          = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
  blasInputs.pGeometryDescs = geometry.data();
  blasInputs.NumDescs       = UINT(geometry.size());
  return blasInputs;
  }


DxAccelerationStructure::DxAccelerationStructure(DxDevice& dx)
  :owner(dx) {
  }

DxAccelerationStructure::~DxAccelerationStructure() {
  }

void DxAccelerationStructure::build(const AbstractGraphicsApi::RtGeometry* geom, size_t size) {
  DxBlasBuildCtx ctx;
  for(size_t i=0; i<size; ++i) {
    auto& vbo     = *reinterpret_cast<const DxBuffer*>(geom[i].vbo);
    auto  vboSz   = geom[i].vboSz;
    auto  stride  = geom[i].stride;
    auto& ibo     = *reinterpret_cast<const DxBuffer*>(geom[i].ibo);
    auto  iboSz   = geom[i].iboSz;
    auto  ioffset = geom[i].ioffset;
    auto  icls    = geom[i].icls;
    ctx.pushGeometry(owner, vbo, vboSz, stride, ibo, iboSz, ioffset, icls);
    }

  const auto buildSizesInfo = ctx.buildSizes(owner);
  if(buildSizesInfo.ResultDataMaxSizeInBytes<=0)
    throw std::system_error(GraphicsErrc::UnsupportedExtension);

  auto  scratch = owner.dataMgr().allocStagingMemory(nullptr, buildSizesInfo.ScratchDataSizeInBytes, MemUsage::ScratchBuffer, BufferHeap::Device);
  DSharedPtr<AbstractGraphicsApi::Buffer*> pScratch(new DxBuffer(std::move(scratch)));

  impl = owner.allocator.alloc(nullptr, buildSizesInfo.ResultDataMaxSizeInBytes, MemUsage::AsStorage, BufferHeap::Device);
  DSharedPtr<AbstractGraphicsApi::AccelerationStructure*> pThis(this);

  auto& mgr = owner.dataMgr();
  auto  cmd = owner.dataMgr().get();
  cmd->begin(SyncHint::NoPendingReads);
  for(size_t i=0; i<size; ++i) {
    DSharedPtr<const AbstractGraphicsApi::Buffer*> vbo(geom[i].vbo);
    DSharedPtr<const AbstractGraphicsApi::Buffer*> ibo(geom[i].ibo);
    cmd->hold(vbo);
    cmd->hold(ibo);
    }
  cmd->hold(pScratch);
  cmd->hold(pThis);
  cmd->buildBlas(impl,ctx,*pScratch.handler);
  cmd->end();

  mgr.submit(std::move(cmd));
  }


DxTopAccelerationStructure::DxTopAccelerationStructure(DxDevice& dx)
  :owner(dx) {
  }

DxTopAccelerationStructure::~DxTopAccelerationStructure() {
  }

void DxTopAccelerationStructure::build(const RtInstance* inst, AccelerationStructure* const * as, size_t asSize) {
  ComPtr<ID3D12Device5> m_dxrDevice;
  owner.device->QueryInterface(uuid<ID3D12Device5>(), reinterpret_cast<void**>(&m_dxrDevice));

  Detail::DSharedPtr<AbstractGraphicsApi::Buffer*> pBuf;
  if(asSize>0) {
    DxBuffer buf = owner.allocator.alloc(nullptr, asSize*sizeof(D3D12_RAYTRACING_INSTANCE_DESC), MemUsage::StorageBuffer | MemUsage::Transfer, BufferHeap::Device);

    pBuf = Detail::DSharedPtr<AbstractGraphicsApi::Buffer*>(new Detail::DxBuffer(std::move(buf)));
    }
  std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances(asSize);

  for(size_t i=0; i<asSize; ++i) {
    auto blas = reinterpret_cast<DxAccelerationStructure*>(as[i]);

    // NOTE: same as vulkan
    auto& objInstance = instances[i];
    for(int x=0; x<3; ++x)
      for(int y=0; y<4; ++y)
        objInstance.Transform[x][y] = inst[i].mat.at(y,x);
    objInstance.InstanceID                          = inst[i].id;
    objInstance.InstanceMask                        = inst[i].mask;
    objInstance.InstanceContributionToHitGroupIndex = 0;
    objInstance.Flags                               = nativeFormat(inst[i].flags);
    objInstance.AccelerationStructure               = blas->impl.impl->GetGPUVirtualAddress();
    }

  if(asSize > 0)
    pBuf.handler->update(instances.data(), 0, asSize * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
  D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs = {};
  tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
  tlasInputs.Flags       = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
  tlasInputs.NumDescs    = UINT(asSize);
  tlasInputs.Type        = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;

  D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO buildSizesInfo = {};
  m_dxrDevice->GetRaytracingAccelerationStructurePrebuildInfo(&tlasInputs, &buildSizesInfo);
  if(buildSizesInfo.ResultDataMaxSizeInBytes<=0)
    throw std::system_error(GraphicsErrc::UnsupportedExtension);

  auto  scratch = owner.dataMgr().allocStagingMemory(nullptr, buildSizesInfo.ScratchDataSizeInBytes, MemUsage::ScratchBuffer, BufferHeap::Device);
  impl = owner.allocator.alloc(nullptr, buildSizesInfo.ResultDataMaxSizeInBytes, MemUsage::AsStorage, BufferHeap::Device);

  DSharedPtr<AbstractGraphicsApi::AccelerationStructure*> pThis(this);
  DSharedPtr<AbstractGraphicsApi::Buffer*> pScratch(new DxBuffer(std::move(scratch)));

  auto& mgr = owner.dataMgr();
  auto  cmd = mgr.get();
  cmd->begin(SyncHint::NoPendingReads);
  cmd->hold(pScratch);
  cmd->hold(pBuf);
  cmd->hold(pThis);
  cmd->buildTlas(impl, *pBuf.handler, uint32_t(asSize), *pScratch.handler);
  cmd->end();

  mgr.submit(std::move(cmd));
  }

#endif
