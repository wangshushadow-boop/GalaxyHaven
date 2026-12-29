#include "Journey/GHJourney.h"
#include "Data/GHOfferCatalog.h"
#include "Journey/GHJourneyPlans.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHStock.h"

FGHJourneyAuthority UGHJourney::Authority;

UGHJourney::UGHJourney()
{
    bWantsInitializeComponent = true;
    SetIsReplicatedByDefault(true);
}

void UGHJourney::InitializeComponent()
{
    Super::InitializeComponent();
    Session = GetOwner()->FindComponentByClass<UGHPlayerSession>();
    check(Session);
}

int32 UGHJourney::Send(EGHAction Action, int32 PressId, AGHBeast* Target)
{
    FGHJourneyRequest Request;
    if (Action == EGHAction::Wear || Action == EGHAction::Remove) return 0;
    Request.Action = Action;
    return Submit(Request, PressId, Target);
}

int32 UGHJourney::SendDefinition(EGHAction Action, int32 DefinitionId)
{
    if (DefinitionId <= 0) return 0;
    FGHJourneyRequest Request;
    Request.Action = Action;
    Request.DefinitionId = DefinitionId;
    return Submit(Request);
}

int32 UGHJourney::SendEquipment(int32 From)
{
    if (From < 0) return 0;
    FGHJourneyRequest Request;
    Request.Action = GH::Pack::IsWearSlot(From) ? EGHAction::Remove : EGHAction::Wear;
    Request.EquipmentSlot = From;
    return Submit(Request);
}

int32 UGHJourney::SendStockCraft(uint8 Material, EGHShape Shape, int32 Count)
{
    if (GH::Stock::Index(Material,Shape) == INDEX_NONE || Count <= 0 || Count > GH::Stock::Capacity) return 0;
    FGHJourneyRequest Request;
    Request.Action = EGHAction::StockCraft;
    Request.Stock.Material = Material;
    Request.Stock.Shape = uint8(Shape);
    Request.Stock.Count = Count;
    return Submit(Request);
}

int32 UGHJourney::Submit(FGHJourneyRequest Request, int32 PressId, AGHBeast* Target)
{
    const auto Action = Request.Action;
    const int32 DefinitionId = Request.DefinitionId;
    const auto* StateActor = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!StateActor || Sent.Id == MAX_int32 || GetNetMode() != NM_Client) return 0;
    const auto Selection = GH::Journey::SelectDefinition(*StateActor, Action, DefinitionId);
    if (Selection.Result != EGHResult::Success) return 0;
    const auto* Inventory = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    Request.Id = Sent.Id + 1;
    Request.PriceVersion = GH::Offers::QuoteVersion(Action, GetWorld(), Selection.Version);
    Request.CatalogVersion = Selection.Version;
    const auto& Journal = State();
    Request.Journal = Journal.Revision;
    Request.OrderId = Journal.Order.Id;
    Request.OrderStage = Journal.Order.Stage;
    if (Inventory)
    {
        const auto& Bag = Inventory->GetSnapshot();
        Request.Inventory = Bag.Revision;
        Request.Layout = Bag.Layout.Version;
    }
    Request.Resource = IsValid(Journal.Camp) ? Journal.Camp->Revision : 0;
    Request.Building = StateActor->Planet().Structures().Revision();
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    Input.Capture(Request, Pawn, Journal.Camp, PressId, Target);
    Sent = MoveTemp(Request);
    ServerAct(Sent);
    return Sent.Id;
}

void UGHJourney::ServerAct_Implementation(FGHJourneyRequest Request)
{
    if (!Session || !Session->IsBound() || GetNetMode() != NM_DedicatedServer || !Authority.IsBound()) return;
    const auto& Journal = Session->State();
    FGHReceipt Response;
    Response.Id = Request.Id;
    Response.Action = Request.Action;
    Response.DefinitionId = Request.DefinitionId;
    Response.CatalogVersion = Request.CatalogVersion;
    if (Request.Id <= Highest)
    {
        const auto* Cached = Receipts.FindByPredicate([&](const FCached& Entry){ return Entry.Request.Id == Request.Id; });
        if (Cached && Cached->Request == Request)
        {
            Response = Cached->Receipt;
            Response.bReplay = true;
        }
        else Response.Result = Cached ? EGHResult::Invalid : EGHResult::Stale;
    }
    else
    {
        Highest = Request.Id;
        Response.Result = Authority.Execute(*Session, Request);
        Response.Revision = Journal.Revision;
        if (const auto* Inventory = GetOwner()->FindComponentByClass<UGHInventoryComponent>())
        {
            const auto& Bag = Inventory->GetSnapshot();
            Response.Inventory = Bag.Revision;
            Response.Layout = Bag.Layout.Version;
        }
        if (Receipts.Num() == 32) Receipts.RemoveAt(0, 1, EAllowShrinking::No);
        Receipts.Add(FCached{Request, Response});
        GetOwner()->ForceNetUpdate();
    }
    // 回执中的业务结果可重放，动作校正始终取最新帧，不能把旧攻击重新播放一次。
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
        Response.Motion = Pawn->Actions().AuthorityFrame();
    UE_LOG(LogTemp, Display, TEXT("Journey id=%d action=%d owner=%s result=%d replay=%d revision=%d inventory=%d layout=%d order=%d encounter=%d floor=%d serial=%d definition=%d catalog=%d reqJournal=%d life=%d charge=%d motion=%d instance=%d"),
        Response.Id, int32(Response.Action), *GetOwner()->GetName(), int32(Response.Result), Response.bReplay,
        Response.Revision, Response.Inventory, Response.Layout, Journal.Order.Id, Request.Motion.Encounter,
        IsValid(Journal.Mill) ? Journal.Mill->FloorId : 0, Response.Motion.Serial, Request.DefinitionId,
        Request.CatalogVersion, Request.Journal, Request.Motion.Life, Request.Motion.ChargeId, int32(Response.Motion.Motion), Response.Motion.Instance);
    ClientReceipt(Response);
}

void UGHJourney::ClientReceipt_Implementation(FGHReceipt Receipt)
{
    Input.Resolve(Receipt, GetOwner());
    Reply = Receipt;
}
