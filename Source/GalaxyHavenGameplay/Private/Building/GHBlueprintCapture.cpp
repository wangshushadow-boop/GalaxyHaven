#include "Building/GHAssemblyGroups.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"

namespace GH::Building
{
    FPiece Blueprint::GeometryOnly(const FPiece& Source)
    {
        FPiece P;
        P.Kind = EPart::Module;
        P.Id = Source.Id;
        P.FloorId = Source.FloorId;
        P.Floor = Source.Floor;
        P.HostId = Source.HostId;
        P.LinkId = Source.LinkId;
        P.ExtraSupports = Source.ExtraSupports;
        P.Spec = Source.Spec;
        P.LocalCm = Source.LocalCm;
        P.SubCm = Source.SubCm;
        P.Rotation = Source.Rotation;
        P.Twist = Source.Twist;
        return P;
    }

    EPlacement Blueprint::ValidateLayout(const FBlueprintDesign& Design)
    {
        const int32 Count = Design.Parts.Num();
        if (Count > MaxDesignParts) return EPlacement::Limit;
        if (!Design.CanPlace() || !ValidGroups(Design)) return EPlacement::Invalid;
        for (int32 I = 0; I < Count; ++I)
        {
            const auto& P = Design.Parts[I];
            if (P.Id != I+1 || P.FloorId < 0 || P.FloorId > Count ||
                !P.Fixed() || P.Drill.Edited() || !P.Drill.Boxes.IsEmpty() || P.Body.IsValid() ||
                !P.BrokenSupports.IsEmpty() || !P.BrokenFaces.IsEmpty() || P.ModuleDamage ||
                !Module::ValidSpec(P.Spec) ||
                P.Rotation >= 24 || !P.Twist.IsNormalized() || P.Twist.ContainsNaN() ||
                P.SubCm.ContainsNaN() || P.SubCm.GetAbsMax() > .5+UE_DOUBLE_SMALL_NUMBER ||
                P.LocalCm.GetMin() < MIN_int32+1024 || P.LocalCm.GetMax() > MAX_int32-1024 ||
                !P.Floor.IsValid() || !P.Floor.GetScale3D().Equals(FVector::OneVector,0.) ||
                P.Floor.GetLocation().GetAbsMax() > MAX_int32-1024 ||
                P.Pose().GetLocation().GetAbsMax() > MAX_int32-1024)
                return EPlacement::Invalid;
            if (P.FloorId && Design.Parts[P.FloorId-1].FloorId != P.FloorId) return EPlacement::Invalid;
            if ((!P.HostId && P.LinkId) || (!P.LinkId && !P.ExtraSupports.IsEmpty())) return EPlacement::Invalid;
            TSet<int32> Seen;
            for (int32 J = 0; J < P.SupportCount(); ++J)
            {
                const int32 Id = P.SupportAt(J);
                if (Id <= 0 || Id > Count || Id == P.Id || Seen.Contains(Id)) return EPlacement::Invalid;
                Seen.Add(Id);
            }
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

    EPlacement CaptureBlueprint(const TArray<FPiece>& WorldParts, const TArray<int32>& Ids, int32 BaseId,
        FBlueprintDesign& Out, TArray<FPiece>& Built)
    {
        if (Ids.Num() > MaxDesignParts) return EPlacement::Limit;
        if (BaseId <= 0 || !Ids.Contains(BaseId)) return EPlacement::NeedFloor;
        TMap<int32,const FPiece*> Selected;
        for (const int32 Id : Ids)
        {
            if (Id <= 0 || Selected.Contains(Id)) return EPlacement::Invalid;
            Selected.Add(Id,nullptr);
        }
        for (const auto& P : WorldParts)
            if (P.Fixed())
                if (auto* Found = Selected.Find(P.Id)) *Found = &P;
        const auto* Base = Selected[BaseId];
        if (!Base || !Base->Floor.IsValid()) return EPlacement::Stale;

        // 基准件固定在首位，输入选中顺序不会改变保存文件及成员索引。
        auto Order = Ids;
        Order.Sort([BaseId](int32 A, int32 B){
            return A != B && (A == BaseId || (B != BaseId && A < B));
        });
        TMap<int32,int32> Map;
        for (int32 I = 0; I < Order.Num(); ++I)
            Map.Add(Order[I],I+1);
        FBlueprintDesign Result;
        TArray<FPiece> Original;
        Original.Reserve(Order.Num());
        Result.Parts.Reserve(Order.Num());
        int32 Paths = MaxPathEntries, Edges = MaxSupportEntries;
        for (const int32 Id : Order)
        {
            const auto* P = Selected[Id];
            if (!P) return EPlacement::Stale;
            if (P->Kind != EPart::Module || !P->Floor.IsValid()) return EPlacement::Invalid;
            Paths -= P->AssemblyPath.Num();
            Edges -= P->ExtraSupports.Num();
            if (Paths < 0 || Edges < 0) return EPlacement::Limit;
            Original.Add(*P);
            auto Local = Blueprint::GeometryOnly(*P);
            Local.Id = Map.FindChecked(Id);
            Local.FloorId = Map.FindRef(P->FloorId);
            Local.Floor = P->Floor.GetRelativeTransform(Base->Floor);
            Local.HostId = Local.LinkId = 0;
            Local.ExtraSupports.Reset();
            // 选区外的支撑不成为模板身份，既不强拉入构件，也不保留可授权现场的编号。
            for (int32 J = 0; J < P->SupportCount(); ++J)
            {
                const int32 Other = Map.FindRef(P->SupportAt(J));
                if (!Other) continue;
                if (!Local.HostId) Local.HostId = Other;
                else if (!Local.LinkId) Local.LinkId = Other;
                else Local.ExtraSupports.Add(Other);
            }
            Result.Parts.Add(MoveTemp(Local));
        }
        if (!Blueprint::CaptureGroups(Original,Result)) return EPlacement::Limit;
        const auto Status = ValidateBlueprint(Result);
        if (Status != EPlacement::Ready) return Status;
        Out = MoveTemp(Result);
        Built = MoveTemp(Original);
        return EPlacement::Ready;
    }
}
