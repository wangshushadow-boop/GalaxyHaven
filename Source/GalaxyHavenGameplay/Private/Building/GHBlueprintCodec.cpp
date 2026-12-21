#include "Building/GHBlueprintTransfer.h"
#include "Building/GHPartShape.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building
{
    bool Blueprint::ArchiveMask(FArchive& Ar, TArray<uint8>& Cells)
    {
        if (Ar.IsLoading()) Cells.SetNumZeroed(Wall::Count);
        if (Cells.Num() != Wall::Count) return false;
        for (int32 J = 0; J < Wall::Count; J += 8)
        {
            uint8 Bits = 0;
            const int32 N = FMath::Min(Wall::Count-J,8);
            if (Ar.IsSaving())
                for (int32 B = 0; B < N; ++B) Bits |= Cells[J+B] << B;
            Ar << Bits;
            if (Ar.IsError() || (Bits >> N)) return false;
            if (Ar.IsLoading())
                for (int32 B = 0; B < N; ++B) Cells[J+B] = (Bits >> B) & 1;
        }
        return true;
    }

    // 网络与本地文件只接受有限模板。线上的种类码保持稳定，新增 EPart 不自动开放。
    namespace
    {
        constexpr EPart Types[] = {EPart::Foundation, EPart::Wall, EPart::Post, EPart::Beam,
            EPart::Roof, EPart::Deck, EPart::StairDeck, EPart::Stairs, EPart::Decor, EPart::Module};

        bool SerializeDesign(FArchive& Ar, TArray<FPiece>& Items)
        {
            uint16 Version = Blueprint::Format, Catalog = Blueprint::Catalog;
            uint16 Count = uint16(Items.Num());
            Ar << Version << Catalog << Count;
            if (Ar.IsError() || Version != Blueprint::Format || Catalog != Blueprint::Catalog ||
                !Count || Count > MaxDesignParts) return false;
            if (Ar.IsLoading()) Items.SetNum(Count);
            for (int32 I = 0; I < Count; ++I)
            {
                auto& P = Items[I];
                uint8 Type = 0;
                if (Ar.IsSaving())
                    while (Type < UE_ARRAY_COUNT(Types) && Types[Type] != P.Kind) ++Type;
                uint16 Root = uint16(P.FloorId), Host = uint16(P.HostId), Link = uint16(P.LinkId);
                uint8 Slot = uint8(P.Slot);
                uint8 Flags = uint8(P.bStone) | (uint8(P.bDoorFrame)<<1) | (uint8(P.bLeftStairs)<<2) |
                    (P.Cells.IsEmpty() ? 0 : 8) | (uint8(P.Surface) << 4);
                const auto Location = P.Floor.GetLocation();
                int32 X = FMath::RoundToInt(Location.X / 400.), Y = FMath::RoundToInt(Location.Y / 400.);
                int16 U = int16(P.Offset.X), V = int16(P.Offset.Y);
                Ar << Type << Root << Host << Link << Slot << P.Level << P.Rotation << X << Y << U << V << Flags;
                if (Ar.IsError() || Type >= UE_ARRAY_COUNT(Types) || Root > Count || Link > I ||
                    Host > I || Slot >= 8 || !ValidLevel(Types[Type], P.Level) || P.Rotation >= 24 ||
                    FMath::Abs(int64(X)) > MAX_int32 / 400 || FMath::Abs(int64(Y)) > MAX_int32 / 400 || U < -200 || U > 200 || V < -200 || V > 200)
                    return false;
                if (Ar.IsLoading())
                {
                    P.Id = I+1;
                    P.Kind = Types[Type];
                    P.FloorId = Root;
                    P.HostId = Host;
                    P.LinkId = Link;
                    P.Slot = Slot;
                    P.Offset = FIntPoint(U,V);
                    P.Floor.SetTranslation(FVector(X*400,Y*400,0));
                    P.bStone = (Flags & 1) != 0;
                    P.Surface = EGHWallSurface(Flags >> 4);
                    P.bDoorFrame = (Flags & 2) != 0;
                    P.bLeftStairs = (Flags & 4) != 0;
                }
                if (P.Kind == EPart::Module)
                {
                    Ar << P.Spec.Shape << P.Spec.Material << P.Spec.Finish << P.LocalCm;
                    if (Ar.IsError() || P.Level || Module::Cost(P.Spec) <= 0) return false;
                }
                if (P.bStone)
                {
                    Ar << P.WallDefinitionId;
                    if (Ar.IsError() || P.WallDefinitionId <= 0) return false;
                }
                if (Flags & 8)
                {
                    if (P.Kind != EPart::Wall || !Blueprint::ArchiveMask(Ar,P.Cells)) return false;
                    if (Ar.IsLoading()) P.WallId = P.Id;
                }
            }
            return !Ar.IsError();
        }
    }

    bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data)
    {
        if (Design.Parts.Num() > MaxDesignParts || ValidateBlueprint(Design) != EPlacement::Ready) return false;
        auto Parts = Design.Parts;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!SerializeDesign(Writer,Parts) || Bytes.Num() > MaxDesignBytes) return false;
        Data = MoveTemp(Bytes);
        return true;
    }

    bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design)
    {
        if (Data.IsEmpty() || Data.Num() > MaxDesignBytes) return false;
        FMemoryReader Reader(Data);
        FBlueprintDesign Result;
        if (!SerializeDesign(Reader,Result.Parts) || Reader.Tell() != Data.Num() ||
            ValidateBlueprint(Result) != EPlacement::Ready) return false;
        Design = MoveTemp(Result);
        return true;
    }
}
