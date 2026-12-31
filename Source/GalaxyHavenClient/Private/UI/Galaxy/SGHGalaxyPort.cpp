#include "UI/Galaxy/SGHGalaxyMap.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Galaxy/GHPlanetTravel.h"
#include "GameFramework/PlayerController.h"
#include "Home/GHHome.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCatalog.h"
#include "Players/GHPlayerSession.h"
#include "UI/GHUIStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SGHGalaxyMap::PortOptions(const FString& Target)
{
    using namespace GH::UIStyle;
    using namespace GH::Transit;
    using A = EGHPortAction;
    const auto Stack = SNew(SVerticalBox);
    if (!Player.IsValid()) return Stack;
    const auto* Game = Player->GetWorld()->GetGameState<AGHGalaxyGameState>();
    const auto* Session = Player->FindComponentByClass<UGHPlayerSession>();
    const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
    const auto* Homes = Player->FindComponentByClass<UGHHomeComponent>();
    const TWeakObjectPtr<UGHPlanetTravel> Travel = Player->FindComponentByClass<UGHPlanetTravel>();
    if (Session) JournalRevision = Session->State().Revision;
    if (Bag) InventoryRevision = Bag->GetSnapshot().Revision;
    if (!Game || !Session || !Bag || !Homes || !Travel.IsValid()) return Stack;
    const auto& From = Game->GetChart().Generation.PlanetId;
    const auto* Source = Homes->Find(From);
    const auto* Destination = Homes->Find(Target);
    const auto* Site = GetDefault<UGHPlanetCatalog>()->Find(Target);
    if (Game->GetChart().HasTestHome() || !Site ||
        (Game->Planet().Role() == EGHPlanetRole::Home && (!Source || !Source->bCanVisit)) ||
        (Site->Role == EGHPlanetRole::Home && (!Destination || !Destination->bCanVisit))) return Stack;

    const auto Note = [&](const FString& Text, FLinearColor Color = Light)
    {
        const auto Label = MakeCaption(FText::FromString(Text), 12, Color, false);
        Label->SetAutoWrapText(true);
        Stack->AddSlot().AutoHeight().Padding(0, 5)[Label];
    };
    const auto Operate = [&](FName Tag, const FString& Text, A Action, int32 Item = INDEX_NONE, int32 Count = 0)
    {
        Stack->AddSlot().AutoHeight().Padding(0, 2)[ActionButton(Tag, FText::FromString(Text),
            [Travel, Action, Target, Item, Count]
            {
                if (Travel.IsValid()) Travel->Port(Action, Target, Item, Count);
                return FReply::Handled();
            })];
    };
    const auto& Ship = Session->State().Ship;
    const int32 Load = Payload(Bag->GetSnapshot(), Session->State());
    Stack->AddSlot().AutoHeight().Padding(0, 12, 0, 4)[Divider()];
    Note(FString::Printf(TEXT("星港   %s    ·    %lld 星币"), *From, Session->State().Wallet.Balance), Cyan);
    if (Load < 0)
    {
        Note(TEXT("正在同步随身物资…"));
        return Stack;
    }
    Note(FString::Printf(TEXT("随行总载荷 %d 件 · 含背包、随身仓、委托货物和货舱"), Load));
    if (Ship.bOwned)
    {
        Note(FString::Printf(TEXT("燃油 %d / %d    货舱 %d / %d  %s"), Ship.Fuel, Tank, Ship.Quantity, Hold,
            Ship.Quantity ? GH::Inventory::MaterialName(Ship.Material) : TEXT("空舱")));
    }
    if (Target != From)
    {
        const auto Shuttle = Quote(EGHRoute::Shuttle, From, Target, Load);
        if (Shuttle.Valid())
        {
            Note(FString::Printf(TEXT("免费航班%s  %d 秒 · 每批 %d 件"),
                Shuttle.bViaHub ? TEXT("经主星中转 · 两段共") : TEXT("直达"), Shuttle.Seconds, Shuttle.Capacity));
            if (Batches(Load) > MaxShuttleBatches)
                Note(FString::Printf(TEXT("已达每段等待上限 %d 秒"), MaxShuttleBatches * ShuttleBatchSeconds));
        }
        const auto Cargo = Quote(EGHRoute::Ship, From, Target, Load);
        if (Cargo.Valid())
        {
            Note(FString::Printf(TEXT("货船  %d 秒 · %d 油 · 限 %d 件"), Cargo.Seconds, Cargo.Fuel, Cargo.Capacity));
            if (Ship.bOwned && Ship.Fuel >= Cargo.Fuel)
                Stack->AddSlot().AutoHeight()[ActionButton(TEXT("FlyShip"), INVTEXT("驾驶飞船直达"), [Travel, Target]
                {
                    if (Travel.IsValid()) Travel->Visit(Target, EGHRoute::Ship);
                    return FReply::Handled();
                })];
        }
        else if (Load > Hold) Note(FString::Printf(TEXT("货船超载 · 随行总量上限 %d 件"), Hold), Gold);
        const auto Gate = Quote(EGHRoute::Gate, From, Target, Load);
        const bool bLinked = (Source && Source->Gate == Target) || (Destination && Destination->Gate == From);
        if (bLinked && Gate.Valid())
        {
            Note(FString::Printf(TEXT("虫洞  %d 秒 · %d 星币 · 限 %d 件"), Gate.Seconds, Gate.Coins, Gate.Capacity));
            Stack->AddSlot().AutoHeight()[ActionButton(TEXT("UseGate"), INVTEXT("穿越虫洞"), [Travel, Target]
            {
                if (Travel.IsValid()) Travel->Visit(Target, EGHRoute::Gate);
                return FReply::Handled();
            })];
        }
        else if (bLinked) Note(FString::Printf(TEXT("虫洞超载 · 随行总量上限 %d 件"), GateCapacity), Gold);
        else if (Source && Source->bOwner && Source->Gate.IsEmpty() &&
            Site->Role != EGHPlanetRole::Home)
        {
            Note(FString::Printf(TEXT("建造需 %d 星币、%d 金属、%d 木板。每次通行收取维护费。"),
                GatePrice, GateMetal, GatePlank));
            Operate(TEXT("BuildGate"), TEXT("建造双向虫洞至 ") + Target, A::BuildGate);
        }
    }
    if (Source && Source->bOwner && !Source->Gate.IsEmpty() && From == Target)
        Operate(TEXT("RemoveGate"), TEXT("拆除通往 ") + Source->Gate + TEXT(" 的虫洞（不返料）"), A::RemoveGate);

    if (!Ship.bOwned)
    {
        if (GH::Planet::Role(*Player->GetWorld()) == EGHPlanetRole::Hub)
            Operate(TEXT("BuyShip"), FString::Printf(TEXT("购船 %d 星币 · 含 %d 油"), ShipPrice, InitialFuel), A::BuyShip);
        return Stack;
    }
    if (Ship.Fuel < Tank)
    {
        const int32 Units = FMath::Min(10, Tank - Ship.Fuel);
        Operate(TEXT("Refuel"), TEXT("加 1 油 · 1 星币"), A::Refuel, INDEX_NONE, 1);
        if (Units > 1) Operate(TEXT("RefuelBatch"), FString::Printf(TEXT("加 %d 油 · %d 星币"), Units, Units),
            A::Refuel, INDEX_NONE, Units);
    }
    if (Ship.Quantity)
    {
        Operate(TEXT("Unload"), TEXT("卸下 1 件"), A::Unload, Ship.Material, 1);
        if (Ship.Quantity > 1) Operate(TEXT("UnloadAll"), TEXT("全部卸入背包"), A::Unload, Ship.Material, Ship.Quantity);
    }
    const auto Stock = Bag->GetSnapshot().Layout.Materials();
    if (!Stock || Ship.Quantity == Hold) return Stack;
    for (int32 I = 0; I < GH::Inventory::MaterialCount(); ++I)
    {
        if (Ship.Quantity && Ship.Material != I) continue;
        const int32 Count = FMath::Min3((*Stock)[I], Hold - Ship.Quantity, Batch);
        if (Count <= 0) continue;
        const auto* Name = GH::Inventory::MaterialName(I);
        Operate(FName(*FString::Printf(TEXT("Load%d"), I)), FString::Printf(TEXT("装入 %s × 1"), Name), A::Load, I, 1);
        if (Count > 1) Operate(FName(*FString::Printf(TEXT("LoadBatch%d"), I)),
            FString::Printf(TEXT("装入 %s × %d"), Name, Count), A::Load, I, Count);
    }
    return Stack;
}
