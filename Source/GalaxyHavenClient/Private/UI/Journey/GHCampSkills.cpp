#include "UI/Journey/GHCampWidgets.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "GameFramework/PlayerController.h"
#include "Abilities/GHSkillCatalog.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Settings/GHPlayerSettings.h"

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    static FString SkillStatus(const AGHPlanetCharacter& Character, const FGHJournal& Journal, const FGHSkillDefinition& Skill)
    {
        if (!Journal.Skills.Knows(Skill.Id)) return TEXT("未学");
        const auto Ms = Character.DashCooldownMs(Skill.Id);
        if (Ms > 0) return FString::Printf(TEXT("%.1f 秒"), Ms / 1000.);
        return Character.Stamina() < Skill.StaminaCost(Journal.Quest) ? TEXT("体力不足") : TEXT("就绪");
    }

    FText Vitals(const AGHPlanetCharacter& Character, const FGHJournal& Journal, bool bCompact)
    {
        FString Dash;
        const auto* World = Character.GetWorld();
        const auto* Game = World->GetGameState<AGHGalaxyGameState>();
        const auto* Keys = UGHPlayerSettings::For(World);
        if (const auto* Skill = Game && Keys ? Journal.Skills.SelectDash(Game->Catalogs().Skills(), Keys->SelectedDash) : nullptr)
        {
            if (!bCompact || Journal.Skills.Knows(Skill->Id))
                Dash = Keys->Label(EKeys::L).ToString() + TEXT(" ") + Skill->Label + TEXT(" ") +
                    SkillStatus(Character, Journal, *Skill) + TEXT("    ") + Keys->Label(EKeys::Z).ToString() + TEXT(" 切换");
        }
        if (bCompact) return FText::FromString(Dash);
        return FText::FromString(FString::Printf(TEXT("生命 %d/%d    体力 %d/%d    %s"),
            Character.Health(),int32(Debug::Read(Character.GetWorld(),EGHParam::HealthLimit)),
            Character.Stamina(),int32(Debug::Read(Character.GetWorld(),EGHParam::StaminaLimit)),*Dash));
    }

    FString UnlockHint(const UGHJourney& Journal, int32 RequiredQuest)
    {
        if (Journal.State().Quest.Unlocks(RequiredQuest)) return {};
        const auto* World = Journal.GetWorld();
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Quest = Game ? Game->Catalogs().Quests().Find(RequiredQuest) : nullptr;
        return Quest ? TEXT("需完成「") + Quest->Label + TEXT("」") : TEXT("前置委托未开放");
    }

    FName SkillTag(A Command, int32 Id)
    {
        const TCHAR* Prefix = Command == A::Learn ? TEXT("CampLearn") : TEXT("CampDash");
        return Id == Skills::DefaultDash ? FName(Prefix) : FName(*FString::Printf(TEXT("%s%d"), Prefix, Id));
    }

    TSharedRef<SWidget> SkillRow(TWeakObjectPtr<UGHJourney> Owner, const FGHSkillDefinition& Skill, int32 Version)
    {
        auto Row = SNew(SHorizontalBox);
        for (A Op : {A::Learn, A::Dash})
        {
            if (!Skill.Supports(Op)) continue;
            const FEntryAction Entry{Owner, Op, Skill.Id, Version};
            Row->AddSlot().Padding(3, 2)
            [
                SNew(SButton).Tag(SkillTag(Op, Skill.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 3))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).IsEnabled_Lambda([Entry]{ return Entry.Enabled(); })
                .Text_Lambda([Owner, Op, Skill]
                {
                    if (!Owner.IsValid()) return FText::GetEmpty();
                    if (Op == A::Learn)
                    {
                        const FString Locked = UnlockHint(*Owner.Get(), Skill.RequiredQuest);
                        if (!Locked.IsEmpty()) return FText::FromString(Skill.Label + TEXT("\n") + Locked);
                        return FText::FromString(FString::Printf(TEXT("%s%s\n%d 星币"),
                            Owner->State().Skills.Knows(Skill.Id) ? TEXT("已学") : TEXT("学习"), *Skill.Label, Skill.LearnPrice));
                    }
                    const auto* PC = Cast<APlayerController>(Owner->GetOwner());
                    const auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
                    const FString Status = Pawn ? SkillStatus(*Pawn, Owner->State(), Skill) : FString();
                    const auto& Log = Owner->State().Quest;
                    return FText::FromString(FString::Printf(TEXT("施放  %s\n%d 体力  冷却 %g 秒"),
                        *Status, Skill.StaminaCost(Log), Skill.Cooldown(Log) / 1000.));
                })
                .OnClicked_Lambda([Entry]{ Entry.Submit(); return FReply::Handled(); })
            ];
        }
        return Row;
    }
}
