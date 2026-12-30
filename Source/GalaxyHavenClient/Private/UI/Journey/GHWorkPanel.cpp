#include "UI/Journey/GHWorkPanel.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Journey/GHCampActions.h"
#include "Data/GHOfferCatalog.h"
#include "Production/GHProductionPlans.h"
#include "UI/GHUIStyle.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace GH::Camp
{
    using namespace UIStyle;
    static FString OrderText(const UGHJourney& Journal, const FGHProductionOrder& Order)
    {
        switch (Order.Stage)
        {
        case EGHOrder::Running:
        {
            const auto* Game = Journal.GetWorld()->GetGameState();
            const double Left = Game ? Order.EndTime - Game->GetServerWorldTimeSeconds() : 0.;
            return FString::Printf(TEXT("%s  加工中  %.1f 秒"), *GH::Inventory::MaterialSummary(Order.Outputs), FMath::Max(0., Left));
        }
        case EGHOrder::Ready: return GH::Inventory::MaterialSummary(Order.Outputs) + TEXT(" 待领");
        case EGHOrder::Refund: return TEXT("待退 ") + GH::Inventory::MaterialSummary(Order.Inputs);
        case EGHOrder::Collected: return TEXT("已领取");
        default: return TEXT("可开工");
        }
    }
    TSharedRef<SWidget> WorkStatus(TWeakObjectPtr<UGHJourney> Journal, TSharedRef<FWorkPreview> Work)
    {
        const auto Text = [Journal,Work]
        {
            if (!Journal.IsValid()) return FText::GetEmpty();
            const auto& State = Journal->State();
            const auto& Site = Work->Place(State);
            const auto* Target = Production::OrderStation(State, Site.Id);
            const int32 Type = Site.bLost ? Site.Order.FacilityId : IsValid(Target) ? Target->FacilityId : 0;
            const auto* Entry = Type ? Offers::ResolveDefinition(EGHAction::BuildMill, Type, Journal->GetWorld()) : nullptr;
            FString Title = Entry ? Entry->Label : Site.Id ? TEXT("个人设施") : TEXT("公共锯木厂");
            if (Site.SourcePlaceId != INDEX_NONE && !Site.Order.HomeId.IsEmpty())
                Title = FString::Printf(TEXT("%s 工位 %d · 工单 %d"), *Site.Order.HomeId, Site.SourcePlaceId, Site.Order.Id);
            else if (Site.Id) Title += FString::Printf(TEXT(" #%d"), Site.Id);
            if (Site.bLost) Title += TEXT(" · 营地结算");
            const auto* PC = Cast<APlayerController>(Journal->GetOwner());
            const auto* Walker = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            if (Walker && IsValid(Target)) Title += TEXT("  ") + Distance(*Walker, *Target);
            Title += TEXT("    ·    ") + OrderText(*Journal.Get(), Site.Order);
            if (Site.Order.Stage != EGHOrder::Running)
            {
                const auto Command = Production::CanCollectOrder(Site.Order.Stage) ? EGHAction::Collect : EGHAction::StartRecipe;
                const auto Status = Work->Check(*Journal.Get(), Command);
                if (Status != EGHResult::Success)
                    Title += TEXT("    ·    ") + Interaction::Failure(Production::WorkVerb(Command), Status).ToString();
            }
            return FText::FromString(Title);
        };
        return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).ColorAndOpacity(Gold)
            .Text_Lambda(Text).ToolTipText_Lambda(Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
    }

    TSharedRef<SWidget> WorkControls(TWeakObjectPtr<UGHJourney> Journal, TSharedRef<FWorkPreview> Work)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().Padding(3)
            [
                SNew(SButton).Tag(TEXT("CampWorkplace")).Text(INVTEXT("切换工位")).HAlign(HAlign_Center)
                .ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).ContentPadding(FMargin(4,7))
                .IsEnabled_Lambda([Journal]
                {
                    return Journal.IsValid() && Journal->State().Production.Places.ContainsByPredicate(
                        [](const auto& Site){ return Site.Id && Site.Selectable(); });
                })
                .OnClicked_Lambda([Journal,Work]
                {
                    if (Journal.IsValid()) Work->Cycle(Journal->State());
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().Padding(3)
            [
                SNew(SButton).Tag(TEXT("CampCollect")).Text(INVTEXT("领取工单")).HAlign(HAlign_Center)
                .ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).ContentPadding(FMargin(4,7))
                .IsEnabled_Lambda([Journal,Work]{ return CanCommand(Journal, EGHAction::Collect, &Work.Get()); })
                .OnClicked_Lambda([Journal,Work]
                {
                    if (CanCommand(Journal, EGHAction::Collect, &Work.Get()))
                        Journal->SendWork(Work->Place(Journal->State()).Id, 0);
                    return FReply::Handled();
                })
            ];
    }
}
