#include "Journey/GHJourney.h"
#include "Journey/GHJourneyPlans.h"
#include "Building/GHPartShape.h"
#include "Debug/GHDebug.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHStock.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include <gametools/resource/harvest.hpp>

FGHJourneyAuthority UGHJourney::Authority;

UGHJourney::UGHJourney()
{
    SetIsReplicatedByDefault(true);
}

void UGHJourney::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UGHJourney, Journal, COND_OwnerOnly);
}

int32 UGHJourney::Send(EGHAction Action, int32 PressId, AGHBeast* Target)
{
    if (Action == EGHAction::Accept) return SendQuest(GH::Quests::DefaultQuest);
    if (Action == EGHAction::Learn || Action == EGHAction::Dash)
        return SendSkill(Action, GH::Skills::DefaultDash);
    return SendIntent(Action, GH::Journey::DefaultId(Action), PressId, Target);
}

int32 UGHJourney::SendQuest(int32 QuestId)
{
    return SendIntent(EGHAction::Accept, QuestId, 0, nullptr);
}

int32 UGHJourney::SendSkill(EGHAction Action, int32 SkillId)
{
    if ((Action != EGHAction::Learn && Action != EGHAction::Dash) || SkillId <= 0) return 0;
    return SendIntent(Action, SkillId, 0, nullptr);
}

int32 UGHJourney::SendDefinition(EGHAction Action, int32 DefinitionId)
{
    if (DefinitionId <= 0 || !GH::Journey::ResolveDefinition(Action, DefinitionId, GetWorld())) return 0;
    return SendIntent(Action, DefinitionId, 0, nullptr);
}

int32 UGHJourney::SendStockCraft(uint8 Material, EGHShape Shape, int32 Count)
{
    if (GH::Stock::Index(Material,Shape) == INDEX_NONE || Count <= 0 || Count > GH::Stock::Capacity) return 0;
    return SendIntent(EGHAction::StockCraft,0,0,nullptr,Material,uint8(Shape),Count);
}

