#pragma once

#include "Building/GHBuildRequest.h"

namespace GH::Building
{
    // 拖放、蓝图和普通放置共用一个待回执操作号。换件或取消未发出的选区不会清除该回执。
    class FPlacementSequence
    {
    public:
        int32 Pending() const { return PendingId; }
        double Deadline() const { return ReplyDeadline; }

        void Await(int32 Operation, double Until)
        {
            PendingId = Operation;
            ReplyDeadline = Until;
        }

        void Finish(int32 Operation)
        {
            if (PendingId == Operation) PendingId = 0;
        }

        void Poll(const FGHBuildReply& Reply, int32 SceneRevision, double Now)
        {
            if (!PendingId) return;
            // 成功回执和场景增量可能乱序。两者到齐后才放行下一件。
            if (Reply.Operation == PendingId && Reply.Result == EPlacement::Ready && SceneRevision >= Reply.Revision)
                PendingId = 0;
            else if (Reply.Operation > PendingId || (Reply.Operation == PendingId && Reply.Result != EPlacement::Ready) ||
                Now >= ReplyDeadline)
                PendingId = 0;
        }

        static bool SamePlacement(const FGHBuildRequest& Shown, const FGHBuildRequest& Current)
        {
            // 单击确认和拖放还须核对预览版本、报价与输入，允许准星在同一槽内移动。
            return Shown.Action == Current.Action && Shown.Revision == Current.Revision &&
                Shown.PreferredLevel == Current.PreferredLevel && Shown.PreferredSlot == Current.PreferredSlot &&
                Shown.Rotation == Current.Rotation &&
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
            return A.Recipe == B.Recipe && A.EndOffset == B.EndOffset &&
                A.Spec == B.Spec && A.LocalCm == B.LocalCm && A.LinkId == B.LinkId && A.SupportDigest == B.SupportDigest &&
                A.Kind == B.Kind && A.Level == B.Level && A.HostId == B.HostId && A.Slot == B.Slot &&
                A.Offset == B.Offset && A.ExpectedRotation == B.ExpectedRotation && A.ExpectedFloor.Equals(B.ExpectedFloor, 1.);
        }

        int32 PendingId = 0;
        double ReplyDeadline = 0.;
    };
}
