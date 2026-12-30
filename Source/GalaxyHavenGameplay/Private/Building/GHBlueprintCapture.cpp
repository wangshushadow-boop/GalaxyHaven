#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildingGrid.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildGeometry.h"
#include "Building/GHPartShape.h"

namespace GH::Building
{
    // 按展开为六个坐标的余盒计预算，避免紧凑体素解码后超出几何处理上限。
    static constexpr int32 MaxDesignBoxes = MaxDesignBytes/(6*sizeof(double));

    FPiece Blueprint::GeometryOnly(const FPiece& Source)
    {
        auto P = Geometry::PlacedShape(Source,Source.DesignShape());
        P.HostId = Source.HostId;
        P.LinkId = Source.LinkId;
        P.ExtraSupports = Source.ExtraSupports;
        return P;
    }

    // 采集和替换只保留新设计内部的引用。接点按原顺序向前收紧，不覆盖尚未读取的编号。
    void Blueprint::RemapPart(FPiece& P, const TMap<int32,int32>& Ids)
    {
        P.Id = Ids.FindChecked(P.Id);
        P.FloorId = Ids.FindRef(P.FloorId);
        P.RemapSupports([&](int32 Id){ return Ids.FindRef(Id); });
    }

    EPlacement Blueprint::ValidateLayout(const FBlueprintDesign& Design)
    {
        const int32 Count = Design.Parts.Num();
        if (Count > MaxDesignParts) return EPlacement::Limit;
        if (!Design.CanPlace() || !ValidGroups(Design)) return EPlacement::Invalid;
        int32 Boxes = MaxDesignBoxes;
        for (int32 I = 0; I < Count; ++I)
        {
            const auto& P = Design.Parts[I];
            Boxes -= P.Drill.NumBoxes();
            if (Boxes < 0) return EPlacement::Limit;
            if (P.Id != I+1 || P.FloorId < 0 || P.FloorId > Count ||
                !P.Fixed() || !P.Intact() || P.Body.IsValid() || !Validation::ValidPlacement(P,true) ||
                P.Floor.GetLocation().GetAbsMax() > MAX_int32-1024 ||
                !Module::ValidCenter(P.Pose().GetLocation()))
                return EPlacement::Invalid;
            if (P.FloorId && Design.Parts[P.FloorId-1].FloorId != P.FloorId) return EPlacement::Invalid;
            if (!Validation::ValidSupports(P,[Count](int32 Id){ return Id <= Count; })) return EPlacement::Invalid;
        }
        return EPlacement::Ready;
    }

    EPlacement ValidateBlueprint(const FBlueprintDesign& Design)
    {
        const auto Status = Blueprint::ValidateLayout(Design);
        if (Status != EPlacement::Ready) return Status;
        // 个人设计允许悬挂件、缺少外部支撑和闭环连接。实际支撑只在现场重算。
        return Validation::HasDuplicate({},Design.Parts) ? EPlacement::Occupied : EPlacement::Ready;
    }

    EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts, TConstArrayView<int32> Ids, int32 BaseId,
        FBlueprintDesign& Out, TArray<int32>* OutIndices, const FBuildingGrid* Grid)
    {
        if (Ids.Num() > MaxDesignParts) return EPlacement::Limit;
        if (BaseId <= 0 || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        // 基准件固定在首位，输入选中顺序不会改变保存文件及成员索引。
        TArray<int32> Indices(Ids.GetData(),Ids.Num());
        Indices.Sort([BaseId](int32 A, int32 B){
            return A != B && (A == BaseId || (B != BaseId && A < B));
        });
        TMap<int32,int32> Map;
        Map.Reserve(Indices.Num());
        for (int32 I = 0; I < Indices.Num(); ++I)
        {
            const int32 Id = Indices[I];
            if (Id <= 0 || Map.Contains(Id)) return EPlacement::Invalid;
            Map.Add(Id,I+1);
        }
        // 现场已有编号索引。单独传入的设计成员不要求按编号排列。
        if (Grid && Grid->Num() == WorldParts.Num())
        {
            for (int32& Id : Indices)
            {
                const int32 Slot = Grid->FindSlot(Id);
                Id = WorldParts.IsValidIndex(Slot) && WorldParts[Slot].Id == Id && WorldParts[Slot].Fixed() ?
                    Slot : INDEX_NONE;
            }
        }
        else
        {
            Indices.Init(INDEX_NONE,Ids.Num());
            for (int32 I = 0; I < WorldParts.Num(); ++I)
                if (WorldParts[I].Fixed())
                    if (const int32* LocalId = Map.Find(WorldParts[I].Id)) Indices[*LocalId-1] = I;
        }
        if (Indices[0] == INDEX_NONE || !WorldParts[Indices[0]].Floor.IsValid()) return EPlacement::Stale;
        const auto& Base = WorldParts[Indices[0]].Floor;
        FBlueprintDesign Result;
        Result.Parts.Reserve(Indices.Num());
        int32 Paths = MaxPathEntries, Edges = MaxSupportEntries, Boxes = MaxDesignBoxes;
        for (int32 Index : Indices)
        {
            if (Index == INDEX_NONE) return EPlacement::Stale;
            const auto& P = WorldParts[Index];
            if (P.Kind != EPart::Module || !P.Floor.IsValid()) return EPlacement::Invalid;
            Paths -= P.AssemblyPath.Num();
            Edges -= P.ExtraSupports.Num();
            Boxes -= P.DesignShape().NumBoxes();
            if (Paths < 0 || Edges < 0 || Boxes < 0) return EPlacement::Limit;
            auto& Local = Result.Parts.Add_GetRef(Blueprint::GeometryOnly(P));
            Blueprint::RemapPart(Local,Map);
            Local.Floor = P.Floor.GetRelativeTransform(Base);
        }
        const auto Groups = Blueprint::CaptureGroups(WorldParts,Indices,Result);
        if (Groups != EPlacement::Ready) return Groups;
        const auto Status = ValidateBlueprint(Result);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Result);
        if (OutIndices) *OutIndices = MoveTemp(Indices);
        return EPlacement::Ready;
    }
}
