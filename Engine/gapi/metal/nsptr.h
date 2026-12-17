#pragma once

#include <Tempest/Except>

#include <algorithm>

namespace Tempest {
namespace Detail {

template<class T>
class NsPtr final {
  public:
    NsPtr()=default;
    explicit NsPtr(T* t) :p(t){}
    NsPtr(const NsPtr& t) = delete;
    NsPtr(NsPtr&& other):p(other.p){ other.p=nullptr; }
    ~NsPtr(){ if(p!=nullptr) p->release(); }

    static NsPtr<T> init() {
      auto ptr = T::alloc();
      return init(ptr == nullptr ? nullptr : ptr->init());
      }

    static NsPtr<T> init(T* ptr) {
      if(ptr == nullptr)
        throw std::system_error(GraphicsErrc::OutOfHostMemory);
      return NsPtr<T>(ptr);
      }

    static NsPtr<T> retain(T* ptr) {
      if(ptr == nullptr)
        throw std::system_error(GraphicsErrc::OutOfVideoMemory);
      return NsPtr<T>(ptr->retain());
      }

    NsPtr& operator = (const NsPtr&)=delete;
    NsPtr& operator = (NsPtr&& other) { std::swap(other.p,p); return *this; }
    NsPtr& operator = (std::nullptr_t) { if(p!=nullptr) p->release(); p = nullptr; return *this; }

    T* operator -> () { return  p; }
    T& operator *  () { return *p; }
    T*& get() { return p; }
    T*  get() const { return p; }

    bool operator == (std::nullptr_t) const { return p==nullptr; }
    bool operator != (std::nullptr_t) const { return p!=nullptr; }

  private:
    T* p=nullptr;
  };

}
}
