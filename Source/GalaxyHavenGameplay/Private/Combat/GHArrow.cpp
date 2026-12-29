#include "Combat/GHArrow.h"
#include "Building/GHBuildingState.h"
#include "Combat/GHBeast.h"
#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHHomeScene.h"
#include "GameToolsSpace.h"

AGHArrow::FOnAppeared AGHArrow::Appeared;

bool GH::Archery::EnsureShot(const UWorld& World, FVector Start, FVector Direction, double Length, double Radius)
{
    const auto* Game = World.GetGameState<AGHGalaxyGameState>();
    auto* Scene = Game ? Game->Planet().Scene() : nullptr;
    return Scene && Scene->EnsureSight(Start, Start + Direction * Length, Radius);
}

static AGHBeast* TraceArrowSegment(const AGHPlanetCharacter& Shooter, const FGHTrainingEncounter* Training, FVector Start,
    FVector Direction, double Length, double Radius, double& Distance, FHitResult* Surface,
    TConstArrayView<AGHBeast*> Ignored)
{
    auto* World = Shooter.GetWorld();
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(BowSight),true,&Shooter);
    FHitResult Wall;
    const bool Blocked = World->LineTraceSingleByChannel(Wall,Start,Start + Direction*Length,ECC_Visibility,Query);
    Distance = Blocked ? FMath::Max(0.,double(Wall.Distance)-UE_KINDA_SMALL_NUMBER) : Length;
    AGHBeast* First = nullptr;
    // 兽只在客户端有外观，服务端用球体求线段的入点，避免高速箭穿过目标或薄墙。
    for (auto* Beast : TActorRange<AGHBeast>(World))
    {
        if (!Beast->Health() || Ignored.Contains(Beast) || !Beast->CanReceiveArrow(Shooter, Training)) continue;
        const FVector Center = Beast->GetActorLocation();
        const auto Hit = gametools::math::segment_sphere_entry(GH::Axes(Center-Start),GH::Axes(Direction),Distance,Radius);
        if (!Hit || *Hit >= Distance) continue;
        // 球的前缘可能从墙后探出。墙体与目标同时接触时遮挡优先。
        if (World->LineTraceTestByChannel(Start,Center,ECC_Visibility,Query)) continue;
        First = Beast;
        Distance = *Hit;
    }
    // 只有第一接触面是环境时才返回它，避免打中怪物后又在背后的墙上留下弹孔。
    if (Surface) *Surface = Blocked && !First ? Wall : FHitResult{};
    return First;
}

AGHBeast* GH::Archery::Trace(const AGHPlanetCharacter& Shooter, FVector Start,
    FVector Direction, double Length, double Radius, double& Distance)
{
    Distance = Length;
    if (!EnsureShot(*Shooter.GetWorld(), Start, Direction, Length, Radius)) return nullptr;
    return TraceArrowSegment(Shooter, nullptr, Start, Direction, Length, Radius, Distance, nullptr, {});
}

AGHBeast* GH::Archery::TraceShot(FGHArrowSource Source, const FGHTrainingEncounter& Training, FVector Start,
    FVector Direction, double Length, double Radius, double& Distance, FHitResult& Surface)
{
    const auto* Shooter = Source.Get();
    if (!Shooter || !Shooter->HasAuthority() || Shooter->GetNetMode() != NM_DedicatedServer) return nullptr;
    GH::Combat::PrepareSight(*Shooter->GetWorld());

    // 击败回调可能重置同一只兽或改变遮挡。重查完整线段，跳过本次已失效的目标。
    TArray<AGHBeast*, TInlineAllocator<2>> Ignored;
    while (Source.Get())
    {
        auto* First = TraceArrowSegment(*Shooter, &Training, Start, Direction, Length, Radius, Distance, &Surface, Ignored);
        if (!First || First->SettlePoison()) return First;
        Ignored.Add(First);
    }
    return nullptr;
}

AGHArrow::AGHArrow()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Tip")));
    bReplicates = true;
    PrimaryActorTick.bCanEverTick = true;
}

void AGHArrow::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHArrow,Origin,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Direction,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Speed,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Range,COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHArrow,Fired,COND_InitialOnly);
    DOREPLIFETIME(AGHArrow,StopAt);
}

void AGHArrow::BeginPlay()
{
    Super::BeginPlay();
    if (HasAuthority()) return;
    if (const auto* Game = GetWorld()->GetGameState())
        Travel = FMath::Clamp(float((Game->GetServerWorldTimeSeconds()-Fired)*Speed),0.f,Range);
    if (Stopped()) Travel = StopAt;
    SetActorLocationAndRotation(Origin+Direction*Travel,Direction.Rotation());
    Appeared.Broadcast(*this);
}

void AGHArrow::OnRep_Stop()
{
    if (!Stopped()) return;
    Travel = StopAt;
    SetActorLocation(Origin+Direction*Travel);
    SetActorTickEnabled(false);
}

void AGHArrow::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Stopped() || bTracing) return;
    if (!HasAuthority())
    {
        Travel = FMath::Min(Range,Travel+Speed*DeltaSeconds);
        SetActorLocation(Origin+Direction*Travel);
        return;
    }

    const float End = FMath::Min(Range,float((GetWorld()->GetTimeSeconds()-Fired)*Speed));
    if (End <= Travel) return;
    if (!Source.Get())
    {
        Destroy();
        return;
    }
    // 暂停时不更新 Travel。恢复后从上个安全位置补查整段，不能跳过途中障碍。
    if (!GH::Archery::EnsureShot(*GetWorld(), GetActorLocation(), Direction, End - Travel, Radius)) return;
    TGuardValue<bool> Tracing(bTracing, true);
    double Step = 0.;
    FHitResult Surface;
    auto* Beast = GH::Archery::TraceShot(Source,Training,GetActorLocation(),Direction,End-Travel,Radius,Step,Surface);
    if (!IsValid(this)) return;
    auto* Pawn = Source.Get();
    if (!Pawn)
    {
        Destroy();
        return;
    }
    const bool Hit = Beast || Surface.bBlockingHit;
    Travel = Hit ? Travel+float(Step) : End;
    SetActorLocation(Origin+Direction*Travel);
    if (!Hit && Travel < Range) return;

    StopAt = Travel;
    SetActorTickEnabled(false);
    ForceNetUpdate();
    SetLifeSpan(StaySeconds);
    // 移动箭体可触发同步回调，提交伤害前仍须属于发射时的遭遇。
    if (IsValid(Beast) && Source.Get() && Beast->CanReceiveArrow(*Pawn, &Training))
        Beast->RangedHit(*Pawn,GetActorLocation(),Power,ShotId,EGHImpactSource::Arrow,Direction,bFullDraw,Effect);
    else if (Effect.Kind == FGHArrowEffect::EKind::Fire && Surface.IsValidBlockingHit())
    {
        if (auto* Game = GetWorld()->GetGameState<AGHGalaxyGameState>())
            Game->Planet().Structures().Ignite(Surface, Source, Effect);
    }
}
