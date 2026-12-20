#include "Building/GHBlueprintTypes.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace GH::Building
{
    // 网络与本地文件只接受有限模板。线上的种类码保持稳定，新增 EPart 不自动开放。
    namespace
    {
        constexpr EPart Types[] = {EPart::Foundation, EPart::Wall, EPart::Post, EPart::Beam,
            EPart::Roof, EPart::Deck, EPart::StairDeck, EPart::Stairs, EPart::Decor};
        constexpr uint16 SurfaceFormat = 2, RecipeFormat = 3;

        bool SerializeDesign(FArchive& Ar, TArray<FPiece>& Items)
        {
            // 原样保存无配方编号的旧模板。第三版仅为加固墙写入配方，不保存价格。
            uint16 Version = 1;
            if (Ar.IsSaving())
                for (const auto& P : Items)
                {
                    if (P.WallDefinitionId) { Version = RecipeFormat; break; }
                    if (P.Surface != EGHWallSurface::Stone) Version = SurfaceFormat;
                }
            uint8 Count = uint8(Items.Num());
            Ar << Version << Count;
            if (Ar.IsError() || (Version < 1 || Version > RecipeFormat) || !Count || Count > 64) return false;
            if (Ar.IsLoading()) Items.SetNum(Count);
            for (int32 I = 0; I < Count; ++I)
            {
                auto& P = Items[I];
                uint8 Type = 0;
                if (Ar.IsSaving())
                    while (Type < UE_ARRAY_COUNT(Types) && Types[Type] != P.Kind) ++Type;
                uint8 Root = uint8(P.FloorId), Host = uint8(P.HostId), Slot = uint8(P.Slot);
                uint8 Flags = uint8(P.bStone) | (uint8(P.bDoorFrame)<<1) | (uint8(P.bLeftStairs)<<2) |
                    (P.Cells.IsEmpty() ? 0 : 8) | (uint8(P.Surface) << 4);
                const auto Location = P.Floor.GetLocation();
                int8 X = int8(Location.X / 400.), Y = int8(Location.Y / 400.);
                int16 U = int16(P.Offset.X), V = int16(P.Offset.Y);
                Ar << Type << Root << Host << Slot << P.Level << P.Rotation << X << Y << U << V << Flags;
                if (Ar.IsError() || Type >= UE_ARRAY_COUNT(Types) || (Version == 1 && Flags > 15) || !Root || Root > Count ||
                    Host > I || Slot >= 8 || P.Level > 1 || P.Rotation >= 24 ||
                    X < -1 || X > 1 || Y < -1 || Y > 1 || U < -200 || U > 200 || V < -200 || V > 200)
                    return false;
                if (Ar.IsLoading())
                {
                    P.Id = I+1;
                    P.Kind = Types[Type];
                    P.FloorId = Root;
                    P.HostId = Host;
                    P.Slot = Slot;
                    P.Offset = FIntPoint(U,V);
                    P.Floor.SetTranslation(FVector(X*400,Y*400,0));
                    P.bStone = (Flags & 1) != 0;
                    P.Surface = EGHWallSurface(Flags >> 4);
                    P.bDoorFrame = (Flags & 2) != 0;
                    P.bLeftStairs = (Flags & 4) != 0;
                }
                if (Version == RecipeFormat && P.bStone)
                {
                    Ar << P.WallDefinitionId;
                    if (Ar.IsError() || P.WallDefinitionId <= 0) return false;
                }
                if (Flags & 8)
                {
                    if (P.Kind != EPart::Wall) return false;
                    if (Ar.IsLoading())
                    {
                        P.WallId = P.Id;
                        P.Cells.SetNumZeroed(Wall::Count);
                    }
                    if (P.Cells.Num() != Wall::Count) return false;
                    for (int32 J = 0; J < Wall::Count; J += 8)
                    {
                        uint8 Bits = 0;
                        const int32 N = FMath::Min(Wall::Count-J,8);
                        if (Ar.IsSaving())
                            for (int32 B = 0; B < N; ++B) Bits |= P.Cells[J+B] << B;
                        Ar << Bits;
                        if (Ar.IsError() || (Bits >> N)) return false;
                        if (Ar.IsLoading())
                            for (int32 B = 0; B < N; ++B) P.Cells[J+B] = (Bits >> B) & 1;
                    }
                }
            }
            return !Ar.IsError();
        }
    }

    bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data)
    {
        if (ValidateBlueprint(Design) != EPlacement::Ready) return false;
        auto Parts = Design.Parts;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!SerializeDesign(Writer,Parts)) return false;
        Data = MoveTemp(Bytes);
        return true;
    }

    bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design)
    {
        if (Data.IsEmpty() || Data.Num() > 32768) return false;
        FMemoryReader Reader(Data);
        FBlueprintDesign Result;
        if (!SerializeDesign(Reader,Result.Parts) || Reader.Tell() != Data.Num() ||
            ValidateBlueprint(Result) != EPlacement::Ready) return false;
        Design = MoveTemp(Result);
        return true;
    }
}
