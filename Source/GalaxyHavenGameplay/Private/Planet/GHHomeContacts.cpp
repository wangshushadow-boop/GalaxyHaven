#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHContactMotion.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHBuildingSync.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "PhysicsEngine/BodyInstance.h"

using namespace GH::Planet;

const UGHBuildingSync* GH::Planet::LocalSync(const UWorld& World)
{
    const auto* Player = World.GetFirstPlayerController();
    return Player ? Player->FindComponentByClass<UGHBuildingSync>() : nullptr;
}

void AGHHomeScene::SyncContacts()
{
    if (!bReady || !State.IsValid() || State->HasAuthority()) return;
    SyncDebris();
    for (auto* Rock : TActorRange<AGHFallenRock>(GetWorld())) Rock->Reconcile();
}

bool AGHHomeScene::RestoreContacts(FChunkDemand& Restore) const
{
    const auto Field = State->Planet().Terrain();
    for (int32 I : State->Planet().PendingRoots)
        if (!Restore.RequireSphere(Field->Trees()[I].RootM, .5)) return false;
    for (const auto& Rock : Field->Rocks())
    {
        const auto Pose = Rock->Pose.Get(FTransform(State->Planet().Frame().ToWorld(FVector(Rock->Origin))));
        if (!Restore.RequireWorld(State->Planet().Frame(), Rock->WorldBounds(Pose), ContactMarginCm)) return false;
    }
    const auto& Buildings = State->Planet().Structures();
    for (const auto Key : Buildings.PendingReleaseChunks) Restore.Require(Key);
    TMap<int32, FTransform> Restored;
    for (const auto& Part : Buildings.Pieces())
    {
        // 记录按编号排列，组根先于其成员。长桥的另一端可远在刚体原点之外。
        if (Part.Motion) Restored.Add(Part.GroupId, Part.Pose().Inverse() * Part.Motion->Pose);
        if (Part.bRemoved) continue;
        if (const auto* Delta = Restored.Find(Part.GroupId))
        {
            if (!Restore.RequireWorld(State->Planet().Frame(), Part.StockBounds().TransformBy(Part.Pose() * (*Delta)), ContactMarginCm)) return false;
        }
        else if (Part.Fixed() && Buildings.PendingFootings.Contains(Part.Id) &&
            !Restore.RequireWorld(State->Planet().Frame(), Part.WorldBounds(), 1.)) return false;
    }
    return true;
}

FRigidVelocity FRigidVelocity::Capture(const UPrimitiveComponent& Body)
{
    return {Body.GetCenterOfMass(), Body.GetPhysicsLinearVelocity(), Body.GetPhysicsAngularVelocityInRadians()};
}

namespace
{
    // 预测与实际步进共用同一个扫掠包围盒。旋转位移不会超过弧长和直径中的较小值。
    bool VisitContactSweep(const UPrimitiveComponent& Body, const FRigidVelocity& Motion, double Seconds,
        TFunctionRef<bool(const FBox&, double)> Require)
    {
        const auto* Instance = Body.GetBodyInstance();
        if (!Instance || !Instance->IsValidBodyInstance()) return false;
        const FBox Bounds = Instance->GetBodyBounds();
        if (!Bounds.IsValid) return false;
        const FVector Travel = Motion.Linear * Seconds;
        const double Angle = Motion.Angular.Size() * Seconds;
        const double Radius = (Bounds.GetCenter() - Motion.Center).Size() + Bounds.GetExtent().Size();
        const double Margin = ContactMarginCm + FMath::Abs(Body.GetWorld()->GetGravityZ()) * Seconds * Seconds;
        const double Padding = Margin + FMath::Min(Angle, 2.) * Radius;
        const FBox Area = Bounds + Bounds.ShiftBy(Travel);
        const auto* Group = Cast<AGHBuildingDebris>(Body.GetOwner());
        if (!Group || FChunkBox::FromWorld(FrameFor(Body.GetWorld()), Area, Padding)) return Require(Area, Padding);

        // 极长组按成员检查。用弦线覆盖成员中心的轨迹，二阶导数上界给出最大弦偏差。
        if (Group->GetMembers().IsEmpty()) return false;
        const FQuat Rotation = FQuat::MakeFromRotationVector(Motion.Angular * Seconds);
        bool bReady = true;
        for (const auto& Member : Group->GetMembers())
        {
            const FBox Box = Member.StockBounds().TransformBy(Member.Relative * Group->GetActorTransform());
            const FVector Start = Box.GetCenter();
            const FVector Offset = Start - Motion.Center;
            const FVector End = Motion.Center + Travel + Rotation.RotateVector(Offset);
            const double Sag = FMath::Min(Angle * Angle / 8., 2.) * Offset.Size();
            bReady &= Require(FBox(ForceInit) + Start + End, Margin + Sag + Box.GetExtent().Size());
        }
        return bReady;
    }
}

