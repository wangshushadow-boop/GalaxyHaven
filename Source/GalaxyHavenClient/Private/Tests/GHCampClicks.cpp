#include "UI/Journey/GHCampWidgets.h"
#include "Tests/GHCampTest.h"
#include "Widgets/Input/SButton.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace GH::Camp
{
    using A = EGHAction;
    static TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        if (Root->GetTag() == Tag && Root->GetType() == TEXT("SButton"))
            return StaticCastSharedRef<SButton>(Root);
        auto* Children = Root->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
            if (auto Button = FindButton(Children->GetChildAt(I), Tag)) return Button;
        return nullptr;
    }

    static bool ClickButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        auto Button = FindButton(Root, Tag);
        if (!Button) return false;
        // 自动化可以在同帧打开面板并点击，先求值绑定的可用状态。
        Button->UpdateAllAttributes();
        if (!Button->IsEnabled()) return false;
        Button->SimulateClick();
        return true;
    }

    bool ClickDefinition(const TSharedRef<SWidget>& Root, A Command, int32 Id)
    {
        return ClickButton(Root, DefinitionTag(Command, Id));
    }

    bool ClickEquipment(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, EquipmentTag(Id));
    }

    bool NextTradePage(const TSharedRef<SWidget>& Root)
    {
        return ClickButton(Root, PageTag(A::Trade,1));
    }

    bool ClickSkill(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return ClickButton(Root, SkillTag(Op, Id));
    }

    bool HasSkillButton(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return FindButton(Root, SkillTag(Op, Id)).IsValid();
    }

    bool ClickQuest(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, QuestTag(Id));
    }
}
#endif
