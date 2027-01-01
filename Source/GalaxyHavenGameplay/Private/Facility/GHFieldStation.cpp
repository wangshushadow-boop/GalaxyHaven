#include "Facility/GHFieldStation.h"
#include "Facility/GHHubStaff.h"
#include "Players/GHPlayerSession.h"
#include "Building/GHHomeBuilding.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Home/GHHomeFixtures.h"
#include "Net/UnrealNetwork.h"
#include "Production/GHProductionPlans.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHPlanetCatalog.h"
#include <gametools/resource/harvest.hpp>

void AGHFieldStation::RefreshDisplay()
{
    if (IsAreaActive() && HasActorBegunPlay()) Display.ExecuteIfBound(*this, false);
}

void AGHFieldStation::RefreshOperation()
{
    if (IsAreaActive() && HasActorBegunPlay()) Display.ExecuteIfBound(*this, true);
}

void AGHFieldStation::SetOperating(UGHPlayerSession& Session, int32 Id, bool bRunning)
{
    if (!HasAuthority()) return;
    const TWeakObjectPtr<UGHPlayerSession> Key(&Session);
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
    if (SiteId != EGHStationSite::Private)
    {
        GetWorld()->GameStateSetEvent.AddUObject(this, &ThisClass::RegisterStation);
        RegisterStation(GetWorld()->GetGameState());
    }
    // 正式公共站点不发放资源，也无需刷新库存。
    const bool bSupply = SiteId == EGHStationSite::Service && GH::Planet::Role(*GetWorld()) == EGHPlanetRole::TestHome;
    if (HasAuthority() && bSupply)
    {
        Supply.Reset(UE_ARRAY_COUNT(GH::Resource::CampSources));
        for (const auto& Source : GH::Resource::CampSources) Supply.Add(Source.Quantity(GetWorld()));
    }
    auto Bounds = LocalRegionBounds();
    for (const auto& Person : UGHHubStaff::At(*this)) Bounds += Person.Bounds();
    Presence->Watch(Bounds.TransformBy(GetActorTransform()),
        UGHRegionPresence::FChanged::CreateUObject(this, &ThisClass::OnRegionChanged));
    RefreshWorkArea();
    SetActorTickEnabled(HasAuthority() && (FloorId || bSupply));
}

void AGHFieldStation::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GameStateSetEvent.RemoveAll(this);
    // 直接拆除可能早于支撑轮询和完工计时器。只处理仍由该实例持有的工单。
    if (Reason == EEndPlayReason::Destroyed && HasAuthority() && FloorId)
    {
        GH::Home::FixtureChanged(*GetWorld());
        if (Operator.IsValid()) Operator->OnFacilityRemoved(*this);
    }
    Super::EndPlay(Reason);
}

bool AGHFieldStation::Serves(const UGHPlayerSession& Session) const
{
    if (FloorId) return Operator.Get() == &Session && Session.State().Production.Owned(*this);
    return !FacilityId && Session.State().Camp == this;
}

EGHResult AGHFieldStation::SummonBeast(AGHPlanetCharacter& Player, int32 MonsterId)
{
    if (!HasAuthority() || FloorId || FacilityId || Player.GetWorld() != GetWorld()) return EGHResult::Invalid;
    if (IsValid(Beast)) return EGHResult::Already;
    if (LastBeastEncounter == MAX_int32) return EGHResult::NotReady;
    const FGHActionEpoch Summoner(Player);
    if (!Player.IsPlayerControlled() || !Summoner.Matches(Player) || Player.Health() <= 0) return EGHResult::Stale;
    const int32 Previous = LastBeastEncounter;
    AGHTrainingBeast* Candidate = nullptr;
    const auto Status = AGHTrainingBeast::SpawnNear(Player, MonsterId, Previous + 1, Candidate);
    if (Status != EGHResult::Success) return Status;
    // 生成回调可能换控或先完成另一场召唤。只发布原角色申请的空位。
    if (!IsValid(this) || IsActorBeingDestroyed() || !IsValid(&Player) || !Summoner.Matches(Player) ||
        Player.Health() <= 0 || IsValid(Beast) || LastBeastEncounter != Previous)
    {
        Candidate->Destroy();
        return EGHResult::Stale;
    }
    Beast = Candidate;
    Candidate->OnDestroyed.AddDynamic(this, &ThisClass::OnBeastDestroyed);
    ForceNetUpdate();
    return EGHResult::Success;
}

