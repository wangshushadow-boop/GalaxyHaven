#include "Planet/GHHomeScene.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHContactMotion.h"
#include "Planet/GHFallenRock.h"
#include "Building/GHBuildingDebris.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Inventory/GHStorageChest.h"
#include "Journey/GHFieldStation.h"
#include "EngineUtils.h"
#include "PhysicsEngine/BodyInstance.h"

using namespace GH::Planet;

void AGHHomeScene::SyncFacilities()
{
    // 箱子、设施的 Actor 持有会话身份。仅切换本端交互和表现，不能借卸载触发 EndPlay。
    for (auto* Chest : TActorRange<AGHStorageChest>(GetWorld())) Chest->SyncArea(*this);
    for (auto* Station : TActorRange<AGHFieldStation>(GetWorld()))
        Station->SetAreaActive(WantsCollision(Station->AreaBounds()));
}

bool AGHHomeScene::RestoreContacts(FChunkDemand& Restore) const
{
    const auto Field = State->Home().Terrain();
    for (int32 I : State->Home().PendingRoots)
        if (!Restore.RequireSphere(Field->Trees()[I].RootM, .5)) return false;
    for (const auto& Rock : Field->Rocks())
    {
        const auto Pose = Rock->Pose.Get(FTransform(HomeCenter + FVector(Rock->Origin) * 100.));
        if (!Restore.RequireWorld(Rock->WorldBounds(Pose), ContactMarginCm)) return false;
    }
    const auto& Buildings = State->Structures();
    for (const auto Key : Buildings.PendingReleaseChunks) Restore.Require(Key);
    TMap<int32, FTransform> Restored;
    for (const auto& Part : Buildings.Pieces())
    {
        // 记录按编号排列，组根先于其成员。长桥的另一端可远在刚体原点之外。
        if (Part.Motion) Restored.Add(Part.GroupId, Part.Pose().Inverse() * Part.Motion->Pose);
        if (Part.bRemoved) continue;
        if (const auto* Delta = Restored.Find(Part.GroupId))
        {
            if (!Restore.RequireWorld(Part.StockBounds().TransformBy(Part.Pose() * (*Delta)), ContactMarginCm)) return false;
        }
        else if (Part.Fixed() && Buildings.PendingFootings.Contains(Part.Id) &&
            !Restore.RequireWorld(Part.WorldBounds(), 1.)) return false;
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
        if (!Group || FChunkBox::FromWorld(Area, Padding)) return Require(Area, Padding);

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

bool FContactMotion::PrepareStep(UPrimitiveComponent& Body, double Seconds)
{
    if (!Held && (!Body.IsSimulatingPhysics() || !Body.IsAnyRigidBodyAwake())) return false;
    const auto* State = Body.GetWorld()->GetGameState<AGHGalaxyGameState>();
    auto* Scene = State ? State->Home().Scene() : nullptr;
    const auto Velocity = Read(Body);
    const bool bReady = Scene && VisitContactSweep(Body, Velocity, Seconds,
        [Scene](const FBox& Box, double Margin) { return Scene->EnsureArea(Box, Margin); });
    if (!bReady && !Held)
    {
        Held = Velocity;
        Body.SetSimulatePhysics(false);
        if (Body.GetOwner()->HasAuthority()) Body.GetOwner()->ForceNetUpdate();
    }
    else if (bReady && Held)
    {
        Body.SetSimulatePhysics(true);
        Body.SetPhysicsLinearVelocity(Held->Linear);
        Body.SetPhysicsAngularVelocityInRadians(Held->Angular);
        Held.Reset();
        if (Body.GetOwner()->HasAuthority()) Body.GetOwner()->ForceNetUpdate();
        else Body.GetOwner()->OnRep_ReplicatedMovement();
    }
    return bReady;
}

bool AGHHomeScene::KeepRigidBodies(FChunkDemand& Demand) const
{
    // 优先保留当前位置。过大的远期预测不能阻塞其他玩家，下一物理步仍会做完整复核。
    const auto KeepBody = [&](const AActor& Actor)
    {
        auto* Body = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
        if (!Body || !Body->IsCollisionEnabled() || !Body->IsPhysicsStateCreated()) return true;
        const auto Require = [&](const FBox& Box, double Margin) { return Demand.RequireWorld(Box, Margin); };
        if (Body->IsSimulatingPhysics() && Body->IsAnyRigidBodyAwake())
        {
            auto Motion = FRigidVelocity::Capture(*Body);
            Motion.Linear = Motion.Linear.GetClampedToMaxSize(12000.);
            if (VisitContactSweep(*Body, Motion, .5, Require)) return true;
        }
        return VisitContactSweep(*Body, {Body->GetComponentLocation(), FVector::ZeroVector, FVector::ZeroVector}, 0., Require);
    };
    for (const auto* Rock : TActorRange<AGHFallenRock>(GetWorld()))
        if (Rock->GetRock() && !KeepBody(*Rock)) return false;
    for (const auto& Pair : Debris)
        if (const auto* Group = Pair.Value.Get(); Group && !KeepBody(*Group)) return false;
    return true;
}
