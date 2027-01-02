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

void UGHJourney::ResetClientRequests()
{
    DiscardThrough = Sent.Id;
    Input = {};
}

int32 UGHJourney::Send(EGHAction Action, int32 PressId, AActor* Target)
{
    FGHJourneyRequest Request;
    if (Action == EGHAction::Wear || Action == EGHAction::Remove) return 0;
    Request.Action = Action;
    if (Action == EGHAction::Collect) Request.PlaceId = INDEX_NONE;
    return Submit(Request, PressId, Target);
}

int32 UGHJourney::SendDefinition(EGHAction Action, int32 DefinitionId)
{
    if (DefinitionId <= 0) return 0;
    FGHJourneyRequest Request;
    Request.Action = Action;
    Request.DefinitionId = DefinitionId;
    if (Action == EGHAction::StartRecipe) Request.PlaceId = INDEX_NONE;
    return Submit(Request);
}

int32 UGHJourney::SendWork(int32 PlaceId, int32 RecipeId)
{
    if (PlaceId < 0 || RecipeId < 0) return 0;
    FGHJourneyRequest Request;
    Request.Action = RecipeId ? EGHAction::StartRecipe : EGHAction::Collect;
    Request.DefinitionId = RecipeId;
    Request.PlaceId = PlaceId;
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

int32 UGHJourney::Submit(FGHJourneyRequest Request, int32 PressId, AActor* Target)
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
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    if (!IsValid(Pawn) || !Pawn->CanSendInput()) return 0;
    if (Action == EGHAction::StartRecipe || Action == EGHAction::Collect)
    {
        if (Request.PlaceId == INDEX_NONE)
        {
            Request.PlaceId = 0;
            GH::Production::WorkOption(Pawn, Journal, Action, Selection.Line ? Selection.Line->FacilityId : 0,
                INDEX_NONE, &Request.PlaceId);
        }
        const auto* Place = Journal.Production.Find(Request.PlaceId);
        if (!Place) return 0;
        Request.OrderId = Place->Order.Id;
        Request.OrderStage = Place->Order.Stage;
    }
    if (Inventory)
    {
        const auto& Bag = Inventory->GetSnapshot();
        Request.Inventory = Bag.Revision;
        Request.Layout = Bag.Layout.Version;
    }
    Request.Resource = IsValid(Journal.Camp) ? Journal.Camp->Revision : 0;
    Request.Building = StateActor->Planet().Structures().Revision();
    Input.Capture(Request, *Pawn, PressId, Target);
    Sent = MoveTemp(Request);
    ServerAct(Sent);
    return Sent.Id;
}

void UGHJourney::ServerAct_Implementation(FGHJourneyRequest Request)
{
    if (!Session || !Session->IsBound() || GetNetMode() != NM_DedicatedServer || !Authority.IsBound())
    {
        // 已绑定客户端在等回执。这些路径无法裁决，仍回失败，避免界面一直停在等待确认。
        if (Request.Id > 0)
        {
            if (Session) Respond(Request, EGHResult::Invalid);
            else
            {
                FGHReceipt Response;
                Response.Id = Request.Id;
                Response.Action = Request.Action;
                Response.DefinitionId = Request.DefinitionId;
                Response.CatalogVersion = Request.CatalogVersion;
                Response.Result = EGHResult::Invalid;
                if (auto* PC = Cast<APlayerController>(GetOwner()))
                    if (auto* Pawn = PC->GetPawn<AGHPlanetCharacter>())
                        Response.Motion = Pawn->Actions().AuthorityFrame();
                ClientReceipt(Response);
            }
        }
        return;
    }
    // 请求号随控制器单调递增。重新绑定会话后，旧号仍过期，旧回执不再可读。
    if (Binding != Session->BindingId())
    {
        Binding = Session->BindingId();
        Receipts.Reset();
        PendingWork = {};
    }
    if (Request.Id <= Highest)
    {
        // 等待中的同一请求沿用原回执。不同内容仍交给去重逻辑拒绝。
        if (PendingWork.Id && PendingWork == Request) return;
        return Respond(Request, {});
    }
    Highest = Request.Id;
    const auto Result = Authority.Execute(*this, Request);
    if (Result) Respond(Request, Result);
    else if (!HasPendingWork(Request.Id)) Respond(Request, EGHResult::Invalid);
}

bool UGHJourney::DeferWork(const FGHJourneyRequest& Request)
{
    if (HasPendingWork() || Request.Id <= 0 || Request.Id != Highest || Request.Action != EGHAction::StartRecipe ||
        GetNetMode() != NM_DedicatedServer || !BoundSession()) return false;
    PendingWork = Request;
    return true;
}

void UGHJourney::PublishWorkReceipt(int32 Id, EGHResult Result)
{
    if (!HasPendingWork(Id)) return;
    const auto Request = PendingWork;
    PendingWork = {};
    Respond(Request, Result);
}

void UGHJourney::Respond(const FGHJourneyRequest& Request, TOptional<EGHResult> Result)
{
    const auto& Journal = Session->State();
    FGHReceipt Response;
    Response.Id = Request.Id;
    Response.Action = Request.Action;
    Response.DefinitionId = Request.DefinitionId;
    Response.CatalogVersion = Request.CatalogVersion;
    if (!Result)
    {
        const auto* Cached = Receipts.FindByPredicate([&](const FCached& Entry){ return Entry.Request.Id == Request.Id; });
        if (Cached && Cached->Request == Request)
        {
            Response = Cached->Receipt;
            Response.bReplay = true;
        }
        else Response.Result = Cached || (PendingWork.Id && PendingWork.Id == Request.Id) ? EGHResult::Invalid : EGHResult::Stale;
    }
    else
    {
        Response.Result = *Result;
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
    const auto* Place = Request.Action == EGHAction::StartRecipe || Request.Action == EGHAction::Collect ?
        Journal.Production.Find(Request.PlaceId) : &Journal.Production.Places.Last();
    UE_LOG(LogTemp, Display, TEXT("Journey id=%d action=%d owner=%s result=%d replay=%d revision=%d inventory=%d layout=%d order=%d encounter=%d floor=%d serial=%d definition=%d catalog=%d reqJournal=%d life=%d charge=%d motion=%d instance=%d place=%d"),
        Response.Id, int32(Response.Action), *GetOwner()->GetName(), int32(Response.Result), Response.bReplay,
        Response.Revision, Response.Inventory, Response.Layout, Place ? Place->Order.Id : 0, Request.Motion.Encounter,
        Place && IsValid(Place->Station) ? Place->Station->FloorId : 0, Response.Motion.Serial, Request.DefinitionId,
        Request.CatalogVersion, Request.Journal, Request.Motion.Life, Request.Motion.ChargeId, int32(Response.Motion.Motion), Response.Motion.Instance,
        Place ? Place->Id : INDEX_NONE);
    ClientReceipt(Response);
}

void UGHJourney::ClientReceipt_Implementation(FGHReceipt Receipt)
{
    if (Receipt.Id <= DiscardThrough) return;
    Input.Resolve(Receipt, GetOwner());
    // 预测按请求号独立收尾。晚到的代工不能覆盖更新的业务回执，同号允许重放。
    if (Receipt.Id >= Reply.Id) Reply = Receipt;
}