UPrimitiveComponent* FContactMotion::PrepareStep(AActor& Owner, double Seconds)
{
    auto& Body = *CastChecked<UPrimitiveComponent>(Owner.GetRootComponent());
    const bool bMoving = Body.IsSimulatingPhysics() && Body.IsAnyRigidBodyAwake();
    if (!bMoving && !bWasMoving && !Held) return nullptr;
    const auto* State = Owner.GetWorld()->GetGameState<AGHGalaxyGameState>();
    const bool bAuthority = Owner.HasAuthority();
    // 落石与建筑残件共用这条路径，最后一次休眠姿态也要落盘。
    if (bAuthority && State && (bMoving || bWasMoving)) State->Planet().MarkMotion();
    bWasMoving = bMoving;
    if (!bMoving && !Held) return nullptr;
    auto* Scene = State ? State->Planet().Scene() : nullptr;
    if (Held && !bAuthority)
    {
        // 等待接触区期间专服仍在模拟。按最新复制姿态申请碰撞，不能一直等已离开的旧块。
        const auto& Rep = Owner.GetReplicatedMovement();
        if (Rep.bRepPhysics)
        {
            Body.SetWorldTransform(PendingPose(Owner), false, nullptr, ETeleportType::TeleportPhysics);
            Held = FRigidVelocity{Body.GetCenterOfMass(), Rep.LinearVelocity, FMath::DegreesToRadians(Rep.AngularVelocity)};
        }
    }
    const auto Velocity = Read(Body);
    const auto* Sync = bAuthority ? nullptr : LocalSync(*Owner.GetWorld());
    const bool bReady = Scene && VisitContactSweep(Body, Velocity, Seconds,
        [&](const FBox& Box, double Margin)
        {
            return (bAuthority || (Sync && Sync->Covers(Box, Margin))) && Scene->EnsureArea(Box, Margin);
        });
    if (!bReady && !Held)
    {
        Held = Velocity;
        Body.SetSimulatePhysics(false);
        if (bAuthority) Owner.ForceNetUpdate();
    }
    else if (bReady && Held)
    {
        Body.SetSimulatePhysics(true);
        Body.SetPhysicsLinearVelocity(Held->Linear);
        Body.SetPhysicsAngularVelocityInRadians(Held->Angular);
        Held.Reset();
        if (bAuthority) Owner.ForceNetUpdate();
        else Owner.OnRep_ReplicatedMovement();
    }
    return bReady ? &Body : nullptr;
}

void GH::Planet::ApplyGravity(UPrimitiveComponent& Body)
{
    const auto* World = Body.GetWorld();
    const FVector Down = FrameFor(World).GravityAt(Body.GetCenterOfMass());
    Body.AddForce(Down * FMath::Abs(World->GetGravityZ()), NAME_None, true);
}

