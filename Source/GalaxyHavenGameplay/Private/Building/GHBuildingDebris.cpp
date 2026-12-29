#include "Building/GHBuildingDebris.h"
#include "Debug/GHDebug.h"
#include "Building/GHBuildingImpact.h"
#include "Building/GHBuildingSync.h"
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

bool AGHBuildingDebris::IsNetRelevantFor(const AActor* RealViewer, const AActor*, const FVector&) const
{
    const auto* Sync = RealViewer ? RealViewer->FindComponentByClass<UGHBuildingSync>() : nullptr;
    return Sync && Sync->WantsDebris(GetGroupId());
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
    Release.TerrainRevision = GetWorld()->GetGameState<AGHGalaxyGameState>()->Planet().Revision();
    Release.bFromFire = bFromFire;
    SetActorTransform(Root.Pose());
}

void AGHBuildingDebris::OnRep_Release()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr; Scene && Scene->IsReady())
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

void AGHBuildingDebris::Deactivate(AGHHomeScene& Scene)
{
    if (!bActive) return;
    bActive = false;
    Motion.Held.Reset();
    if (Scene.FindDebris(GetGroupId()) == this) Scene.Debris.Remove(GetGroupId());
    auto& Body = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    Body.SetSimulatePhysics(false);
    Body.SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetActorHiddenInGame(true);
}

void AGHBuildingDebris::Reconcile(AGHHomeScene& Scene)
{
    if (Release.MemberCount <= 0 || !Scene.State.IsValid()) return;
    const auto& Structures = Scene.State->Planet().Structures();
    // 刚体通道可以先于建筑或地形增量到达，等释放时的现场安装完毕。
    if (!bActive && (Structures.Revision() < Release.BuildRevision ||
        Scene.State->Planet().Revision() < Release.TerrainRevision)) return;
    const auto& Pieces = Structures.Pieces();
    const int32 GroupId = GetGroupId();
    const auto* Sync = HasAuthority() ? nullptr : GH::Planet::LocalSync(*GetWorld());
    if (!HasAuthority() && (!Sync || !Sync->WantsDebris(GroupId))) return Deactivate(Scene);
    const auto Indices = Structures.DebrisMembers(GroupId);
    if (Indices.Num() != Release.MemberCount || Pieces[Indices[0]].Id != GroupId)
        return Deactivate(Scene);
    // 动态组不会合并。等量换件只能补进新编号，末件 ID 必然变大，迟到的旧刚体也能识别。
    const int32 LastId = Pieces[Indices.Last()].Id;
    if (HasAuthority() && Members.IsEmpty())
    {
        Release.BuildRevision = Structures.Revision();
        Release.LastMemberId = LastId;
    }
    if (Release.LastMemberId != LastId) return Deactivate(Scene);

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
            const auto& Part = Pieces[Indices[I]];
            if (Part.Id != Members[I].Id) return Deactivate(Scene);
            auto& Geometry = static_cast<GH::Building::FPartGeometry&>(Members[I]);
            if (Geometry.SameGeometry(Part)) continue;
            Geometry = Part;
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
            if (!Sync->Covers(Bounds, GH::Planet::ContactMarginCm) ||
                !Scene.EnsureArea(Bounds, GH::Planet::ContactMarginCm)) bComplete = false;
        }
        if (!bComplete) return;
        SetActorTransform(Pose, false, nullptr, ETeleportType::TeleportPhysics);
    }
    if (auto* Previous = Scene.FindDebris(GroupId); Previous && Previous != this)
    {
        if (Previous->Release.BuildRevision >= Release.BuildRevision) return Deactivate(Scene);
        Previous->Deactivate(Scene);
    }
    Scene.Debris.Add(GroupId, this);
    if (bActive && !bReshape) return;

    auto& Body = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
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
        Scene.TrackContact(*this);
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
        if (State && State->Planet().Structures().SplitDebris(*this, Speed, PendingPoint)) return;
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
    const FVector Down = GH::Planet::FrameFor(GetWorld()).GravityAt(Body->GetCenterOfMass());
    Body->AddForce(Down * FMath::Abs(GetWorld()->GetGravityZ()), NAME_None, true);
}

void AGHBuildingDebris::EndPlay(const EEndPlayReason::Type Reason)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->Planet().Scene() : nullptr; Scene && Scene->FindDebris(GetGroupId()) == this)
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