int32 UGHJourney::SendIntent(EGHAction Action, int32 DefinitionId, int32 PressId, AGHBeast* Target,
    uint8 StockMaterial, uint8 StockShape, int32 StockCount)
{
    const auto* StateActor = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!StateActor || Sent.Id == MAX_int32 || GetNetMode() != NM_Client) return 0;
    int32 CatalogVersion = 0;
    if (Action == EGHAction::Accept)
    {
        const auto& Quests = StateActor->GetQuestCatalog();
        if (!Quests.Find(DefinitionId)) return 0;
        CatalogVersion = Quests.Version;
    }
    else if (Action == EGHAction::Learn || Action == EGHAction::Dash)
    {
        const auto& Skills = StateActor->GetSkillCatalog();
        if (!Skills.Find(DefinitionId)) return 0;
        CatalogVersion = Skills.Version;
    }
    else if (DefinitionId)
    {
        const auto& Catalog = StateActor->GetJourneyCatalog();
        if (!Catalog.Find(DefinitionId)) return 0;
        CatalogVersion = Catalog.Version;
    }
    const auto* Inventory = GetOwner()->FindComponentByClass<UGHInventoryComponent>();
    const int32 NextId = Sent.Id + 1;
    // 不复用上一条请求中的目标、目录或按压编号。动作在库存未同步时仍可发送。
    Sent = {};
    Sent.Id = NextId;
    Sent.Action = Action;
    Sent.StockMaterial = StockMaterial;
    Sent.StockShape = StockShape;
    Sent.StockCount = StockCount;
    Sent.PriceVersion = GH::Journey::QuoteVersion(Action,GetWorld());
    Sent.DefinitionId = DefinitionId;
    Sent.CatalogVersion = CatalogVersion;
    Sent.Journal = Journal.Revision;
    Sent.OrderId = Journal.OrderId;
    Sent.OrderStage = Journal.Order;
    if (Inventory)
    {
        const auto& Bag = Inventory->GetSnapshot();
        Sent.Inventory = Bag.Revision;
        Sent.Layout = Bag.Layout.Version;
    }
    Sent.Resource = IsValid(Journal.Camp) ? Journal.Camp->Revision : 0;
    Sent.Building = StateActor->GetBuildRevision();
    Sent.Encounter = IsValid(Journal.Camp) && IsValid(Journal.Camp->Beast) ? Journal.Camp->Beast->Encounter() : 0;
    if (auto* Pawn = CastChecked<APlayerController>(GetOwner())->GetPawn<AGHPlanetCharacter>())
    {
        // 控制器可跨角色存在，旧角色的回执和蓄力编号不能带到新角色上。
        if (PredictingPawn.Get() != Pawn)
        {
            PredictingPawn = Pawn;
            FirstPawnRequest = Sent.Id;
            ChargeRequest = 0;
            ChargeTarget.Reset();
            ChargeEncounter = ChargeLife = 0;
        }
        if (Action == EGHAction::Dash || Action == EGHAction::Guard || Action == EGHAction::MultiHit)
        {
            Sent.Fighter = Pawn;
            if (Action != EGHAction::Dash && Sent.Encounter) Sent.TrainingTarget = Journal.Camp->Beast.Get();
            Sent.Life = Pawn->Actions().Life();
        }
        if (Action == EGHAction::Charge)
        {
            Sent.PressEntry = Pawn->Hands().HeldEntry();
            ChargeRequest = Sent.Id;
            ChargeTarget = Target;
            ChargeEncounter = Target ? Target->Encounter() : 0;
            ChargeLife = Pawn->Actions().Life();
        }
        if (Action == EGHAction::Charge || Action == EGHAction::ReleaseCharge)
        {
            Sent.Fighter = Pawn;
            Sent.WildTarget = Cast<AGHWildBeast>(ChargeTarget.Get());
            Sent.TrainingTarget = Cast<AGHTrainingBeast>(ChargeTarget.Get());
            Sent.Encounter = ChargeEncounter;
            Sent.Life = ChargeLife;
        }
        if (Action == EGHAction::ReleaseCharge || Action == EGHAction::CancelCharge)
            Sent.ChargeId = PressId ? PressId : ChargeRequest;
        Pawn->Actions().Predict(Action, Sent.Id, Sent.ChargeId, Action == EGHAction::Dash ? DefinitionId : 0);
    }
    ServerAct(Sent);
    return Sent.Id;
}

void UGHJourney::ServerAct_Implementation(FGHJourneyRequest Request)
{
    if (GetNetMode() != NM_DedicatedServer || !Authority.IsBound()) return;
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
        Response.Revision, Response.Inventory, Response.Layout, Journal.OrderId, Request.Encounter,
        IsValid(Journal.Mill) ? Journal.Mill->FloorId : 0, Response.Motion.Serial, Request.DefinitionId,
        Request.CatalogVersion, Request.Journal, Request.Life, Request.ChargeId, int32(Response.Motion.Motion), Response.Motion.Instance);
    ClientReceipt(Response);
}

void UGHJourney::ClientReceipt_Implementation(FGHReceipt Receipt)
{
    if (Receipt.Id >= FirstPawnRequest && PredictingPawn.IsValid() && PredictingPawn->GetController() == GetOwner())
        PredictingPawn->Actions().Resolve(Receipt.Id, Receipt.Motion);
    Reply = Receipt;
}

void UGHJourney::RefreshLoot(FGHJournal& State) const
{
    // 队列只留在专服，拥有者只收下一份可领结果。领取不再访问当前掉落表。
    const FDrop* Head = Drops.IsEmpty() ? nullptr : &Drops[0];
    State.PendingLoot = Drops.Num();
    State.LootMaterial = Head ? Head->Material : INDEX_NONE;
    State.LootAmount = Head ? Head->Amount : 0;
    State.LootTableId = Head ? Head->TableId : 0;
    State.LootVersion = Head ? Head->TableVersion : 0;
}

