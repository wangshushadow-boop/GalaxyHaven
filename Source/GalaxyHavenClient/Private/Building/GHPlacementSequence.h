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

        // 超时只允许查询原操作号，不能凭时间或无关操作解除确认锁。
        bool Poll(const FGHBuildReply& Reply, int32 SceneRevision, int32 InventoryRevision, double Now)
        {
            if (!PendingId) return false;
            const bool bCurrent = Reply.Operation == PendingId;
            // 成功或过期都要等现场和库存同步。
            const bool bSynced = SceneRevision >= Reply.Revision &&
                (!Reply.InventoryRevision || InventoryRevision >= Reply.InventoryRevision);
            if (bCurrent && (bSynced ||
                (Reply.Result != EPlacement::Ready && Reply.Result != EPlacement::Stale)))
            {
                PendingId = 0;
                return false;
            }
            if (Now < ReplyDeadline) return false;
            ReplyDeadline = Now + 2.;
            return !bCurrent;
        }

        static bool SamePlacement(const FGHBuildRequest& Shown, const FGHBuildRequest& Current)
        {
            // 单击确认和拖放还须核对预览版本、报价与输入，允许准星在同一槽内移动。
            return Shown.Action == Current.Action && Shown.Revision == Current.Revision &&
                Shown.FaceOffset == Current.FaceOffset &&
                Shown.TerrainRevision == Current.TerrainRevision && Shown.PlacementRevision == Current.PlacementRevision &&
                Shown.InventoryRevision == Current.InventoryRevision &&
                Shown.Twist.Equals(Current.Twist,1.e-6) && Shown.bFreeAlign == Current.bFreeAlign &&
                Shown.bManualRotation == Current.bManualRotation &&
                Shown.bAutoStock == Current.bAutoStock && Shown.bCutStart == Current.bCutStart &&
                Shown.LengthCm == Current.LengthCm && Shown.Layers == Current.Layers &&
                Shown.SeamsCm == Current.SeamsCm && Shown.SegmentMaterials == Current.SegmentMaterials &&
                Shown.PartitionDigest == Current.PartitionDigest &&
                Shown.TargetId == Current.TargetId &&
                Shown.Turns == Current.Turns &&
                Shown.BlockTool == Current.BlockTool && SameSite(Shown, Current);
        }

    private:
        static bool SameSite(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return A.Pattern == B.Pattern && A.EndOffset == B.EndOffset &&
                A.Spec == B.Spec && A.LocalCm == B.LocalCm && A.LinkId == B.LinkId && A.SupportDigest == B.SupportDigest &&
                A.Kind == B.Kind && A.HostId == B.HostId &&
                A.ExpectedFloor.Equals(B.ExpectedFloor, 1.);
        }

        int32 PendingId = 0;
        double ReplyDeadline = 0.;
    };
}
