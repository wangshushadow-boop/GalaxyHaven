#include "Building/GHBuildingDebris.h"
#include "Debug/GHDebug.h"
#include "Building/GHBuildingImpact.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"

AGHBuildingDebris::AGHBuildingDebris()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(MovingHz);
    SetMinNetUpdateFrequency(SleepingHz);
    auto* Body = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("DebrisShape"));
    SetRootComponent(Body);
    Body->bUseAsyncCooking = false;
    Body->SetMobility(EComponentMobility::Movable);
    Body->SetCollisionObjectType(ECC_PhysicsBody);
    Body->SetCollisionResponseToAllChannels(ECR_Block);
    // 初始没有任何碰撞形状。UE 首包会在属性通知前同步模拟开关，先声明刚体的碰撞模式。
    Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Body->SetGenerateOverlapEvents(false);
    Body->OnComponentHit.AddDynamic(this,&AGHBuildingDebris::OnDebrisHit);
    Body->SetEnableGravity(false);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHBuildingDebris::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHBuildingDebris, Release, COND_InitialOnly);
}

void AGHBuildingDebris::Prepare(const GH::Building::FPiece& Root, int32 Count, bool bFromFire)
{
    Release.GroupId = Root.Id;
    Release.MemberCount = Count;
    Release.TerrainRevision = GetWorld()->GetGameState<AGHGalaxyGameState>()->Home().Revision();
    Release.bFromFire = bFromFire;
    SetActorTransform(Root.Pose());
}

void AGHBuildingDebris::OnRep_Release()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Home().Scene() : nullptr; Scene && Scene->IsReady())
        Reconcile(*Scene);
}

void AGHBuildingDebris::OnRep_ReplicatedMovement()
{
    if (!bActive) return;
    if (Motion.Held && GetReplicatedMovement().bRepPhysics) return;
    Motion.Held.Reset();
    SyncReplicatedPhysicsSimulation();
    Super::OnRep_ReplicatedMovement();
}

void AGHBuildingDebris::Reconcile(AGHHomeScene& Scene)
{
    if (Release.MemberCount <= 0 || !Scene.State.IsValid()) return;
    // 地形增量可能晚于刚体到达，防止新残件被已经挖掉的旧地面弹开。
    if (!bActive && Scene.State->Home().Revision() < Release.TerrainRevision) return;
    const auto& Pieces = Scene.State->Structures().Pieces();
    const int32 GroupId = GetGroupId();
    const auto Indices = Scene.State->Structures().DebrisMembers(GroupId);
    auto& Body = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    // 组只会拆小，不会追加成员。二次断裂可能保留原组号，必须同时匹配成员数。
    if (Indices.Num() != Release.MemberCount || Pieces[Indices[0]].Id != GroupId)
    {
        if (bActive)
        {
            bActive = false;
            Motion.Held.Reset();
            if (Scene.FindDebris(GroupId) == this) Scene.Debris.Remove(GroupId);
            Body.SetSimulatePhysics(false);
            Body.SetCollisionEnabled(ECollisionEnabled::NoCollision);
            SetActorHiddenInGame(true);
        }
        return;
    }

    bool bReshape = false;
    if (Members.IsEmpty())
    {
        // 两端都按释放前的构件坐标重建，运动中的刚体姿态由引擎单独同步。
        const auto Origin = Pieces[Indices[0]].Pose();
        Members.Reserve(Indices.Num());
        for (int32 Index : Indices)
        {
            const auto& Part = Pieces[Index];
            Members.Add(FGHDebrisMember{Part, Part.Id, Part.Pose().GetRelativeTransform(Origin)});
        }
    }
    else
    {
        for (int32 I = 0; I < Members.Num(); ++I)
        {
            const auto& Drill = Pieces[Indices[I]].Drill;
            if (Members[I].Drill == Drill) continue;
            Members[I].Drill = Drill;
            bReshape = true;
        }
    }
    if (!bActive && !HasAuthority())
    {
        const auto Pose = GH::Planet::PendingPose(*this);
        bool bComplete = true;
        for (const auto& Member : Members)
        {
            const auto Bounds = Member.StockBounds().TransformBy(Member.Relative * Pose);
            if (!Scene.EnsureArea(Bounds, GH::Planet::ContactMarginCm)) bComplete = false;
        }
        if (!bComplete) return;
        SetActorTransform(Pose, false, nullptr, ETeleportType::TeleportPhysics);
    }
    Scene.Debris.Add(GroupId, this);
    if (bActive && !bReshape) return;

    double Mass = 0;
    FKAggregateGeom Collision;
    for (const auto& Member : Members)
    {
        for (int32 I = 0; I < Member.BoxCount(); ++I)
        {
            const FBox Shape = Member.LocalBox(I);
            const FVector Size = Shape.GetExtent() * 2;
            auto& Box = Collision.BoxElems.AddDefaulted_GetRef();
            Box.Center = Member.Relative.TransformPosition(Shape.GetCenter());
            Box.Rotation = Member.Relative.Rotator();
            Box.X = Size.X;
            Box.Y = Size.Y;
            Box.Z = Size.Z;
        }
        Mass += Member.MassKg();
    }
    const auto Velocity = bActive ? Motion.Read(Body) : GH::Planet::FRigidVelocity{};
    // 两端保留落地和自身断裂，但不向其他残件或岩块传递冲量。
    if (FromFire()) Body.SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);
    Body.SetSimpleCollisionShapes(Collision, true);
    Body.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    SetActorHiddenInGame(false);
    Body.SetMassOverrideInKg(NAME_None, Mass);
    Body.SetMaxDepenetrationVelocity(NAME_None, 150);
    Body.SetSimulatePhysics(!Motion.Held);
    Body.SetUseCCD(true);
    Body.SetNotifyRigidBodyCollision(HasAuthority() && Members.Num() > 1);
    if (bActive && HasAuthority() && !Motion.Held)
    {
        Body.SetPhysicsLinearVelocity(Velocity.Linear);
        Body.SetPhysicsAngularVelocityInRadians(Velocity.Angular);
    }
    bActive = true;
    if (HasAuthority())
    {
        if (!Motion.Held) Body.WakeAllRigidBodies();
    }
    else OnRep_ReplicatedMovement();
    Scene.OnDebrisAdded.Broadcast(*this);
    UE_LOG(LogTemp, Display, TEXT("GalaxyHaven debris active group=%d boxes=%d mass=%.1f collision=%d sim=%d pose=%s"),
        GroupId, Collision.BoxElems.Num(), Mass, Body.IsCollisionEnabled(), Body.IsSimulatingPhysics(), *GetActorLocation().ToString());
}

