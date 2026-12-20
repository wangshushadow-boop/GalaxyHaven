#pragma once

#include "Building/GHBuildRequest.h"

namespace GH::Building
{
    // 拖放、蓝图和普通放置共用一个待回执操作号。仅按住连放需要保留上一次落点。
    class FPlacementSequence
    {
    public:
        int32 Pending() const { return PendingId; }
        int32 Held() const { return HeldId; }
        double Deadline() const { return ReplyDeadline; }

        void Await(int32 Operation, double Until)
        {
            PendingId = Operation;
            ReplyDeadline = Until;
            Release();
        }

        void Finish(int32 Operation)
        {
            if (PendingId == Operation) PendingId = 0;
        }

        void Hold(const FGHBuildRequest& Request, double Earliest)
        {
            HeldId = PendingId;
            Last = Request;
            Next = Earliest;
        }

        void Release() { HeldId = 0; }

        void Poll(const FGHBuildReply& Reply, int32 SceneRevision, double Now)
        {
            if (!PendingId) return;
            // 成功回执和场景增量可能乱序。两者到齐后才放行下一件。
            if (Reply.Operation == PendingId && Reply.Result == EPlacement::Ready && SceneRevision >= Reply.Revision)
                PendingId = 0;
            else if (Reply.Operation > PendingId || (Reply.Operation == PendingId && Reply.Result != EPlacement::Ready) ||
                Now >= ReplyDeadline)
                PendingId = HeldId = 0;
        }

        bool Ready(const FGHBuildReply& Reply, const TOptional<FGHBuildRequest>& Preview, double Now)
        {
            if (!HeldId || PendingId || Reply.Operation < HeldId) return false;
            if (Reply.Operation != HeldId || Reply.Result != EPlacement::Ready)
            {
                Release();
                return false;
            }
            return Preview && Preview->Revision >= Reply.Revision && Now >= Next;
        }

        bool Moved(const FGHBuildRequest& Preview, double GroundDistance) const
        {
            // 放完后准星可能改为命中新件。视角和人物都没动时不能顺势再造一件。
            if (Preview.Aim.Equals(Last.Aim, .02) && Preview.Eye.Equals(Last.Eye, 25.)) return false;
            return !SameSite(Last, Preview) && (GroundDistance == 0. ||
                FVector::DistSquared(Preview.Hit, Last.Hit) >= FMath::Square(GroundDistance));
        }

        static bool SamePlacement(const FGHBuildRequest& Shown, const FGHBuildRequest& Current)
        {
            // 单击确认和拖放还须核对预览版本、报价与输入，允许准星在同一槽内移动。
            return Shown.Action == Current.Action && Shown.Revision == Current.Revision &&
                Shown.TerrainRevision == Current.TerrainRevision && Shown.PlacementRevision == Current.PlacementRevision &&
                Shown.InventoryRevision == Current.InventoryRevision && Shown.WallDefinitionId == Current.WallDefinitionId &&
                Shown.WallCatalogVersion == Current.WallCatalogVersion && Shown.TargetId == Current.TargetId &&
                Shown.Turns == Current.Turns && Shown.bFreeGround == Current.bFreeGround && Shown.LiftSteps == Current.LiftSteps &&
                Shown.BlockTool == Current.BlockTool && Shown.BlockMaterial == Current.BlockMaterial &&
                Shown.StartCell == Current.StartCell && Shown.EndCell == Current.EndCell && SameSite(Shown, Current);
        }

    private:
        static bool SameSite(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return A.Kind == B.Kind && A.Level == B.Level && A.HostId == B.HostId && A.Slot == B.Slot &&
                A.Offset == B.Offset && A.ExpectedRotation == B.ExpectedRotation && A.ExpectedFloor.Equals(B.ExpectedFloor, 1.);
        }

        int32 PendingId = 0, HeldId = 0;
        double ReplyDeadline = 0., Next = 0.;
        FGHBuildRequest Last;
    };
}
