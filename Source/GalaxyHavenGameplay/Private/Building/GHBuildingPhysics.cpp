#include "Building/GHHomeBuilding.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeTerrain.h"

void AGHGalaxyGameState::ReleasePiece(int32 Index)
{
    auto& Piece = HomePieces[Index];
    if (!Piece.Fixed()) return;
    Piece.Motion = MakeShared<GH::Building::FMotion>();
    Piece.Motion->Pose = Piece.Pose();
    if (auto* Body = Piece.Body.Get()) Body->StartFall(Piece);
}

void AGHGalaxyGameState::ResolveSupports(const FTransform& Floor)
{
    for (int32 Index : GH::Building::Failures(HomePieces, Floor)) ReleasePiece(Index);
}

void AGHGalaxyGameState::RefreshFootings(FVector Center, const TArray<FIntVector>& Dirty)
{
    if (!HasAuthority() || GetNetMode() != NM_Standalone || !HomeTerrain || Dirty.IsEmpty()) return;
    const auto Touched = [&](const FBox& Bounds)
    {
        constexpr double Size = GH::Planet::FHomeTerrain::ChunkSize * 100;
        for (const auto& Key : Dirty)
        {
            const FVector Min = Center + FVector(Key)*Size;
            if (Bounds.Intersect(FBox(Min, Min + FVector(Size)))) return true;
        }
        return false;
    };
    for (auto& Part : HomePieces)
    {
        if (Part.bRemoved || !Part.Body.IsValid()) continue;
        if (Part.Motion)
        {
            if (Touched(Part.Body->Bounds.GetBox().ExpandBy(10))) Part.Body->WakeAllRigidBodies();
            continue;
        }
        if (Part.Kind != GH::Building::EPart::Foundation || !Touched(Part.Body->Bounds.GetBox().ExpandBy(15))) continue;

        // 地形已完成碰撞更新。支点只接受静态岩土，落石和已倒下的构件不能成为永久锚点。
        const FVector Up = Part.Floor.GetUnitAxis(EAxis::Z);
        uint16 Contacts = 0;
        for (int32 I = 0; I < 9; ++I)
        {
            const FVector P = Part.Floor.TransformPosition(FVector((I/3-1)*192, (I%3-1)*192, 0));
            FHitResult Hit;
            if (GetWorld()->LineTraceSingleByObjectType(Hit, P + Up * 10, P - Up * (Part.FoundationDepth + 5),
                FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionQueryParams(SCENE_QUERY_STAT(HomeSupport),true)) &&
                Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"))) Contacts |= 1 << I;
        }
        if (Part.Contacts == Contacts) continue;
        Part.Contacts = Contacts;
        ResolveSupports(Part.Floor);
    }
}

UGHBuildingBox::UGHBuildingBox()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UGHBuildingBox::Bind(int32 Index, FVector Center)
{
    auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
    if (!State || !State->HasAuthority() || GetWorld()->GetNetMode() != NM_Standalone ||
        !State->HomePieces.IsValidIndex(Index)) return;
    auto& Piece = State->HomePieces[Index];
    if (Piece.bRemoved || Piece.Body.IsValid()) return;
    PieceIndex = Index;
    Piece.Body = this;
    Origin = Center;
    if (Piece.Motion)
    {
        StartFall(Piece);
        return;
    }
    OnComponentHit.AddDynamic(this, &UGHBuildingBox::Impact);
    SetNotifyRigidBodyCollision(true);
}

void UGHBuildingBox::StartFall(const GH::Building::FPiece& Piece)
{
    Motion = Piece.Motion;
    OnComponentHit.RemoveDynamic(this, &UGHBuildingBox::Impact);
    SetWorldTransform(Motion->Pose, false, nullptr, ETeleportType::TeleportPhysics);
    SetCollisionObjectType(ECC_PhysicsBody);
    SetEnableGravity(false);
    SetMassOverrideInKg(NAME_None, Piece.MassKg());
    SetMaxDepenetrationVelocity(NAME_None, 150);
    SetSimulatePhysics(true);
    SetUseCCD(true);
    SetPhysicsLinearVelocity(Motion->Velocity);
    SetPhysicsAngularVelocityInRadians(Motion->Spin);
    WakeAllRigidBodies();
    SetComponentTickEnabled(true);
}

void UGHBuildingBox::Impact(UPrimitiveComponent*, AActor*, UPrimitiveComponent* Other, FVector Impulse, const FHitResult&)
{
    // 记录本帧最大的冲量，在下个物理步前断开接头，避免在碰撞回调中改造物理场景。
    if (!Other || Other->GetCollisionObjectType() != ECC_PhysicsBody || Motion ||
        Impulse.SizeSquared() <= PendingImpulse.SizeSquared()) return;
    PendingImpulse = Impulse;
    SetComponentTickEnabled(true);
}

void UGHBuildingBox::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    if (!Motion)
    {
        SetComponentTickEnabled(false);
        auto* State = GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !State->HasAuthority() || !State->HomePieces.IsValidIndex(PieceIndex)) return;
        auto& Piece = State->HomePieces[PieceIndex];
        const FVector Impulse = PendingImpulse;
        PendingImpulse = FVector::ZeroVector;
        if (!Piece.Fixed() || Piece.Body.Get() != this) return;
        // 等效冲击速度阈值，单位 cm/s。基座连接比上层构件更强。
        const double Limit = Piece.Kind == GH::Building::EPart::Foundation ? 650 : 350;
        if (Impulse.Size() < Piece.MassKg() * Limit) return;
        State->ReleasePiece(PieceIndex);
        State->ResolveSupports(Piece.Floor);
        AddImpulse(Impulse.GetClampedToMaxSize(Piece.MassKg() * 900));
    }
    if (IsAnyRigidBodyAwake())
    {
        const auto Down = (Origin - GetCenterOfMass()).GetSafeNormal();
        AddForce(Down * FMath::Abs(GetWorld()->GetGravityZ()), NAME_None, true);
    }
}

void UGHBuildingBox::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Motion)
    {
        Motion->Pose = GetComponentTransform();
        Motion->Velocity = GetPhysicsLinearVelocity();
        Motion->Spin = GetPhysicsAngularVelocityInRadians();
    }
    Super::EndPlay(Reason);
}
