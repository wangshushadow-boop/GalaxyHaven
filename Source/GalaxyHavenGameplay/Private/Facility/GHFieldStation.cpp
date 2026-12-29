#include "Facility/GHFieldStation.h"
#include "Players/GHPlayerSession.h"
#include "Building/GHHomeBuilding.h"
#include "Combat/GHTrainingBeast.h"
#include "Components/BoxComponent.h"
#include "Debug/GHDebug.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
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
    if (HasAuthority())
    {
        Wood = int32(GH::Debug::Read(GetWorld(),EGHParam::WoodYield));
        Metal = int32(GH::Debug::Read(GetWorld(),EGHParam::MetalYield));
    }
    Presence->Watch(LocalRegionBounds().TransformBy(GetActorTransform()),
        UGHRegionPresence::FChanged::CreateUObject(this, &ThisClass::OnRegionChanged));
    if (!HasAuthority()) SetActorTickEnabled(false);
}

void AGHFieldStation::EndPlay(const EEndPlayReason::Type Reason)
{
    // 直接拆除可能早于支撑轮询和完工计时器。只处理仍由该实例持有的工单。
    if (Reason == EEndPlayReason::Destroyed && HasAuthority() && Operator.IsValid())
        Operator->OnFacilityRemoved(*this);
    Super::EndPlay(Reason);
}

bool AGHFieldStation::Serves(const UGHPlayerSession& Session) const
{
    if (FloorId) return Operator.Get() == &Session && Session.State().Mill == this;
    return !FacilityId && Session.State().Camp == this;
}

EGHResult AGHFieldStation::SummonBeast(AGHPlanetCharacter& Player, int32 MonsterId)
{
    if (!HasAuthority() || FloorId || FacilityId || Player.GetWorld() != GetWorld()) return EGHResult::Invalid;
    if (IsValid(Beast)) return EGHResult::Already;
    if (LastBeastEncounter == MAX_int32) return EGHResult::NotReady;
    AGHTrainingBeast* Candidate = nullptr;
    const auto Status = AGHTrainingBeast::SpawnNear(Player, MonsterId, LastBeastEncounter + 1, Candidate);
    if (Status != EGHResult::Success) return Status;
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
    if (Session.State().Mill != this) return;
    Operator = &Session;
    SetInUse(bProtected);
}

void AGHFieldStation::ReleaseOperator(UGHPlayerSession& Session)
{
    if (!Operator.HasSameIndexAndSerialNumber(TWeakObjectPtr<UGHPlayerSession>(&Session))) return;
    SetInUse(false);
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
    RefreshWorkArea();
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
    if (Player.GetWorld() != GetWorld()) return false;
    const FVector Eye = Player.GetActorLocation() + Player.GetActorUpVector() * 50;
    const FVector Target = GetActorLocation() + GetActorUpVector() * 95;
    if (FVector::DistSquared(Eye, Target) > FMath::Square(GH::Debug::Read(GetWorld(),EGHParam::CampReach))) return false;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr;
        !Scene || !Scene->IsReady() || !Scene->EnsureArea(FBox(ForceInit) + Eye + Target + GetActorLocation(), 1.)) return false;
    if (!IsAreaActive()) return false;
    return !GetWorld()->LineTraceTestByChannel(Eye, Target, ECC_Visibility,
        FCollisionQueryParams(SCENE_QUERY_STAT(JourneyReach), true, &Player));
}

EGHResult AGHFieldStation::CheckWorkAccess(const APawn& Player) const
{
    if (!InReach(Player)) return EGHResult::TooFar;
    if (!FloorId) return EGHResult::Success;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->Planet().Structures().FootingsReady()) return EGHResult::NotReady;
    return HasSupport() ? EGHResult::Success : EGHResult::Stale;
}

void AGHFieldStation::SetInUse(bool bInUse)
{
    check(HasAuthority() && FloorId);
    bMillInUse = bInUse;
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
        const int32 Current = Game ? Game->Planet().Structures().Revision() : 0;
        // 离线只解绑操作者。失去实体支撑时仍拆厂，在线工单由 EndPlay 统一处理。
        if (!Game || ((!CheckedRevision || Current != CheckedRevision) && !HasSupport())) Destroy();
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
