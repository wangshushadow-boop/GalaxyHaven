#include "Building/GHBlueprintTransfer.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHPartShape.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building
{
    // 个人库和上传共用设计几何，实例损伤不进入蓝图。
    static bool ArchiveDesign(FArchive& Ar, FBlueprintDesign& Design)
    {
        uint16 Version = Blueprint::Format, Catalog = Blueprint::Catalog;
        int32 Count = Design.Parts.Num(), Groups = Design.Groups.Num();
        Ar << Version << Catalog << Count << Groups;
        if (Ar.IsError() || Version != Blueprint::Format || Catalog != Blueprint::Catalog ||
            Count <= 0 || Count > MaxDesignParts || Groups < 0 || Groups > MaxDesignGroups ||
            !Blueprint::HasBytes(Ar,Count*Blueprint::BasePartBytes+int64(Groups)*8)) return false;
        if (Ar.IsLoading())
        {
            Design.Parts.SetNum(Count);
            Design.Groups.SetNum(Groups);
        }
        int32 Remaining = MaxSupportEntries;
        for (int32 I = 0; I < Count; ++I)
        {
            auto& P = Design.Parts[I];
            if (Ar.IsLoading())
            {
                P.Kind = EPart::Module;
                P.Id = I+1;
            }
            auto& S = P.Spec;
            Ar << S.Shape << S.Material << S.Finish << S.StartCm << S.EndCm;
            Ar << P.Floor << P.LocalCm << P.SubCm << P.Rotation << P.Twist;
            Ar << P.FloorId << P.HostId << P.LinkId;
            if (Ar.IsError() || !Module::ValidSpec(S) || !P.Drill.Serialize(Ar) ||
                !Blueprint::ArchiveIds(Ar,P.ExtraSupports,Remaining))
                return false;
        }
        Remaining = Count;
        for (int32 I = 0; I < Groups; ++I)
        {
            auto& G = Design.Groups[I];
            Ar << G.Parent;
            if (Ar.IsError() || G.Parent < 0 || G.Parent > I ||
                !Blueprint::ArchiveIds(Ar,G.Members,Remaining)) return false;
        }
        return !Ar.IsError();
    }

    bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data, FBlueprintDesign* OutLayout)
    {
        if (ValidateBlueprint(Design) != EPlacement::Ready) return false;
        FBlueprintDesign Copy;
        Copy.Groups = Design.Groups;
        Copy.Parts.Reserve(Design.Parts.Num());
        for (const auto& Part : Design.Parts) Copy.Parts.Add(Blueprint::GeometryOnly(Part));
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!ArchiveDesign(Writer,Copy) || Bytes.Num() > MaxDesignBytes) return false;
        Data = MoveTemp(Bytes);
        if (OutLayout) *OutLayout = MoveTemp(Copy);
        return true;
    }

    bool DecodeBlueprint(TConstArrayView<uint8> Data, FBlueprintDesign& Design)
    {
        if (Data.IsEmpty() || Data.Num() > MaxDesignBytes) return false;
        FMemoryReaderView Reader(MakeMemoryView(Data));
        FBlueprintDesign Result;
        if (!ArchiveDesign(Reader,Result) || Reader.Tell() != Data.Num() ||
            ValidateBlueprint(Result) != EPlacement::Ready) return false;
        Design = MoveTemp(Result);
        return true;
    }
}