void UGHJourney::SetOperating(bool bRunning)
{
    auto* Station = bAtMill ? Journal.Mill.Get() : Journal.Camp.Get();
    if (IsValid(Station)) Station->SetOperating(*this, bRunning);
}

void UGHJourney::EndPlay(const EEndPlayReason::Type Reason)
{
    if (GetOwner()->HasAuthority() && Journal.Order == EGHOrder::Running)
    {
        GetWorld()->GetTimerManager().ClearTimer(OrderTimer);
        SetOperating(false);
    }
    Super::EndPlay(Reason);
}

void UGHJourney::FinishOrder()
{
    if (Journal.Order != EGHOrder::Running || Journal.Revision == MAX_int32) return;
    // 计时器可能比设施下一次轮询更早触发，完工前再查一次支撑。
    if (bAtMill && (!IsValid(Journal.Mill) || !Journal.Mill->HasSupport()))
    {
        MillLost();
        return;
    }
    SetOperating(false);
    Journal.Order = EGHOrder::Ready;
    ++Journal.Revision;
    UE_LOG(LogTemp, Display, TEXT("Journey ready owner=%s order=%d revision=%d definition=%d"),
        *GetOwner()->GetName(), Journal.OrderId, Journal.Revision, Journal.OrderDefinitionId);
    GetOwner()->ForceNetUpdate();
}

void UGHJourney::MillLost()
{
    if (bAtMill && Journal.Order == EGHOrder::Running)
    {
        GetWorld()->GetTimerManager().ClearTimer(OrderTimer);
        SetOperating(false);
        Journal.Order = EGHOrder::Refund;
    }
    Journal.Mill = nullptr;
    bAtMill = false;
    if (Journal.Revision < MAX_int32) ++Journal.Revision;
    Journal.FacilityChanged = Journal.Revision;
    GetOwner()->ForceNetUpdate();
}

AGHFieldStation::FOnDisplay AGHFieldStation::Display;

void AGHFieldStation::RefreshDisplay()
{
    if (GetNetMode() == NM_Client && HasActorBegunPlay()) Display.Broadcast(*this, false);
}

void AGHFieldStation::RefreshOperation()
{
    if (GetNetMode() == NM_Client && HasActorBegunPlay()) Display.Broadcast(*this, true);
}

void AGHFieldStation::SetOperating(UGHJourney& Session, bool bRunning)
{
    if (!HasAuthority()) return;
    const TWeakObjectPtr<UGHJourney> Key(&Session);
    const int32 Id = Session.Journal.OrderId;
    if (bRunning)
        ActiveOrders.Add(Key, Id);
    else if (ActiveOrders.FindRef(Key) == Id)
        ActiveOrders.Remove(Key);
    // 同一台机器可服务多人。中间工单加入或退出都不重启循环，也不改采集版本。
    if (IsOperating() == !ActiveOrders.IsEmpty()) return;
    OperatingSince = ActiveOrders.IsEmpty() ? -1. : GetWorld()->GetTimeSeconds();
    ForceNetUpdate();
}

void AGHFieldStation::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority())
    {
        Wood = int32(GH::Debug::Read(GetWorld(),EGHParam::WoodYield));
        Metal = int32(GH::Debug::Read(GetWorld(),EGHParam::MetalYield));
    }
    RefreshDisplay();
    if (!HasAuthority()) SetActorTickEnabled(false);
}

AGHFieldStation::AGHFieldStation()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
    bReplicates = true;
    SetReplicateMovement(true);
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = .25f;
}

void AGHFieldStation::SetMillFloor(int32 Id, int32 DefinitionId, TArray<int32> Supports)
{
    check(HasAuthority() && Id > 0 && DefinitionId > 0 && !FloorId);
    FacilityId = DefinitionId;
    FloorId = Id;
    MillMembers = MoveTemp(Supports);
    MillMount = GetActorTransform();
    RefreshWorkArea();
}

