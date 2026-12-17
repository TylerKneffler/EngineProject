#pragma once
#include "Core/Scene/Object.h"
#include <memory>
#include <typeinfo>
#include <utility>
#include <vector>

namespace Engine::Scene
{
// The scene's components by type: Get<T> lists every T. A type is listed from
// the first time it is asked for and kept up to date from then on. Only what
// needs the type is in this header, as every caller of Get compiles it.
class ComponentRegistry
{
    using Object=Core::Object;
    using Component=Core::Component;
    struct Type
    {
        uint64_t revision=1;
        virtual ~Type()=default;
        // The component as this type, null when it is not one.
        virtual void* Cast(Component* component) const=0;
        virtual void Append(void* component)=0;
        // Goes on with a copy of the list without these. The old list lives on
        // until Release: iterators held by callbacks stay valid until the
        // scene's safe boundary.
        virtual void Replace(const std::vector<void*>& removed)=0;
        virtual void Release()=0;
    };
    template<class T> struct Typed final : Type
    {
        std::vector<T*> components;
        std::vector<std::vector<T*>> retired;
        void* Cast(Component* component) const override { return dynamic_cast<T*>(component); }
        void Append(void* component) override { components.push_back(static_cast<T*>(component)); }
        void Replace(const std::vector<void*>& removed) override
        {
            std::vector<T*> next; next.reserve(components.size()+1);
            for(T* component:components) if(!Contains(removed,component)) next.push_back(component);
            retired.push_back(std::move(components)); components=std::move(next);
        }
        void Release() override { retired.clear(); }
    };
    template<class T> Typed<T>& List(const std::vector<std::unique_ptr<Object>>& objects) const
    {
        Type* type=Find(typeid(T));
        if(!type) type=&Add(typeid(T),std::make_unique<Typed<T>>(),objects);
        return static_cast<Typed<T>&>(*type);
    }
    static bool Contains(const std::vector<void*>& components,const void* component);
    Type* Find(const std::type_info& type) const;
    Type& Add(const std::type_info& type,std::unique_ptr<Type> list,
        const std::vector<std::unique_ptr<Object>>& objects) const;
    struct Data;
    std::unique_ptr<Data> m_data;
public:
    ComponentRegistry();
    ~ComponentRegistry();
    bool Contains(Object* owner) const;
    template<class T> const std::vector<T*>& Get(const std::vector<std::unique_ptr<Object>>& objects) const
    { return List<T>(objects).components; }
    template<class T> uint64_t Revision(const std::vector<std::unique_ptr<Object>>& objects) const
    { return List<T>(objects).revision; }
    void Adopt(Object* owner);
    void Changed(Object* owner);
    void Remove(Object* owner);
    void Remove(Component* component);
    void Reconcile(const std::vector<std::unique_ptr<Object>>& objects);
    void ReleaseSnapshots();
};
}
