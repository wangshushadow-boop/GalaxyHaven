#include "Building/GHVoxelDrill.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildingState.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHSupportIndex.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"

namespace GH::Building::VoxelDrill
{
    // 选接头依赖分组和片序。面积相同的两个断口也可能对应不同的玩家操作。
    static bool SameJoint(const FPiece& LowerA, const FPiece& UpperA, const FPiece& LowerB, const FPiece& UpperB)
    {
        Module::FContactGroups A, B;
        Module::ContactGroups(LowerA,UpperA,A);
        Module::ContactGroups(LowerB,UpperB,B);
        return A == B;
    }

    static bool SameJoints(const TArray<FPiece>& Parts, const FBuildingGrid& Grid, const FPiece& A, const FPiece& B)
    {
        if (A.bRemoved || B.bRemoved) return A.bRemoved == B.bRemoved;
        for (int32 K = 0; K < A.SupportCount(); ++K)
        {
            const int32 I = Grid.FindSlot(A.SupportAt(K));
            if (I != INDEX_NONE && Parts[I].Fixed() && !SameJoint(Parts[I],A,Parts[I],B)) return false;
        }
        TSet<int32> Uppers;
        Grid.CollectUppers(A.Id,Uppers);
        for (int32 I : Uppers)
            if (Parts[I].Fixed() && !SameJoint(A,Parts[I],B,Parts[I])) return false;
        return true;
    }

    int32 CompareScene(const FPiece& Source, FPiece& Reference, FPiece& Rebuilt)
    {
        if (!IsInGameThread() || !Source.Fixed()) return -1;
        const auto* Body = Source.Body.Get();
        const auto* World = Body && Body->IsRegistered() ? Body->GetWorld() : nullptr;
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        if (!Game || !Game->Structures().IsReady()) return -1;
        const auto& State = Game->Structures();
        const auto& Parts = State.Pieces();
        const int32 Slot = Body->PieceIndex;
        if (!Parts.IsValidIndex(Slot) || Parts[Slot].Body.Get() != Body ||
            !Source.CanReuseBody(Parts[Slot]) || Source.FloorId != Parts[Slot].FloorId ||
            !Source.Floor.Equals(Parts[Slot].Floor,0.)) return -1;

        // 两份副本仅钻孔形状可能不同。完全相同时无需重复现场查询与承载结算。
        if (Reference.Drill == Rebuilt.Drill) return 0;
        for (FPiece* Part : {&Reference,&Rebuilt})
        {
            Part->bRemoved = !Part->BoxCount();
            Part->Contacts = Part->bRemoved ? 0 : Module::GroundContacts(*World,*Part);
        }
        int32 Diff = (Reference.Contacts != Rebuilt.Contacts || Reference.Anchored() != Rebuilt.Anchored()) ? 1 : 0;
        FBuildingGrid Local;
        const auto* Grid = State.Grid();
        if (!Grid)
        {
            Local.Reset(Parts);
            Grid = &Local;
        }
        if (!SameJoints(Parts,*Grid,Reference,Rebuilt)) Diff |= 2;

        // 只借用现场与网格。不给求解器传入正式接头缓存，各自记录逐轮断裂摘要。
        struct FTrial
        {
            FStructureEdit Edit;
            TArray<TArray<int32>> Groups;
            Baseline::FSample Sample;
        } A, B;
        const FLoadRules Rules(CapacityScale(*World));
        const auto Prepare = [&](const FPiece& P, FTrial& Trial)
        {
            TGuardValue<Baseline::FSample*> Guard(Baseline::FSample::Current,&Trial.Sample);
            Trial.Edit.Add(Slot,P);
            return PrepareStock(Parts,Grid,Trial.Edit,Rules,Trial.Groups);
        };
        if (!Prepare(Reference,A) || !Prepare(Rebuilt,B)) return Diff | 8;
        if (A.Sample.Rounds != B.Sample.Rounds || A.Sample.Fracture != B.Sample.Fracture ||
            A.Edit.Changed != B.Edit.Changed || A.Groups != B.Groups) return Diff | 4;
        for (int32 I = 0; I < A.Edit.Pending.Num(); ++I)
        {
            const auto& X = A.Edit.Pending[I];
            const auto& Y = B.Edit.Pending[I];
            // 撤锚已经计入逐轮摘要，原始接地盒数的差异只记在接地位。
            if (X.Id != Y.Id || X.bRemoved != Y.bRemoved || X.GroupId != Y.GroupId ||
                X.BrokenSupports != Y.BrokenSupports || X.BrokenFaces != Y.BrokenFaces) return Diff | 4;
        }
        return Diff;
    }
}
#endif
