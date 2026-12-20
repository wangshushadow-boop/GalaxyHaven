#pragma once

#include "BuildingNetworkChecks.h"
#include "GameFramework/Controller.h"
#include "Inventory/GHInventoryComponent.h"

namespace GH::Building::NetworkChecks
{
    // 一次清场可能要钻多次。场景只推进一步，提交、回执和重放始终使用实际建筑版本。
    class FDrillCheck
    {
    public:
        int32 Step(int32 Revision) const { return Revision - Extra; }
        bool Active() const { return Target != 0; }

        void Begin(const AGHGalaxyGameState& State, int32 Id, bool bDetached, bool bOperate)
        {
            Target = Id;
            GroupId = bDetached ? Id : 0;
            bDriver = bOperate;
            Start = Last = State.GetBuildRevision();
            Recoveries = State.GetBuildRecoveryCount();
            Members.Reset();
            for (const auto& Part : State.GetHomePieces())
                if (GroupId ? Part.GroupId == GroupId : Part.Id == Target) Members.Add(Part.Id);
            Remaining = Members.Num();
            Pending = 0;
            bRejected = false;
            Next = 0;
        }

        const TCHAR* Tick(AGHPlanetCharacter& Local, const AGHGalaxyGameState& State, int32 Player, double Now)
        {
            if (const auto* Error = CheckProgress(State, Player)) return Error;
            if (!Active() || !bDriver || Now < Next) return nullptr;
            auto* Controller = Local.GetController();
            const auto* Bag = Controller ? Controller->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Bag || !Bag->GetSnapshot().Revision) return nullptr;
            const int32 InventoryRevision = Bag->GetSnapshot().Revision;
            if (Pending)
            {
                const auto& Reply = Local.GetBuildReply();
                if (Reply.Operation != Pending) return nullptr;
                if (Reply.bReplay || Reply.Result != EPlacement::Invalid || Reply.PieceId || Reply.Revision != Start ||
                    Reply.Action != LegacyAction() || InventoryRevision != OriginalBag)
                    return TEXT("旧拆除请求回执错误或库存已改变");
                UE_LOG(LogTemp, Display, TEXT("NetworkDrill rejected player=%d action=%s target=%d group=%d rev=%d"),
                    Player, GroupId ? TEXT("Clear") : TEXT("Dismantle"), Target, GroupId, Start);
                Pending = 0;
                bRejected = true;
                Local.Equip(EGHHeldItem::Drill);
            }
            if (bRejected && Local.HeldItem() != EGHHeldItem::Drill) return TEXT("钻机未装备");
            return AimAndSubmit(Local, State, InventoryRevision, Now);
        }

