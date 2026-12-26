#include "Building/GHBuildingDebris.h"
#include "Building/GHStockSolid.h"
#include "Building/GHBuildingImpact.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "Planet/GHHomeScene.h"

GH::Building::FPiece FGHDebrisMember::Piece() const
{
    GH::Building::FPiece Part;
    Part.Id = Id;
    Part.Kind = GH::Building::EPart(Kind);
    Part.Rotation = Rotation;
    Part.HostId = HostId;
    Part.LinkId = LinkId;
    Part.ExtraSupports = ExtraSupports;
    Part.Spec = Spec;
    Part.Twist = Twist;
    Part.SubCm = SubCm;
    Part.LocalCm = LocalCm;
    Part.Drill = Drill;
    return Part;
}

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
#if WITH_DEV_AUTOMATION_TESTS
    DOREPLIFETIME(AGHBuildingDebris, ImpactTraces);
#else
    DOREPLIFETIME_CONDITION(AGHBuildingDebris, ImpactTraces, COND_Never);
#endif
}

void AGHBuildingDebris::Prepare(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<int32> Indices)
{
    const auto& Root = Parts[Indices[0]];
    Release.GroupId = Root.Id;
    Release.MemberCount = Indices.Num();
    Release.TerrainRevision = GetWorld()->GetGameState<AGHGalaxyGameState>()->GetTerrainRevision();
    SetActorTransform(Root.Pose());
}

void AGHBuildingDebris::OnRep_Release()
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (auto* Scene = State ? State->GetHomeScene() : nullptr; Scene && Scene->IsReady())
        Reconcile(*Scene);
}

void AGHBuildingDebris::OnRep_ReplicatedMovement()
{
    if (bActive) Super::OnRep_ReplicatedMovement();
}