void AGHFieldStation::OnBeastDestroyed(AActor* DestroyedBeast)
{
    if (Beast.Get() != DestroyedBeast) return;
    // 存活期间由训练兽在换种、复活时递增。替换实例后也不能复用攻击和个人奖励的遭遇号。
    LastBeastEncounter = Beast->Encounter();
    Beast = nullptr;
    ForceNetUpdate();
}

AGHFieldStation::AGHFieldStation()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
    Presence = CreateDefaultSubobject<UGHRegionPresence>(TEXT("Presence"));
    bReplicates = true;
    SetReplicateMovement(true);
    bAlwaysRelevant = true;
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickInterval = .25f;
}

void AGHFieldStation::BindOperator(UGHPlayerSession& Session, bool bProtected)
{
    if (!Session.State().Production.Owned(*this)) return;
    Operator = &Session;
    SetInUse(bProtected);
}

void AGHFieldStation::ReleaseOperator(UGHPlayerSession& Session)
{
    if (!Operator.HasSameIndexAndSerialNumber(TWeakObjectPtr<UGHPlayerSession>(&Session))) return;
    // 正式家园即使主人离线，协作者也不能拆除在制或待领工单的支撑。
    if (Session.IsBound() || GH::Planet::Role(*GetWorld()) != EGHPlanetRole::Home) SetInUse(false);
    Operator.Reset();
}

void AGHFieldStation::SetMillFloor(UGHPlayerSession& Session, int32 Id, int32 DefinitionId, TArray<int32> Supports)
{
    check(HasAuthority() && Id > 0 && DefinitionId > 0 && !FloorId && Supports.Contains(Id));
    Operator = &Session;
    FacilityId = DefinitionId;
    FloorId = Id;
    MillMembers = MoveTemp(Supports);
    MillMount = GetActorTransform();
    GH::Home::FixtureChanged(*GetWorld());
    if (HasActorBegunPlay()) RefreshWorkArea();
}

void AGHFieldStation::OnRegionChanged(EGHRegionState State)
{
    // 只切换占地与外观。服务器仍按本星球的建筑记录复核支撑，工单时间独立推进。
    if (WorkArea) WorkArea->SetCollisionEnabled(State == EGHRegionState::Deactivated ?
        ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
    Display.ExecuteIfBound(*this, false);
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
    WorkArea->SetCollisionEnabled(IsAreaActive() ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    WorkArea->SetGenerateOverlapEvents(false);
    WorkArea->RegisterComponent();
    RefreshDisplay();
}

void AGHFieldStation::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHFieldStation, SiteId, COND_InitialOnly);
    DOREPLIFETIME(AGHFieldStation, Supply);
    DOREPLIFETIME(AGHFieldStation, Revision);
    DOREPLIFETIME(AGHFieldStation, OperatingSince);
    DOREPLIFETIME(AGHFieldStation, FloorId);
    DOREPLIFETIME(AGHFieldStation, MillMembers);
    DOREPLIFETIME(AGHFieldStation, MillMount);
    DOREPLIFETIME(AGHFieldStation, FacilityId);
    DOREPLIFETIME(AGHFieldStation, bMillInUse);
    DOREPLIFETIME(AGHFieldStation, Beast);
}

static constexpr GH::Interaction::FReach StationReach{EGHParam::CampReach, 50., 95., true};

bool AGHFieldStation::InReach(const APawn& Player) const
{
    return InRange(Player) && GH::Interaction::CheckReach(Player, *this, StationReach) == EGHResult::Success;
}

static AGHFieldStation* WorkplaceStation(const FGHJournal& Journal, const FGHWorkplace& Place)
{
    return Place.Id && !Place.bLost ? Place.Station.Get() : Journal.Camp.Get();
}

AGHFieldStation* GH::Production::OrderStation(const FGHJournal& Journal, int32 PlaceId)
{
    const auto* Place = Journal.Production.Find(PlaceId);
    return Place ? WorkplaceStation(Journal, *Place) : nullptr;
}