void AGHBuildingDebris::OnDebrisHit(UPrimitiveComponent* Body, AActor*, UPrimitiveComponent*,
    FVector NormalImpulse, const FHitResult& Hit)
{
    if (!HasAuthority() || !bActive || Members.Num() < 2 || Hit.ImpactPoint.ContainsNaN()) return;
    const double Mass = Body->GetMass();
    if (Mass <= 0.) return;
    const double Speed = NormalImpulse.Size()/Mass;
    const auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !FMath::IsFinite(Speed) || Speed < GH::Debug::Read(GetWorld(), EGHParam::ImpactSpeed) || Speed <= PendingSpeed) return;
    // 回调期间不增删物理对象，保留本步最强冲击及其相对刚体的命中点。
    PendingSpeed = Speed;
    PendingPoint = GetActorTransform().InverseTransformPosition(Hit.ImpactPoint);
}

void AGHBuildingDebris::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bActive)
    {
        if (!HasAuthority()) OnRep_Release();
        return;
    }
    if (PendingSpeed > 0.)
    {
        const double Speed = PendingSpeed;
        PendingSpeed = 0.;
        auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (State && State->Structures().SplitDebris(*this, Speed, PendingPoint)) return;
    }
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    // 客户端按相同球形重力模拟，专服在睡眠和唤醒的切换帧立即同步根刚体。
    const bool bAwake = Motion.PrepareStep(*Body, DeltaSeconds);
    if (HasAuthority())
    {
        const float Frequency = bAwake ? MovingHz : SleepingHz;
        if (GetNetUpdateFrequency() != Frequency)
        {
            SetNetUpdateFrequency(Frequency);
            ForceNetUpdate();
        }
    }
    if (!bAwake) return;
    const FVector Down = (GH::Planet::HomeCenter - Body->GetCenterOfMass()).GetSafeNormal();
    Body->AddForce(Down * FMath::Abs(GetWorld()->GetGravityZ()), NAME_None, true);
}

void AGHBuildingDebris::EndPlay(const EEndPlayReason::Type Reason)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Home().Scene() : nullptr; Scene && Scene->FindDebris(GetGroupId()) == this)
        Scene->Debris.Remove(GetGroupId());
    bActive = false;
    Super::EndPlay(Reason);
}

void AGHBuildingDebris::InheritMotion(FVector Center, FVector Velocity, FVector Spin)
{
    // 保留旧刚体在新质心处的速度。碰撞冲量已由物理引擎施加过一次。
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    Body->SetPhysicsLinearVelocity(Velocity + Spin.Cross(Body->GetCenterOfMass() - Center));
    Body->SetPhysicsAngularVelocityInRadians(Spin);
}

void AGHBuildingDebris::ApplyReleaseImpulse(const TArray<GH::Building::FPiece>& Parts,
    TConstArrayView<GH::Building::FImpact> Impacts, const FVector* BlastCenter)
{
    if (!BlastCenter && Impacts.IsEmpty()) return;
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    const double Mass = Body->GetMass();
    const double MaxSpeed = GH::Debug::Read(GetWorld(), EGHParam::MaxImpulseSpeed);
    if (MaxSpeed <= 0 || !FMath::IsFinite(MaxSpeed)) return;
    FVector Total = FVector::ZeroVector;
    if (BlastCenter)
    {
        const double Speed = GH::Debug::Read(GetWorld(), EGHParam::BlastSpeed);
        Total = (Body->GetCenterOfMass() - *BlastCenter).GetSafeNormal() * (Mass * FMath::Max(0., Speed));
    }
    for (const auto& Hit : Impacts)
        if (Parts[Hit.Index].GroupId == GetGroupId()) Total += Hit.Impulse;
    if (Total.ContainsNaN()) return;
    const FVector Applied = Total.GetClampedToMaxSize(Mass * MaxSpeed);
    Body->AddImpulse(Applied);
#if WITH_DEV_AUTOMATION_TESTS
    if (FParse::Param(FCommandLine::Get(), TEXT("GHTraceBuildSync")))
        UE_LOG(LogTemp, Display, TEXT("GalaxyHaven release group=%d impulse=%.1f applied=%.1f limit=%.1f"),
            GetGroupId(), Total.Size(), Applied.Size(), Mass * MaxSpeed);
#endif
}
