#pragma once

#include "Coop/GHCoopComponent.h"
#include "Inventory/GHInventoryComponent.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"

namespace GH::Coop
{
    // 构建本次快照的控件。回调只捕获弱引用、角色和报价版本，不保留对库存或面板的引用。
    struct FPanel
    {
        const FContext& C;
        const FGHInventorySnapshot& Bag;
        FGHAssetVersion Assets;
        TSharedRef<SVerticalBox> Body;
        TWeakObjectPtr<UGHCoopComponent> Owner;
        FGHActorIntent Actor;
        int64& NextRefresh;

        void Line(const FString& Text, FLinearColor Color = UIStyle::Light);
        void Countdown(const FString& Label, int64 EndTime);
        TSharedRef<SWidget> MakeButton(const FString& Text, auto Action, int32 Material = INDEX_NONE, int32 Quantity = 0)
        {
            const uint8 Code = uint8(Action);
            const auto Topic = Owner->Current;
            const FGHCoopIntent Intent{Topic, Code, Material, Quantity, Owner->View.Revision, Assets};
            const auto Tag = FName(*FString::Printf(TEXT("Coop%d_%d_%d_%d"), int32(Topic), int32(Code), Material, Quantity));
            return UIStyle::ActionButton(Tag, FText::FromString(Text),
                [Weak = Owner, Viewer = Actor, Shown = Owner->Serial, Intent]
                {
                    if (Weak.IsValid() && Shown == Weak->Serial && Viewer.Resolve(Weak->GetOwner())) Weak->Request(Intent);
                    return FReply::Handled();
                });
        }
        void Button(const FString& Text, auto Action, int32 Material = INDEX_NONE, int32 Quantity = 0)
        {
            Body->AddSlot().AutoHeight().Padding(0, 3)[MakeButton(Text, Action, Material, Quantity)];
        }
    };

    void ExpeditionPanel(FPanel& P, const FGHExpedition& State);
    void GuildPanel(FPanel& P, const FGHGuild& State, const FGHInventoryReservation& Pending);
    void FrontierPanel(FPanel& P, const FGHFrontier& State);
    TSharedRef<SWidget> CoopPanel(TWeakObjectPtr<UGHCoopComponent> Owner, const FGHActorIntent& Actor);
}