bool AGHHomeScene::TrackContact(const AActor& Actor, FChunkDemand* Demand)
{
    auto* Body = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
    if (!Body || !Body->IsCollisionEnabled() || !Body->IsPhysicsStateCreated()) return true;
    const bool bIndex = Actor.HasAuthority();
    TSet<FChunkKey> Keys;
    const auto Require = [&](const FBox& Box, double Margin)
    {
        const auto Range = FChunkBox::FromWorld(State->Planet().Frame(), Box, Margin);
        if (!Range) return false;
        Range->Visit([&](FChunkKey Key)
        {
            if (Demand) Demand->Require(Key);
            if (bIndex) Keys.Add(Key);
        });
        return true;
    };
    // 休眠体保留当前接触区。过大的预测仍由每步物理复核，不能拖住其他玩家。
    bool bPredicted = false;
    if (Body->IsSimulatingPhysics() && Body->IsAnyRigidBodyAwake())
    {
        auto Velocity = FRigidVelocity::Capture(*Body);
        Velocity.Linear = Velocity.Linear.GetClampedToMaxSize(12000.);
        bPredicted = VisitContactSweep(*Body, Velocity, .5, Require);
    }
    if (!bPredicted && !VisitContactSweep(*Body,
        {Body->GetComponentLocation(), FVector::ZeroVector, FVector::ZeroVector}, 0., Require)) return false;
    if (bIndex)
    {
        // 初建碰撞前客户端只有完整规格，不能按留缝、钻孔后的物理盒截掉边界块。
        const auto Initial = [&](const FBox& Box)
        {
            const double Radius = (Box.GetCenter() - Actor.GetActorLocation()).Size() + Box.GetExtent().Size();
            return Require(Box, ContactMarginCm + 2. + Radius * .04); // 留出复制姿态的量化误差。
        };
        if (const auto* Rock = Cast<AGHFallenRock>(&Actor))
        {
            if (Rock->GetRock() && !Initial(Rock->GetRock()->WorldBounds(Actor.GetActorTransform()))) return false;
        }
        else if (const auto* Group = Cast<AGHBuildingDebris>(&Actor))
        {
            for (const auto& Member : Group->GetMembers())
                if (!Initial(Member.StockBounds().TransformBy(Member.Relative * Actor.GetActorTransform()))) return false;
        }
        const int32 Index = Contacts.Num();
        for (const auto Key : Keys) ContactsByKey.FindOrAdd(Key).Add(Index);
        Contacts.Add({&Actor, Keys.Array()});
    }
    return true;
}

bool AGHHomeScene::KeepRigidBodies(FChunkDemand& Demand)
{
    Contacts.Reset();
    ContactsByKey.Reset();
    for (const auto* Rock : TActorRange<AGHFallenRock>(GetWorld()))
        if (Rock->GetRock() && !TrackContact(*Rock, &Demand)) return false;
    for (const auto& Pair : Debris)
        if (const auto* Group = Pair.Value.Get(); Group && !TrackContact(*Group, &Demand)) return false;
    return true;
}

void AGHHomeScene::CollectContacts(TSet<FIntVector>& Keys, TSet<int32>& Groups, TArray<uint32>& RocksInRange) const
{
    // 以玩家自己的预取范围选刚体，再补足整组接触区。补入的块不递归吸入相邻的其他刚体。
    TSet<int32> Indices;
    for (const auto Key : Keys)
        if (const auto* Hits = ContactsByKey.Find(Key)) Indices.Append(*Hits);
    for (int32 I : Indices)
    {
        const auto& Contact = Contacts[I];
        const auto* Actor = Contact.Actor.Get();
        if (const auto* Rock = Cast<AGHFallenRock>(Actor)) RocksInRange.Add(Rock->ShapeCRC());
        else if (const auto* Group = Cast<AGHBuildingDebris>(Actor); Group && Group->IsActiveGroup())
            Groups.Add(Group->GetGroupId());
        else continue;
        Keys.Append(Contact.Keys);
    }
    RocksInRange.Sort();
}
