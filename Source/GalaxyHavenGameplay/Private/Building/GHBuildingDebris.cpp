#include "Building/GHBuildingDebris.h"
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
    Part.Slot = Slot;
    Part.Rotation = Rotation;
    Part.Level = Level;
    Part.HostId = HostId;
    Part.LinkId = LinkId;
    Part.ExtraSupports = ExtraSupports;
    Part.Spec = Spec;
    Part.LocalCm = LocalCm;
    Part.Offset = Offset;
    Part.WallId = WallId;
    Part.WallCover = WallCover;
    Part.bLeftStairs = bLeftStairs;
    Part.bStone = bStone;
    Part.Surface = Surface;
    Part.WallDefinitionId = WallDefinitionId;
    Part.bDoorFrame = bDoorFrame;
    Part.Cells = Cells;
    Part.WallDamage = WallDamage;
    Part.WallCoverCuts = WallCoverCuts;
    Part.Drill = Drill;
    Part.FoundationDepth = FoundationDepth;
    return Part;
}

AGHBuildingDebris::AGHBuildingDebris()
{
    bReplicates = true;
    bAlwaysRelevant = true;
    SetReplicateMovement(true);
    auto* Body = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("DebrisShape"));
    SetRootComponent(Body);
    Body->bUseAsyncCooking = false;
    Body->SetMobility(EComponentMobility::Movable);
    Body->SetCollisionObjectType(ECC_PhysicsBody);
    Body->SetCollisionResponseToAllChannels(ECR_Block);
    // 初始没有任何碰撞形状。UE 首包会在属性通知前同步模拟开关，先声明刚体的碰撞模式。
    Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Body->SetGenerateOverlapEvents(false);
    Body->SetEnableGravity(false);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void AGHBuildingDebris::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AGHBuildingDebris, Members, COND_InitialOnly);
    DOREPLIFETIME_CONDITION(AGHBuildingDebris, ReleaseTerrainRevision, COND_InitialOnly);
#if WITH_DEV_AUTOMATION_TESTS
    DOREPLIFETIME(AGHBuildingDebris, ImpactTraces);
#else
    DOREPLIFETIME_CONDITION(AGHBuildingDebris, ImpactTraces, COND_Never);
#endif
}

void AGHBuildingDebris::Prepare(const TArray<GH::Building::FPiece>& Parts, TConstArrayView<int32> Indices)
{
    ReleaseTerrainRevision = GetWorld()->GetGameState<AGHGalaxyGameState>()->GetTerrainRevision();
    const FTransform Origin = Parts[Indices[0]].Pose();
    SetActorTransform(Origin);
    for (int32 Index : Indices)
    {
        const auto& Part = Parts[Index];
        auto& Member = Members.AddDefaulted_GetRef();
        Member.Id = Part.Id;
        Member.Kind = uint8(Part.Kind);
        Member.Slot = Part.Slot;
        Member.Rotation = Part.Rotation;
        Member.Level = Part.Level;
        Member.HostId = Part.HostId;
        Member.LinkId = Part.LinkId;
        Member.ExtraSupports = Part.ExtraSupports;
        Member.Spec = Part.Spec;
        Member.LocalCm = Part.LocalCm;
        Member.Offset = Part.Offset;
        Member.WallId = Part.WallId;
        Member.WallCover = Part.WallCover;
        Member.bLeftStairs = Part.bLeftStairs;
        Member.bStone = Part.bStone;
        Member.Surface = Part.Surface;
        Member.WallDefinitionId = Part.WallDefinitionId;
        Member.bDoorFrame = Part.bDoorFrame;
        Member.Cells = Part.Cells;
        Member.WallDamage = Part.WallDamage;
        Member.WallCoverCuts = Part.WallCoverCuts;
        Member.Drill = Part.Drill;
        Member.FoundationDepth = Part.FoundationDepth;
        Member.Relative = Part.Pose().GetRelativeTransform(Origin);
    }
}

void AGHBuildingDebris::OnRep_Members()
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
    if (Members.IsEmpty() || !Scene.State.IsValid()) return;
    // 地形增量可能晚于刚体到达，防止新残件被已经挖掉的旧地面弹开。
    if (!bActive && Scene.State->GetTerrainRevision() < ReleaseTerrainRevision) return;
    // 结构记录和刚体走不同复制通道。只有整组静态碰撞都已撤下才启用动态碰撞。
    const auto& Pieces = Scene.State->GetHomePieces();
    const int32 GroupId = GetGroupId();
    auto& Body = *CastChecked<UDynamicMeshComponent>(GetRootComponent());
    bool bReshape = false;
    for (auto& Member : Members)
    {
        const auto* Part = Pieces.FindByPredicate([&](const auto& P) { return P.Id == Member.Id; });
        if (!Part || Part->GroupId != GroupId || Part->bRemoved || Part->Body.IsValid() ||
            uint8(Part->Kind) != Member.Kind || Part->Slot != Member.Slot || Part->Level != Member.Level ||
            Part->Rotation != Member.Rotation || Part->HostId != Member.HostId || Part->Offset != Member.Offset ||
            Part->LinkId != Member.LinkId || Part->ExtraSupports != Member.ExtraSupports || Part->Spec != Member.Spec || Part->LocalCm != Member.LocalCm ||
            Part->bLeftStairs != Member.bLeftStairs || Part->bStone != Member.bStone || Part->bDoorFrame != Member.bDoorFrame ||
            Part->Surface != Member.Surface || Part->WallDefinitionId != Member.WallDefinitionId ||
            Part->WallId != Member.WallId || (bActive && (Part->Cells != Member.Cells ||
                Part->WallCoverCuts != Member.WallCoverCuts || Part->WallDamage != Member.WallDamage)))
        {
            if (bActive)
            {
                bActive = false;
                Scene.Debris.Remove(GroupId);
                Body.SetSimulatePhysics(false);
                Body.SetCollisionEnabled(ECollisionEnabled::NoCollision);
                SetActorHiddenInGame(true);
            }
            return;
        }
        if (!bActive && (Member.WallId || Part->Kind == GH::Building::EPart::Block)) Member.Cells = Part->Cells;
        if (!bActive)
        {
            Member.WallDamage = Part->WallDamage;
            Member.WallCoverCuts = Part->WallCoverCuts;
        }
        if (Member.Drill != Part->Drill)
        {
            Member.Drill = Part->Drill;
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

void AGHBuildingDebris::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bActive) return;
    auto* Body = CastChecked<UPrimitiveComponent>(GetRootComponent());
    if (!Body->IsAnyRigidBodyAwake()) return;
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