void AGHFieldStation::RefreshWorkArea()
{
    if (!FloorId || WorkArea) return;
    // 工单设备只保留施工空间，不阻挡角色移动、选中支撑或绞盘视线。
    WorkArea = NewObject<UBoxComponent>(this);
    WorkArea->SetupAttachment(GetRootComponent());
    WorkArea->SetRelativeLocation(FVector(0,0,WorkHeight));
    WorkArea->InitBoxExtent(WorkExtent());
    WorkArea->SetCollisionObjectType(ECC_WorldDynamic);
    WorkArea->SetCollisionResponseToAllChannels(ECR_Ignore);
    WorkArea->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
    WorkArea->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    WorkArea->SetGenerateOverlapEvents(false);
    WorkArea->RegisterComponent();
}

void AGHFieldStation::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGHFieldStation, Wood);
    DOREPLIFETIME(AGHFieldStation, Metal);
    DOREPLIFETIME(AGHFieldStation, Revision);
    DOREPLIFETIME(AGHFieldStation, OperatingSince);
    DOREPLIFETIME(AGHFieldStation, FloorId);
    DOREPLIFETIME(AGHFieldStation, MillMembers);
    DOREPLIFETIME(AGHFieldStation, MillMount);
    DOREPLIFETIME(AGHFieldStation, FacilityId);
    DOREPLIFETIME(AGHFieldStation, bMillInUse);
    DOREPLIFETIME(AGHFieldStation, Beast);
}

bool AGHFieldStation::InReach(const APawn& Player) const
{
    const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
    const FVector Target = GetActorLocation() + GetActorUpVector() * 95;
    return FVector::DistSquared(Eye, Target) <= FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::CampReach)) &&
        !GetWorld()->LineTraceTestByChannel(Eye, Target, ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(JourneyReach), true, &Player));
}

bool AGHFieldStation::InUse(UWorld& World, int32 Id)
{
    for (auto* Mill : TActorRange<AGHFieldStation>(&World))
        if (Mill->bMillInUse && Mill->MillMembers.Contains(Id)) return true;
    return false;
}

bool AGHFieldStation::HasSupport() const
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !FloorId || MillMembers.IsEmpty()) return false;
    TArray<int32> Actual;
    return MillSupport(MillMount,State->GetHomePieces(),Actual) && Actual == MillMembers;
}

void AGHFieldStation::Take(bool bWood, int32 Remaining)
{
    (bWood ? Wood : Metal) = Remaining;
    (bWood ? LastWood : LastMetal) = int64(GetWorld()->GetTimeSeconds() * 1000.);
    (bWood ? WoodDelayMs : MetalDelayMs) = int64(GH::Debug::Read(GetWorld(),EGHParam::ResourceCooldownMs));
    ++Revision;
    ForceNetUpdate();
}

void AGHFieldStation::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!HasAuthority()) return;
    if (FloorId)
    {
        const auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>();
        const int32 Current = Game ? Game->GetBuildRevision() : 0;
        if (!Operator.IsValid() || !Game || ((!CheckedRevision || Current != CheckedRevision) && !HasSupport()))
        {
            if (Operator.IsValid() && Operator->Journal.Mill == this) Operator->MillLost();
            Destroy();
        }
        else CheckedRevision = Current;
        return;
    }
    if ((Wood && Metal) || Revision == MAX_int32) return;
    const int64 Now = int64(GetWorld()->GetTimeSeconds() * 1000.);
    using gametools::resource::check_respawn;
    const auto Tree = check_respawn(Wood, FMath::Max(Wood,int32(GH::Debug::Read(GetWorld(),EGHParam::WoodYield))),
        LastWood, WoodDelayMs, Now);
    const auto Vein = check_respawn(Metal, FMath::Max(Metal,int32(GH::Debug::Read(GetWorld(),EGHParam::MetalYield))),
        LastMetal, MetalDelayMs, Now);
    if (Tree.respawned || Vein.respawned)
    {
        Wood = Tree.remaining_after;
        Metal = Vein.remaining_after;
        ++Revision;
        ForceNetUpdate();
    }
}
