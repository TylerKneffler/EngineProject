#include "Core/Components/UI/UIList.h"
#include "Core/Components/UI/UIButton.h"
#include "Core/Scene/Object.h"

namespace Engine::Components
{
UIList::UIList()
{
    SetTypeName(COMPONENT_TYPE_NAME(UIList));
    singlecomponent = true;
    RegisterOptionFields();
}

std::string UIList::Describe() const
{
    return "list, " + DescribeOptions() + (Owner && !Owner->GetComponent<UIButton>() ? " - needs a UIButton on its object" : "");
}
}