void AGHBuildingDebris::Reconcile(AGHHomeScene& Scene)
{
    if (Release.MemberCount <= 0 || !Scene.State.IsValid()) return;
    // 地形增量可能晚于刚体到达，防止新残件被已经挖掉的旧地面弹开。
    if (!bActive && Scene.State->GetTerrainRevision() < Release.TerrainRevision) return;
    const auto& Pieces = Scene.State->GetHomePieces();
    const int32 GroupId = GetGroupId();
    const auto* Indices = Scene.DebrisIndices.Find(GroupId);
    auto& Body = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    // 组只会拆小，不会追加成员。二次断裂可能保留原组号，必须同时匹配成员数。
    if (!Indices || Indices->Num() != Release.MemberCount || Pieces[(*Indices)[0]].Id != GroupId)
    {
        if (bActive)
        {
            bActive = false;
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
        const auto Origin = Pieces[(*Indices)[0]].Pose();
        Members.Reserve(Indices->Num());
        for (int32 Index : *Indices)
        {
            const auto& Part = Pieces[Index];
            auto& Member = Members.AddDefaulted_GetRef();
            Member.Id = Part.Id;
            Member.Kind = uint8(Part.Kind);
            Member.Rotation = Part.Rotation;
            Member.HostId = Part.HostId;
            Member.LinkId = Part.LinkId;
            Member.ExtraSupports = Part.ExtraSupports;
            Member.Spec = Part.Spec;
            Member.Twist = Part.Twist;
            Member.SubCm = Part.SubCm;
            Member.LocalCm = Part.LocalCm;
            Member.Drill = Part.Drill;
            Member.Relative = Part.Pose().GetRelativeTransform(Origin);
        }
    }
    else
    {
        for (int32 I = 0; I < Members.Num(); ++I)
        {
            const auto& Drill = Pieces[(*Indices)[I]].Drill;
            if (Members[I].Drill == Drill) continue;
            Members[I].Drill = Drill;
            bReshape = true;
        }
    }
    Scene.Debris.Add(GroupId, this);
    if (bActive && !bReshape) return;

    double Mass = 0;
    FKAggregateGeom Collision;
    for (const auto& Member : Members)
    {
        const auto Part = Member.Piece();
        for (const auto& Shape : Part.CollisionBoxes())
        {
            const FVector Size = Shape.Extent * 2;
            auto& Box = Collision.BoxElems.AddDefaulted_GetRef();
            Box.Center = Member.Relative.TransformPosition(Shape.Center);
            Box.Rotation = Member.Relative.Rotator();
            Box.X = Size.X;
            Box.Y = Size.Y;
            Box.Z = Size.Z;
        }
        Mass += Part.MassKg();
    }
    const FVector Velocity = bActive ? Body.GetPhysicsLinearVelocity() : FVector::ZeroVector;
    const FVector Spin = bActive ? Body.GetPhysicsAngularVelocityInRadians() : FVector::ZeroVector;
    Body.SetSimpleCollisionShapes(Collision, true);
    Body.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    SetActorHiddenInGame(false);
    Body.SetMassOverrideInKg(NAME_None, Mass);
    Body.SetMaxDepenetrationVelocity(NAME_None, 150);
    Body.SetSimulatePhysics(true);
    Body.SetUseCCD(true);
    Body.SetNotifyRigidBodyCollision(HasAuthority() && Members.Num() > 1);
    if (bActive && HasAuthority())
    {
        Body.SetPhysicsLinearVelocity(Velocity);
        Body.SetPhysicsAngularVelocityInRadians(Spin);
    }
    bActive = true;
    if (HasAuthority()) Body.WakeAllRigidBodies();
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
    if (!State || !FMath::IsFinite(Speed) || Speed < State->ImpactSpeed || Speed <= PendingSpeed) return;
    // 回调期间不增删物理对象，保留本步最强冲击及其相对刚体的命中点。
    PendingSpeed = Speed;
    PendingPoint = GetActorTransform().InverseTransformPosition(Hit.ImpactPoint);
}

bool AGHBuildingDebris::TrySplit(double ImpactSpeed, FVector LocalPoint)
{
    using namespace GH::Building;
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->GetHomeScene() : nullptr;
    if (!State || !State->HasAuthority() || !Scene || !Scene->IsReady() ||
        Scene->FindDebris(GetGroupId()) != this || State->GetBuildRevision() == MAX_int32) return false;
    const auto Changed = Scene->DebrisIndices.FindRef(GetGroupId());
    if (Changed.Num() != Members.Num() || Changed.Num() < 2) return false;
    TArray<FPiece> Parts;
    Parts.Reserve(Changed.Num());
    for (int32 I : Changed) Parts.Add(State->HomePieces[I]);
    // 原始姿态只用于连接和局部坐标。命中归属按实际端面和钻损后的三角形求最近距离。
    const auto Origin = Parts[0].Pose();
    double Best = DBL_MAX;
    int32 TargetId = 0;
    for (const auto& Part : Parts)
    {
        const auto Point = Part.Pose().InverseTransformPosition(Origin.TransformPosition(LocalPoint));
        const double Distance = Module::Solid::DistanceSquared(Part,Point);
        if (Distance >= Best) continue;
        Best = Distance;
        TargetId = Part.Id;
    }

    TArray<TArray<int32>> Groups;
    if (!PlanDebrisSplit(Parts,TargetId,ImpactSpeed,State->ImpactSpeed,Groups)) return false;
    TArray<AGHBuildingDebris*> Spawned;
    for (const auto& Group : Groups)
    {
        AGHBuildingDebris* NewGroup = nullptr;
#if WITH_DEV_AUTOMATION_TESTS
        if (!State->bFailDebrisSpawn)
#endif
            NewGroup = GetWorld()->SpawnActor<AGHBuildingDebris>();
        if (!NewGroup)
        {
            for (auto* Created : Spawned) Created->Destroy();
            return false;
        }
        NewGroup->Prepare(Parts,Group);
        const auto Relative = Parts[Group[0]].Pose().GetRelativeTransform(Origin);
        NewGroup->SetActorTransform(Relative*GetActorTransform(),false,nullptr,ETeleportType::TeleportPhysics);
        Spawned.Add(NewGroup);
    }
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    const FVector Center = Body->GetCenterOfMass();
    const FVector Velocity = Body->GetPhysicsLinearVelocity();
    const FVector Spin = Body->GetPhysicsAngularVelocityInRadians();
    bActive = false;
    Body->SetSimulatePhysics(false);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    for (int32 I = 0; I < Changed.Num(); ++I)
        State->HomePieces[Changed[I]] = MoveTemp(Parts[I]);
    State->PublishPieces(Changed);
    Scene->SyncDebris(Changed);
    for (auto* NewGroup : Spawned)
    {
        auto* Child = CastChecked<UPrimitiveComponent>(NewGroup->GetRootComponent());
        // 保留旧刚体在新质心处的速度。碰撞冲量已经由物理引擎施加过一次。
        Child->SetPhysicsLinearVelocity(Velocity + Spin.Cross(Child->GetCenterOfMass()-Center));
        Child->SetPhysicsAngularVelocityInRadians(Spin);
    }
    UE_LOG(LogTemp,Display,TEXT("GalaxyHaven debris split group=%d target=%d speed=%.1f members=%d groups=%d"),
        GetGroupId(),TargetId,ImpactSpeed,Changed.Num(),Spawned.Num());
    Destroy();
    return true;
}

void AGHBuildingDebris::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bActive) return;
    if (PendingSpeed > 0.)
    {
        const double Speed = PendingSpeed;
        PendingSpeed = 0.;
        if (TrySplit(Speed,PendingPoint)) return;
    }
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    // 客户端按相同球形重力模拟，专服在睡眠和唤醒的切换帧立即同步根刚体。
    const bool bAwake = Body->IsAnyRigidBodyAwake();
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
    if (auto* Scene = State ? State->GetHomeScene() : nullptr; Scene && Scene->FindDebris(GetGroupId()) == this)
        Scene->Debris.Remove(GetGroupId());
    bActive = false;
    Super::EndPlay(Reason);
}