GH::Interaction::FOption GH::Production::WorkOption(const AGHPlanetCharacter* Actor,
    const FGHJournal& Journal, TOptional<EGHAction> Requested, int32 RequiredFacility, int32 PlaceId, int32* SelectedId)
{
    using R = EGHResult;
    Interaction::FOption Option(WorkVerb(Requested.Get(EGHAction::StartRecipe)));
    if (!Actor) return Option;
    // 自动选择优先可用的私人设施，同类按距离选。服务端仅复核请求指明的工位。
    const auto& Places = Journal.Production.Places;
    for (int32 I = Places.Num() - 1; I >= 0; --I)
    {
        const int32 Id = Places[I].Id;
        if (PlaceId != INDEX_NONE && Id != PlaceId) continue;
        if (!Id && Option.Available()) break;
        const auto Action = Requested.Get(IsOrderIdle(Places[I].Order.Stage) ? EGHAction::StartRecipe : EGHAction::Collect);
        if (!Places[I].Selectable() || (Places[I].bLost && Action != EGHAction::Collect)) continue;
        auto* Station = WorkplaceStation(Journal, Places[I]);
        const bool bSelected = Option.Consider(*Actor, Station, StationReach, [&]
        {
            // 视线检查会同步加载场景，数组可能已重新分配，不能继续借用先前的工位。
            if (!Places.IsValidIndex(I) || Places[I].Id != Id || WorkplaceStation(Journal, Places[I]) != Station)
                return R::Stale;
            const auto& Place = Places[I];
            if (!Station->InRange(*Actor)) return R::TooFar;
            if (Action == EGHAction::StartRecipe)
            {
                if (!CanStartOrder(Place.Order)) return R::Busy;
                if (!Station->SupportsRecipe(RequiredFacility)) return R::Invalid;
            }
            else if (!CanCollectOrder(Place.Order.Stage)) return R::NotReady;
            if (!Station->FloorId) return R::Success;
            const auto* State = Station->GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (!State || !State->Planet().Structures().FootingsReady()) return R::NotReady;
            return Station->HasSupport() ? R::Success : R::Stale;
        });
        if (bSelected)
        {
            Option.Verb = WorkVerb(Action);
            if (SelectedId) *SelectedId = Id;
        }
        if (PlaceId != INDEX_NONE || !Places.IsValidIndex(I)) break;
    }
    return Option;
}

void AGHFieldStation::SetInUse(bool bInUse)
{
    check(HasAuthority() && FloorId);
    if (bMillInUse == bInUse) return;
    bMillInUse = bInUse;
    GH::Home::FixtureChanged(*GetWorld());
    ForceNetUpdate();
}

bool AGHFieldStation::InUse(UWorld& World, int32 Id)
{
    for (auto* Mill : TActorRange<AGHFieldStation>(&World))
        if (Mill->ProtectedSupports().Contains(Id)) return true;
    return false;
}

TSet<int32> GH::Building::ProtectedSupports(UWorld& World)
{
    TSet<int32> Ids;
    for (auto* Mill : TActorRange<AGHFieldStation>(&World))
        for (int32 Id : Mill->ProtectedSupports()) Ids.Add(Id);
    return Ids;
}

// 工单只限制主动拆改。已脱落的残件不再支撑设施，意外失稳由设施复核处理。
GH::Building::EPlacement GH::Building::CheckDismantle(UWorld& World, const FPiece& Target)
{
    return !Target.GroupId && AGHFieldStation::InUse(World, Target.Id) ? EPlacement::MillInUse : EPlacement::Ready;
}

bool AGHFieldStation::HasSupport() const
{
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !FloorId || MillMembers.IsEmpty()) return false;
    TArray<int32> Actual;
    return MillSupport(MillMount,State->Planet().Structures().Pieces(),Actual) && Actual == MillMembers;
}

void AGHFieldStation::Take(int32 Slot, int32 Amount)
{
    check(HasAuthority() && Supply.IsValidIndex(Slot));
    Supply[Slot] = Amount;
    Times[Slot] = {int64(GetWorld()->GetTimeSeconds() * 1000.),
        int64(GH::Debug::Read(GetWorld(),EGHParam::ResourceCooldownMs))};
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
        const int32 Current = Game ? Game->Planet().Structures().Revision() : 0;
        // 离线只解绑操作者。失去实体支撑时仍拆厂，在线工单由 EndPlay 统一处理。
        if (!Game || ((!CheckedRevision || Current != CheckedRevision) && !HasSupport())) Destroy();
        else CheckedRevision = Current;
        return;
    }
    if (Revision == MAX_int32) return;
    bool bChanged = false;
    for (int32 I = 0; I < Supply.Num(); ++I)
    {
        int32& Amount = Supply[I];
        if (Amount) continue;
        const auto& Time = Times[I];
        const auto Result = gametools::resource::check_respawn(Amount, GH::Resource::CampSources[I].Quantity(GetWorld()),
            Time.Last, Time.DelayMs, int64(GetWorld()->GetTimeSeconds() * 1000.));
        Amount = Result.remaining_after;
        bChanged |= Result.respawned;
    }
    if (bChanged)
    {
        ++Revision;
        ForceNetUpdate();
    }
}
