#include "Tests/GHCampTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHSlateTest.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Widgets/Input/SButton.h"

namespace GH::Camp
{
    using A = EGHAction;

    static TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        auto Widget = SlateTests::FindWidget(Root, Tag);
        return Widget && Widget->GetType() == TEXT("SButton") ? StaticCastSharedPtr<SButton>(Widget) : nullptr;
    }

    bool RejectsStaleClick(const TSharedRef<SWidget>& Root, FName Tag, const UGHJourney& Journal)
    {
        auto Button = FindButton(Root, Tag);
        if (!Button) return false;
        Button->UpdateAllAttributes();
        if (Button->IsEnabled()) return false;
        // 控件移除前已排队的 Slate 点击也必须经过提交校验。
        const int32 Previous = Journal.LastRequest().Id;
        Button->SetEnabled(true);
        Button->SimulateClick();
        return Journal.LastRequest().Id == Previous;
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
