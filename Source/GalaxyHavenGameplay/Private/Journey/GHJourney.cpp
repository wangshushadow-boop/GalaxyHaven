#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHStock.h"
#include "Net/UnrealNetwork.h"

FGHJourneyAuthority UGHJourney::Authority;

UGHJourney::UGHJourney()
{
    SetIsReplicatedByDefault(true);
}

void UGHJourney::RestorePlayer(FGHPlayerJourney&& Saved)
{
    if (bBound || !GetOwner()->HasAuthority()) return;
    Journal = MoveTemp(Saved.Journal);
    Rewards = MoveTemp(Saved.Rewards);
    Rewards.Refresh(Journal.Loot);
    Journal.Camp = Saved.Camp.Get();
    Journal.Mill = Saved.Mill.Get();
    // 弱引用失效表示离线时失厂。已交付、待领取和营地工单各自保持原状态。
    if (!Saved.Mill.IsExplicitlyNull() && (!Journal.Mill || !Journal.Mill->HasSupport()))
        Production.MillLost(*this);
    Production.Commit(*this, Saved.RemainingSeconds);
    bBound = true;
}

void UGHJourney::ReleasePlayer(FGHPlayerJourney& Out)
{
    if (!bBound) return;
    bBound = false;
    Out.RemainingSeconds = Production.Stop(*this);
    Out.Camp = Journal.Camp.Get();
    Out.Mill = Journal.Mill.Get();
    Journal.Camp = Journal.Mill = nullptr;
    Journal.Loot = {};
    Journal.Order.EndTime = 0.;
    Out.Journal = MoveTemp(Journal);
    Out.Rewards = MoveTemp(Rewards);
    Journal = {};
    Rewards = {};
    Receipts.Reset();
    Highest = 0;
    GuardReceipt = {};
}

void UGHJourney::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHJourney, Journal, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UGHJourney, GuardReceipt, COND_OwnerOnly);
}

void UGHJourney::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()->HasAuthority()) Production.Stop(*this);
    Super::EndPlay(Reason);
}

int32 UGHJourney::Send(EGHAction Action, int32 PressId, AGHBeast* Target)
{
    FGHJourneyRequest Request;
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
    Request.PriceVersion = GH::Journey::QuoteVersion(Action, GetWorld(), Selection.Version);
    Request.CatalogVersion = Selection.Version;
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
    Request.Building = StateActor->Structures().Revision();
    auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>();
    Input.Capture(Request, Pawn, Journal.Camp, PressId, Target);
    Sent = MoveTemp(Request);
    ServerAct(Sent);
    return Sent.Id;
}

int32 UGHJourney::BeginSwordGuard(AGHPlanetCharacter& Fighter)
{
    if (GetNetMode() != NM_Client || Fighter.GetController() != GetOwner()) return 0;
    GuardSequence = FMath::Max(GuardSequence, GuardReceipt.Press);
    if (GuardSequence == MAX_int32) return 0;
    ServerSwordGuard(&Fighter, true, ++GuardSequence, Fighter.Actions().Life(), Fighter.Hands().HeldEntry());
    return GuardSequence;
}

void UGHJourney::EndSwordGuard(AGHPlanetCharacter& Fighter, int32 Press, int32 Life, uint8 Entry)
{
    if (Press > 0 && Press == GuardSequence)
        ServerSwordGuard(&Fighter, false, Press, Life, Entry);
}

void UGHJourney::ServerSwordGuard_Implementation(AGHPlanetCharacter* Fighter, bool bRaised, int32 Press,
    int32 ExpectedLife, uint8 Entry)
{
    if (!bBound || GetNetMode() != NM_DedicatedServer || Press <= 0) return;
    const bool bCurrent = IsValid(Fighter) && CastChecked<APlayerController>(GetOwner())->GetPawn() == Fighter &&
        Fighter->Hands().HeldEntry() == Entry;
    if (!bRaised)
    {
        if (bCurrent && GuardReceipt.Press == Press && GuardReceipt.Serial)
            Fighter->Actions().SetSwordGuard(false, ExpectedLife);
        return;
    }
    if (Press <= GuardReceipt.Press) return;
    GuardReceipt.Press = Press;
    GuardReceipt.Serial = 0;
    if (bCurrent)
    {
        auto& Moves = Fighter->Actions();
        const int32 Before = Moves.AuthorityFrame().Serial;
        Moves.SetSwordGuard(true, ExpectedLife);
        // 排队与立即举剑都会发布新帧。拒绝不改变动作，也要让本人结束等待。
        if (Moves.AuthorityFrame().Serial > Before) GuardReceipt.Serial = Moves.AuthorityFrame().Serial;
    }
    GetOwner()->ForceNetUpdate();
}

void UGHJourney::ServerAct_Implementation(FGHJourneyRequest Request)
{
    if (!bBound || GetNetMode() != NM_DedicatedServer || !Authority.IsBound()) return;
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
        Response.Result = Authority.Execute(*this, Request);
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

bool FGHJournal::CanAdvance(TOptional<EGHAction> Action) const
{
    // 当前操作占一个版本。为完工、领取和可能的失厂各留一次写入，其他操作不能占用。
    const bool bRunning = Action == EGHAction::StartRecipe || Order.Stage == EGHOrder::Running;
    const bool bPending = Action != EGHAction::Collect && (bRunning || GH::Journey::CanCollectOrder(Order.Stage));
    const int32 Reserved = int32(bRunning) + int32(bPending) + int32(Mill != nullptr || Action == EGHAction::BuildMill);
    return Revision < MAX_int32 - Reserved;
}
