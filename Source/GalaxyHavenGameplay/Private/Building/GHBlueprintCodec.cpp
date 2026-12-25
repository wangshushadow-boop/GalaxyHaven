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

        bool SerializeDesign(FArchive& Ar, FBlueprintDesign& Design)
        {
            auto& Items = Design.Parts;
            uint16 Version = Blueprint::Format, Catalog = Blueprint::Catalog;
            int32 Count = Items.Num();
            Ar << Version << Catalog << Count;
            if (Ar.IsError() || Version != Blueprint::Format || Catalog != Blueprint::Catalog ||
                Count <= 0 || Count > MaxDesignParts ||
                !Blueprint::HasBytes(Ar,int64(Count)*32+8)) return false;
            if (Ar.IsLoading()) Items.SetNum(Count);
            int32 Supports = MaxSupportEntries;
            for (int32 I = 0; I < Count; ++I)
            {
                auto& P = Items[I];
                uint8 Type = 0;
                if (Ar.IsSaving())
                    while (Type < UE_ARRAY_COUNT(Types) && Types[Type] != P.Kind) ++Type;
                int32 Root = P.FloorId, Host = P.HostId, Link = P.LinkId;
                uint8 Slot = uint8(P.Slot);
                uint8 Flags = uint8(P.bStone) | (uint8(P.bDoorFrame)<<1) | (uint8(P.bLeftStairs)<<2) |
                    (P.Cells.IsEmpty() ? 0 : 8) | (uint8(P.Surface) << 4);
                const auto Location = P.Floor.GetLocation();
                int32 X = FMath::RoundToInt(Location.X / 400.), Y = FMath::RoundToInt(Location.Y / 400.);
                int32 Z = FMath::RoundToInt(Location.Z);
                if (P.Kind == EPart::Module)
                {
                    X = FMath::RoundToInt(Location.X);
                    Y = FMath::RoundToInt(Location.Y);
                }
                int16 U = int16(P.Offset.X), V = int16(P.Offset.Y);
                Ar << Type << Root << Host << Link << Slot << P.Level << P.Rotation << X << Y << U << V << Flags;
                if (Ar.IsError() || Type >= UE_ARRAY_COUNT(Types)) return false;
                const bool bModule = Types[Type] == EPart::Module;
                if (bModule) Ar << Z;
                if (Ar.IsError() || Root < 0 || Root > I+1 || Link < 0 || Link > I ||
                    Host < 0 || Host > I || Slot >= 8 || !ValidLevel(Types[Type], P.Level) || P.Rotation >= 24 ||
                    (!bModule && (FMath::Abs(int64(X)) > MAX_int32 / 400 || FMath::Abs(int64(Y)) > MAX_int32 / 400)) || U < -200 || U > 200 || V < -200 || V > 200)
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
                    P.Floor.SetTranslation(bModule ? FVector(X,Y,Z) : FVector(X*400,Y*400,0));
                    P.bStone = (Flags & 1) != 0;
                    P.Surface = EGHWallSurface(Flags >> 4);
                    P.bDoorFrame = (Flags & 2) != 0;
                    P.bLeftStairs = (Flags & 4) != 0;
                }
                if (P.Kind == EPart::Module)
                {
                    Ar << P.Spec.Shape << P.Spec.Material << P.Spec.Finish << P.LocalCm;
                    // 0 表示这一项由外接端口补齐，内部接点只能指向已出现的成员。
                    if (Ar.IsError() || P.Level || Module::Cost(P.Spec) <= 0 ||
                        !Blueprint::ArchiveIds(Ar,P.ExtraSupports,Supports)) return false;
                    for (int32 Id : P.ExtraSupports)
                        if (Id < 0 || Id > I) return false;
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
            // 先限制所有可变长字段再分配。层级与端口只持有设计内编号。
            int32 Groups = Design.Groups.Num(), Sockets = Design.Sockets.Num();
            Ar << Groups << Sockets;
            if (Ar.IsError() || Groups < 0 || Groups > MaxDesignGroups || Sockets < 0 ||
                Sockets > MaxDesignSockets || !Blueprint::HasBytes(Ar,int64(Groups)*8+int64(Sockets)*24))
                return false;
            if (Ar.IsLoading())
            {
                Design.Groups.SetNum(Groups);
                Design.Sockets.SetNum(Sockets);
            }
            int32 Remaining = Count;
            for (int32 I = 0; I < Groups; ++I)
            {
                auto& G = Design.Groups[I];
                Ar << G.Parent;
                if (Ar.IsError() || G.Parent < 0 || G.Parent > I ||
                    !Blueprint::ArchiveIds(Ar,G.Members,Remaining)) return false;
                for (int32 Id : G.Members)
                    if (Id <= 0 || Id > Count) return false;
            }
            for (auto& Socket : Design.Sockets)
            {
                Ar << Socket.Member << Socket.Port << Socket.Endpoint << Socket.TopCm;
                if (Ar.IsError() || Socket.Member <= 0 || Socket.Member > Count ||
                    Socket.Port <= 0 || Socket.Port > Sockets || Socket.Endpoint < 0 ||
                    Socket.Endpoint > Items[Socket.Member-1].ExtraSupports.Num()+1) return false;
            }
            return !Ar.IsError();
        }
    }

    bool EncodeBlueprint(const FBlueprintDesign& Design, TArray<uint8>& Data)
    {
        if (Design.Parts.Num() > MaxDesignParts || ValidateBlueprint(Design) != EPlacement::Ready) return false;
        auto Copy = Design;
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!SerializeDesign(Writer,Copy) || Bytes.Num() > MaxDesignBytes) return false;
        Data = MoveTemp(Bytes);
        return true;
    }

    bool DecodeBlueprint(const TArray<uint8>& Data, FBlueprintDesign& Design)
    {
        if (Data.IsEmpty() || Data.Num() > MaxDesignBytes) return false;
        FMemoryReader Reader(Data);
        FBlueprintDesign Result;
        if (!SerializeDesign(Reader,Result) || Reader.Tell() != Data.Num() ||
            ValidateBlueprint(Result) != EPlacement::Ready) return false;
        Design = MoveTemp(Result);
        return true;
    }
}
