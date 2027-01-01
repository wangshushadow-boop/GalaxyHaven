#pragma once

#include "Action/GHActorIntent.h"
#include "Building/GHBuildRequest.h"
#include "UObject/ObjectKey.h"

class AGHPlanetCharacter;
class APlayerController;

namespace GH::Building
{
    // 拖放、蓝图和普通放置共用一个待回执操作号。换件或取消未发出的选区不会清除该回执。
    class FPlacementSequence
    {
    public:
        enum class EStatus { Waiting, Querying, Syncing, Finished, Replaced };

        static bool InCoverage(const AGHPlanetCharacter& Pawn, const FGHBuildRequest& Request);
        int32 Submit(AGHPlanetCharacter& Pawn, const FGHBuildRequest& Request);
        void Update(const AGHPlanetCharacter& Pawn, APlayerController* Player);
        int32 Pending() const { return Phase == EStatus::Finished ? 0 : Id; }
        EStatus Status(int32 Operation, FObjectKey Character) const
        {
            return Id == Operation && SubmittedBy == Character ? Phase : EStatus::Replaced;
        }
        EPlacement Result() const { return Outcome; }

        void Await(int32 Operation, double Until, FObjectKey Character)
        {
            Id = Operation;
            SubmittedBy = Character;
            Phase = EStatus::Waiting;
            ReplyDeadline = Until;
        }

        void Discard(int32 Operation, FObjectKey Character)
        {
            if (Status(Operation, Character) != EStatus::Replaced) Id = 0;
        }

        // 超时只允许查询原操作号，不能凭时间或无关操作解除确认锁。
        bool Poll(const FGHBuildReply& Reply, int32 SceneRevision, int32 InventoryRevision, double Now, FObjectKey Character)
        {
            if (!Pending()) return false;
            if (SubmittedBy != Character)
            {
                Id = 0;
                return false;
            }
            const bool bCurrent = Reply.Operation == Id;
            if (bCurrent)
            {
                Outcome = Reply.Result;
                const bool bWait = (Outcome == EPlacement::Ready || Outcome == EPlacement::Stale) &&
                    (SceneRevision < Reply.Revision || (Reply.InventoryRevision && InventoryRevision < Reply.InventoryRevision));
                Phase = bWait ? EStatus::Syncing : EStatus::Finished;
                if (!bWait) return false;
            }
            if (Now < ReplyDeadline) return false;
            ReplyDeadline = Now + 2.;
            if (!bCurrent) Phase = EStatus::Querying;
            return !bCurrent;
        }

        static bool SameTarget(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return A.TargetId == B.TargetId && A.CoverageGeneration == B.CoverageGeneration &&
                A.Revision == B.Revision && A.TerrainRevision == B.TerrainRevision &&
                A.InventoryRevision == B.InventoryRevision && A.PlacementRevision == B.PlacementRevision;
        }

        // 拖动期间只锁定基准，确认时才核对终点、层数与分区摘要。
        static bool SameAnchor(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return SameTarget(A,B) && A.Action == B.Action && A.Grip == B.Grip && A.SnapTargets == B.SnapTargets &&
                A.Twist.Equals(B.Twist,1.e-6) && A.Turns == B.Turns &&
                A.HostId == B.HostId && A.LinkId == B.LinkId && A.SupportDigest == B.SupportDigest &&
                A.LocalCm == B.LocalCm && A.ExpectedFloor.Equals(B.ExpectedFloor,1.);
        }

        static bool SameBatch(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return A.Pattern == B.Pattern && A.Drag.Axis == B.Drag.Axis && A.DragFace == B.DragFace && A.EndOffset == B.EndOffset &&
                A.Layers == B.Layers && A.PartitionDigest == B.PartitionDigest;
        }

        static bool SamePlacement(const FGHBuildRequest& A, const FGHBuildRequest& B)
        {
            return SameAnchor(A,B) && SameBatch(A,B) && A.Spec == B.Spec && A.Kind == B.Kind &&
                A.bAutoStock == B.bAutoStock && A.bCutStart == B.bCutStart &&
                A.LengthCm == B.LengthCm && A.SeamsCm == B.SeamsCm && A.SegmentMaterials == B.SegmentMaterials &&
                A.BlockTool == B.BlockTool;
        }

    private:
        FObjectKey SubmittedBy;
        FGHActionEpoch SubmittedEpoch;
        int32 Id = 0;
        EStatus Phase = EStatus::Waiting;
        EPlacement Outcome = EPlacement::Invalid;
        double ReplyDeadline = 0.;
    };
}
