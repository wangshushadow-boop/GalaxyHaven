#include "UI/Journey/SGHCampPanel.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Combat/GHTrainingBeast.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> GH::Camp::Shortcut(APlayerController* Controller, UGHPlayerSettings* Preferences, FGHCampWalker Walker,
    TAttribute<bool> bShown, TAttribute<const AActor*> RangedTarget, FOnClicked OnOpen, TSharedPtr<SWidget>& Button)
{
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Controller->FindComponentByClass<UGHJourney>();
    return SNew(SVerticalBox)
        .Visibility_Lambda([bShown,Journal]{
            return bShown.Get() && Journal.IsValid() ?
                EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
        })
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SAssignNew(Button,SButton).Tag("CampOpen").ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .Cursor(EMouseCursor::Hand)
                .Text_Lambda([Preferences]{return Preferences->Hint(INVTEXT("J   服务站"),true);}).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                .ContentPadding(FMargin(12,6)).OnClicked(OnOpen)
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(9,0).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Light)
                .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                .Text_Lambda([Preferences,Walker,RangedTarget,Journal]{
                    return Walker() && Journal.IsValid() ?
                        GH::Camp::Vitals(*Walker(),Journal->State(),true) : FText::GetEmpty();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0,5)
        [
            SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Gold)
            .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
            .Text_Lambda([Preferences,Walker,RangedTarget,Journal]{
                if (!Journal.IsValid() || !Walker() || !Preferences->On(GH::Options::EId::Quest)) return FText::GetEmpty();
                const auto& State = Journal->State();
                const auto* Beast = IsValid(State.Camp) ? State.Camp->Beast.Get() : nullptr;
                const bool Riding = Walker()->Mount().IsMounted();
                const bool Bow = Walker()->HeldItem() == EGHHeldItem::Bow;
                if (Riding && !Bow) return Preferences->Hint(INVTEXT("独轮车    H  下车"));
                const auto View = Walker()->Actions().View();
                const auto& World = *Walker()->GetWorld();
                const auto* Port = AGHFieldStation::StationAt(World, EGHStationSite::Port);
                const auto* Service = AGHFieldStation::StationAt(World, EGHStationSite::Service);
                const auto* Field = AGHFieldStation::StationAt(World, EGHStationSite::Training);
                FString Hint = Riding ? TEXT("独轮车    H  下车") :
                    Port && Port->InRange(*Walker()) ? TEXT("M  选择目的地 · 免费乘航班") :
                    Field && AGHFieldStation::AtTraining(*Walker()) ? TEXT("J  训练场 · 召唤讨伐目标") :
                    Service && Service->InRange(*Walker()) ? TEXT("J  打开服务站    H  骑乘") :
                    Port ? TEXT("星港 ") + GH::Camp::Distance(*Walker(), *Port) + TEXT("    M  查看星图") : FString();
                const auto& Guide = State.Quest.Get(GH::Quests::FirstVoyage);
                if (Guide.Stage == EGHQuest::Active)
                    Hint += FString::Printf(TEXT("\n%s  %d/%d    资源星野外 · 钻机伐木"), *Guide.Label, Guide.Progress, Guide.Target);
                else if (Guide.Stage == EGHQuest::Ready) Hint += TEXT("\n第一次远行已完成 · 回 C 服务站交单");
                else if (!Guide.Id && GH::Planet::Role(World) == EGHPlanetRole::Hub && Service)
                    Hint += TEXT("\nJ  任务中心 ") + GH::Camp::Distance(*Walker(), *Service) + TEXT("    接取「第一次远行」");
                if (IsValid(Beast))
                {
                    if (Bow && RangedTarget.Get() == Beast) Hint += TEXT("    已瞄准");
                    const TCHAR* Tell = Beast->Phase() == EGHBeastPhase::Windup ?
                        (Riding ? TEXT("    即将反击！") : TEXT("    即将反击！按 Ctrl 翻滚")) :
                        Beast->Phase() == EGHBeastPhase::Down ? TEXT("    已倒地") : TEXT("");
                    Hint += FString::Printf(TEXT("\n%s  %d / %d%s"),*GH::Camp::MonsterName(Beast->GetWorld(),
                        Beast->MonsterId()), Beast->Health(), Beast->HealthLimit(), Tell);
                }
                if (const uint8 Combo = View.ActiveCombo())
                    Hint += FString::Printf(TEXT("    连击 %d / %d"), Combo, GH::Melee::LightSteps(View.Frame.bSword));
                if (View.bHasBuffer) Hint += TEXT("    已预输入");
                const auto* Reply = Journal->Feedback();
                if (Reply && Reply->Result != EGHResult::Success && GH::Camp::ShowActionFailure(Reply->Action))
                    Hint += TEXT("\n") + GH::Camp::ReplyText(*Journal.Get()).ToString();
                return Preferences->Hint(FText::FromString(Hint));
            })
        ];
}