    private:
        const TCHAR* CheckProgress(const AGHGalaxyGameState& State, int32 Player)
        {
            const int32 Revision = State.GetBuildRevision();
            if (Revision < Last || Revision > Last + 1 || State.GetBuildRecoveryCount() != Recoveries)
                return TEXT("钻切期间遗漏建筑版本或发生额外恢复");
            if (Members.IsEmpty()) return TEXT("清场目标不存在");
            double Left = 0;
            int32 Removed = 0;
            for (int32 Id : Members)
            {
                const auto* Part = State.GetHomePieces().FindByPredicate([Id](const FPiece& P) { return P.Id == Id; });
                if (!Part) return TEXT("钻切期间原构件记录丢失");
                if (Part->bRemoved)
                {
                    if (Part->GroupId || Part->Body.IsValid()) return TEXT("清除后仍有归属或碰撞");
                    ++Removed;
                    continue;
                }
                if (Part->GroupId != GroupId || Part->Fixed() != (GroupId == 0))
                    return TEXT("钻切期间构件归属改变");
                Left += Part->Drill.Remaining;
            }
            if (Revision == Last)
                return Removed || Left != Remaining ? TEXT("建筑版本未变但清场目标已改变") : nullptr;
            if (bDriver && !bRejected) return TEXT("旧拆除请求写入了建筑状态");
            if (Left >= Remaining || (Removed && Removed != Members.Num()))
                return TEXT("余料未减少或残件组未整体清除");
            Last = Revision;
            Remaining = Left;
            if (Removed)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkDrill cleared player=%d target=%d group=%d start=%d end=%d cuts=%d"),
                    Player, Target, GroupId, Start, Last, Last - Start);
                Target = 0;
            }
            else ++Extra;
            return nullptr;
        }

        const TCHAR* AimAndSubmit(AGHPlanetCharacter& Local, const AGHGalaxyGameState& State,
            int32 InventoryRevision, double Now)
        {
            auto* Group = GroupId && State.GetHomeScene() ? State.GetHomeScene()->FindDebris(GroupId) : nullptr;
            if (GroupId && (!Group || !Group->IsActiveGroup())) return nullptr;
            Planet::FTerrainBrush Brush(Planet::ETool::Dig);
            Brush.HalfMeters = Brush.MaxSteps();
            Brush.Tune(Local.GetWorld());
            // 切削会改变刚体姿态和碰撞。每次重新选取可见余料，避开已经挖空的原点。
            const FVector Shoulder = Local.GetActorLocation() + Local.GetActorUpVector() * 50;
            for (const auto& Part : State.GetHomePieces())
            {
                if (!Members.Contains(Part.Id)) continue;
                FTransform Pose = Part.Pose();
                if (Group)
                {
                    const auto* Member = Group->GetMembers().FindByPredicate([&](const auto& M) { return M.Id == Part.Id; });
                    if (!Member) return TEXT("残件成员丢失");
                    Pose = Member->Relative * Group->GetActorTransform();
                }
                for (const auto& Box : Part.CollisionBoxes())
                {
                    FVector Center = Box.Center;
                    // 固定柱从上向下钻，最后一刀才移除柱脚。
                    if (!Group) Center.Z += FMath::Max(0., Box.Extent.Z - 40.);
                    const FVector Point = Pose.TransformPosition(Center);
                    const FVector Side = Pose.InverseTransformPosition(Shoulder) - Center;
                    const FVector Eye = Point + Pose.TransformVector(Side.GetSafeNormal2D()) * 130;
                    for (const FVector& From : {Eye, Shoulder, Point + Local.GetActorUpVector() * 150})
                    {
                        const FVector Aim = (Point - From).GetSafeNormal();
                        if (!bRejected)
                        {
                            FGHBuildRequest Request;
                            FPiece Plan;
                            if (Local.PreviewDismantle(From, Aim, Plan, Request) != EPlacement::Ready ||
                                Request.Action != LegacyAction() || Request.GroupId != GroupId || Request.TargetId != Target)
                                continue;
                            OriginalBag = InventoryRevision;
                            Pending = Local.SubmitBuild(Request);
                            return Pending ? nullptr : TEXT("旧拆除请求未提交");
                        }
                        FHitResult Hit;
                        if (Local.TraceBrush(Brush, From, Aim, Hit) != Planet::EBrushResult::Ready || Hit.bStartPenetrating ||
                            (Group ? Hit.GetActor() != Group : !Part.Owns(Cast<UGHBuildingBox>(Hit.GetComponent())))) continue;
                        Local.ServerEditTerrain(uint8(Brush.Tool), From, Aim, Hit.ImpactPoint, InventoryRevision,
                            Brush.HalfMeters, Brush.Revision, Target, Group, Last);
                        // 动态目标移动时服务端可能拒绝本刀。按版本确认，未推进时限速重新瞄准。
                        Next = Now + .35;
                        return nullptr;
                    }
                }
            }
            return nullptr;
        }

        EGHBuildAction LegacyAction() const { return GroupId ? EGHBuildAction::Clear : EGHBuildAction::Dismantle; }
        int32 Target = 0, GroupId = 0, Start = 0, Last = 0, Extra = 0, Recoveries = 0;
        int32 Pending = 0, OriginalBag = 0;
        bool bDriver = false, bRejected = false;
        double Remaining = 0, Next = 0;
        TArray<int32> Members;
    };
}
