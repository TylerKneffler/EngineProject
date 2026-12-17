#include "Core/Scene/ComponentRegistry.h"

#include <algorithm>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>

namespace Engine::Scene
{
struct ComponentRegistry::Data
{
    using Components=std::vector<std::pair<Component*,void*>>;
    struct Entry
    {
        std::unique_ptr<Type> type;
        std::unordered_map<Object*,Components> owners;

        void Replace(Object* owner,Components next)
        {
            const auto found=owners.find(owner);
            if(found==owners.end() && next.empty()) return;
            if(found!=owners.end() && found->second==next) return;
            ++type->revision;
            std::vector<void*> removed;
            if(found!=owners.end()) for(const auto& pair:found->second) removed.push_back(pair.second);
            type->Replace(removed);
            for(const auto& pair:next) type->Append(pair.second);
            if(next.empty()) owners.erase(owner); else owners[owner]=std::move(next);
        }
        void Refresh(Object* owner,bool gone)
        {
            Components next;
            if(!gone) for(auto* component:owner->Components)
                if(void* typed=type->Cast(component)) next.emplace_back(component,typed);
            Replace(owner,std::move(next));
        }
        void Remove(Component* component)
        {
            const auto found=owners.find(component->Owner); if(found==owners.end()) return;
            auto next=found->second;
            next.erase(std::remove_if(next.begin(),next.end(),[&](const auto& pair){return pair.first==component;}),next.end());
            Replace(component->Owner,std::move(next));
        }
    };
    std::unordered_map<std::type_index,Entry> types;
    std::unordered_set<Object*> live;
};

ComponentRegistry::ComponentRegistry() : m_data(std::make_unique<Data>()) {}
ComponentRegistry::~ComponentRegistry()=default;

bool ComponentRegistry::Contains(const std::vector<void*>& components,const void* component)
{ return std::find(components.begin(),components.end(),component)!=components.end(); }

bool ComponentRegistry::Contains(Object* owner) const { return m_data->live.count(owner)!=0; }

ComponentRegistry::Type* ComponentRegistry::Find(const std::type_info& type) const
{
    const auto found=m_data->types.find(std::type_index(type));
    return found==m_data->types.end() ? nullptr : found->second.type.get();
}

ComponentRegistry::Type& ComponentRegistry::Add(const std::type_info& type,std::unique_ptr<Type> list,
    const std::vector<std::unique_ptr<Object>>& objects) const
{
    auto& entry=m_data->types[std::type_index(type)];
    entry.type=std::move(list);
    for(const auto& object:objects)
    {
        m_data->live.insert(object.get());
        for(auto* component:object->Components) if(void* typed=entry.type->Cast(component))
        { entry.type->Append(typed); entry.owners[object.get()].emplace_back(component,typed); }
    }
    return *entry.type;
}

void ComponentRegistry::Adopt(Object* owner)
{ m_data->live.insert(owner); for(auto& pair:m_data->types) pair.second.Refresh(owner,false); }
void ComponentRegistry::Changed(Object* owner)
{ if(Contains(owner)) for(auto& pair:m_data->types) pair.second.Refresh(owner,false); }
void ComponentRegistry::Remove(Object* owner)
{ m_data->live.erase(owner); for(auto& pair:m_data->types) pair.second.Refresh(owner,true); }
void ComponentRegistry::Remove(Component* component)
{ if(component && Contains(component->Owner)) for(auto& pair:m_data->types) pair.second.Remove(component); }

void ComponentRegistry::Reconcile(const std::vector<std::unique_ptr<Object>>& objects)
{
    std::unordered_set<Object*> live;
    for(const auto& object:objects) live.insert(object.get());
    for(auto* owner:m_data->live) if(!live.count(owner)) for(auto& pair:m_data->types) pair.second.Refresh(owner,true);
    m_data->live=std::move(live);
    for(const auto& object:objects) Changed(object.get());
}

void ComponentRegistry::ReleaseSnapshots() { for(auto& pair:m_data->types) pair.second.type->Release(); }
}
