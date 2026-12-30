#include "UI/Surface/SGHPlanetView.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Abilities/GHSkillCatalog.h"
#include "Combat/GHTrainingBeast.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHPlanetView::BuildCampShortcut()
{
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Player->FindComponentByClass<UGHJourney>();
    return SNew(SVerticalBox)
        .Visibility_Lambda([this,Journal]{
            return bNetworkPlayer && Camera.OnSurface() && !Modes.UsingTool() && Journal.IsValid() ?
                EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
        })
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SAssignNew(CampButton,SButton).Tag("CampOpen").ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .Cursor(EMouseCursor::Hand)
                .Text_Lambda([this]{return Preferences->Hint(INVTEXT("J   服务站"),true);}).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                .ContentPadding(FMargin(12,6)).OnClicked(this,&SGHPlanetView::ToggleCamp)
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(9,0).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Light)
                .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                .Text_Lambda([this,Journal]{
                    return Walker.IsValid() && Journal.IsValid() ?
                        GH::Camp::Vitals(*Walker.Get(),Journal->State(),true) : FText::GetEmpty();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0,5)
        [
            SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Gold)
            .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
            .Text_Lambda([this,Journal]{
                if (!Journal.IsValid() || !Walker.IsValid() || !Preferences->On(GH::Options::EId::Quest)) return FText::GetEmpty();
                const auto& State = Journal->State();
                const auto& Reply = Journal->Last();
                const auto* Beast = IsValid(State.Camp) ? State.Camp->Beast.Get() : nullptr;
                const bool Riding = Walker->Mount().IsMounted();
                const bool Bow = Walker->HeldItem() == EGHHeldItem::Bow;
                if (Riding && !Bow) return Preferences->Hint(INVTEXT("独轮车    H  下车"));
                const auto View = Walker->Actions().View();
                const auto& World = *Walker->GetWorld();
                const auto* Port = AGHFieldStation::StationAt(World, EGHStationSite::Port);
                const auto* Service = AGHFieldStation::StationAt(World, EGHStationSite::Service);
                const auto* Field = AGHFieldStation::StationAt(World, EGHStationSite::Training);
                FString Hint = Riding ? TEXT("独轮车    H  下车") :
                    Port && Port->InRange(*Walker.Get()) ? TEXT("M  选择目的地 · 免费乘航班") :
                    Field && Field->InRange(*Walker.Get()) ? TEXT("J  训练场 · 召唤讨伐目标") :
                    Service && Service->InRange(*Walker.Get()) ? TEXT("J  打开服务站    H  骑乘") :
                    Port ? TEXT("星港 ") + GH::Camp::Distance(*Walker.Get(), *Port) + TEXT("    M  查看星图") : FString();
                const auto& Guide = State.Quest.Get(GH::Quests::FirstVoyage);
                if (Guide.Stage == EGHQuest::Active)
                    Hint += FString::Printf(TEXT("\n%s  %d/%d    资源星野外 · 钻机伐木"), *Guide.Label, Guide.Progress, Guide.Target);
                else if (Guide.Stage == EGHQuest::Ready) Hint += TEXT("\n第一次远行已完成 · 回 C 服务站交单");
                else if (!Guide.Id && GH::Planet::Role(World) == EGHPlanetRole::Hub && Service)
                    Hint += TEXT("\nJ  任务中心 ") + GH::Camp::Distance(*Walker.Get(), *Service) + TEXT("    接取「第一次远行」");
                if (IsValid(Beast))
                {
                    if (!Bow)
                    {
                        if (const auto* Skill = GH::Skills::Resolve(Walker->GetWorld(), GH::Skills::DefaultDash))
                            Hint += TEXT("    L  ") + Skill->Label;
                    }
                    else if (RangedTarget.Get() == Beast) Hint += TEXT("    已瞄准");
                    const TCHAR* Tell = Beast->Phase() == EGHBeastPhase::Windup ?
                        (Riding ? TEXT("    即将反击！") : TEXT("    即将反击！按 Ctrl 翻滚")) :
                        Beast->Phase() == EGHBeastPhase::Down ? TEXT("    已倒地") : TEXT("");
                    Hint += FString::Printf(TEXT("\n%s  %d / %d%s"),*GH::Camp::MonsterName(Beast->GetWorld(),
                        Beast->MonsterId()), Beast->Health(), Beast->HealthLimit(), Tell);
                }
                if (const uint8 Combo = View.ActiveCombo())
                    Hint += FString::Printf(TEXT("    连击 %d / %d"), Combo, GH::Melee::LightSteps(View.Frame.bSword));
                if (View.bHasBuffer) Hint += TEXT("    已预输入");
                if (Reply.Id && Reply.Id == Journal->LastRequest().Id && Reply.Result != EGHResult::Success &&
                    GH::Camp::ShowActionFailure(Reply.Action))
                    Hint += TEXT("\n") + GH::Camp::ReplyText(*Journal.Get()).ToString();
                return Preferences->Hint(FText::FromString(Hint));
            })
        ];
}
