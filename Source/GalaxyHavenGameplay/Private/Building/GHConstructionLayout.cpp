#include "Building/GHConstructionInternal.h"
#include "Building/GHBuildGeometry.h"

namespace GH::Building::Construction
{
    namespace
    {
        bool Accepts(const FSelection& S)
        {
            return AcceptsRecipe(S.Mode, S.Kind) &&
                S.Turns >= 0 && S.Turns < (S.Kind == EPart::Foundation ? 24 : (S.Kind == EPart::Post && S.Mode == EGHBuildRecipe::Line ? 8 : 4));
        }

        // 只处理同一地基的一个层面，保留件从场景读取，不按完好件重造。
        class FBay
        {
        public:
            FBay(const TArray<FPiece>& InParts, const FPiece& InRoot, const FSelection& InSelection,
                int32& InLast, FConstructionPlan& InPlan)
                : Parts(InParts), Root(InRoot), S(InSelection), Last(InLast), Plan(InPlan) {}

            EPlacement Fill(uint8 Edges)
            {
                if (S.Level)
                {
                    const auto* Deck = Plate(S.Level - 1);
                    if (!Deck || !IsDeck(Deck->Kind)) return EPlacement::NeedFloor;
                    Host = Deck->Id;
                }
                switch (S.Mode)
                {
                case EGHBuildRecipe::Stairwell: return Stairwell();
                case EGHBuildRecipe::Braced:
                case EGHBuildRecipe::Frame:
                    for (int32 I = 0; I < 4; ++I) Add(EPart::Post, I);
                    // 在外圈增加一个内侧支点，给外围墙留出槽位。单格时由玩家指定方向。
                    if (S.Mode == EGHBuildRecipe::Braced && Edges)
                    {
                        int32 Side = S.Turns;
                        if (Edges != 15)
                            while (Edges & (1u << Side)) Side = (Side + 1) % 4;
                        Add(EPart::Post, 4 + Side);
                    }
                    if (S.Kind == EPart::Beam)
                        for (int32 I = 0; I < 4; ++I) Add(EPart::Beam, I);
                    break;
                case EGHBuildRecipe::Perimeter:
                    for (int32 I = 0; I < 4; ++I)
                        if (Edges & (1u << I)) Add(EPart::Wall, I);
                    break;
                case EGHBuildRecipe::Pair:
                    Add(EPart::Wall, S.Turns);
                    Add(EPart::Wall, (S.Turns+2)%4);
                    break;
                default:
                    if (S.Kind == EPart::Wall || S.Kind == EPart::Post || S.Kind == EPart::Beam) Add(S.Kind, S.Turns);
                    else if (const auto* Old = Plate(S.Level))
                    {
                        if (S.Kind == EPart::Roof ? Old->Kind != EPart::Roof : !IsDeck(Old->Kind))
                            return EPlacement::Occupied;
                        Plan.Kept.Add(*Old); // 批量补板保留已有梯口。
                    }
                    else Add(S.Kind, 0, S.Turns * 6);
                }
                return bExceeded ? EPlacement::Limit : EPlacement::Ready;
            }

        private:
            const FPiece* Plate(int32 Level) const
            {
                return Parts.FindByPredicate([&](const FPiece& P)
                {
                    return P.Fixed() && !P.LinkId && P.FloorId == Root.Id && P.Level == Level &&
                        (IsDeck(P.Kind) || P.Kind == EPart::Roof);
                });
            }

            int32 Add(EPart Kind, int32 Slot, uint8 Rotation = 0)
            {
                if (const auto* Found = Parts.FindByPredicate([&](const FPiece& P)
                {
                    return P.Fixed() && P.FloorId == Root.Id && P.Level == S.Level && P.Kind == Kind && P.Slot == Slot;
                }))
                {
                    Plan.Kept.Add(*Found);
                    return Found->Id;
                }
                // 一格框架最多同时增加八件，必须在分配每个编号之前检查余量。
                if (Plan.Added.Num() >= MaxPieces)
                {
                    bExceeded = true;
                    return 0;
                }
                auto& P = Plan.Added.AddDefaulted_GetRef();
                P.Id = ++Last;
                P.FloorId = Root.Id;
                P.Floor = Root.Floor;
                P.Level = S.Level;
                P.HostId = Host;
                P.Kind = Kind;
                P.Slot = Slot;
                P.Rotation = Rotation;
                return P.Id;
            }

            EPlacement Stairwell()
            {
                const auto* Existing = Plate(S.Level);
                if (Existing && Existing->Kind == EPart::Roof) return EPlacement::Occupied;
                if (Existing && Existing->Kind == EPart::Deck)
                {
                    const auto Result = ConvertDeck(Parts, *Existing, S.Turns, Last, Plan);
                    if (Result != EPlacement::Ready) return Result;
                    Host = Plan.Added[0].Id;
                }
                else
                {
                    if (Existing && Existing->Rotation != S.Turns*6) return EPlacement::NeedOpening;
                    if (!Existing)
                        for (int32 I = 0; I < 4; ++I) Add(EPart::Post, I);
                    Host = Add(EPart::StairDeck, 0, S.Turns * 6);
                }
                Add(EPart::Stairs, 0, S.Turns * 6);
                return bExceeded ? EPlacement::Limit : EPlacement::Ready;
            }

            const TArray<FPiece>& Parts;
            const FPiece& Root;
            const FSelection& S;
            int32& Last;
            FConstructionPlan& Plan;
            int32 Host = 0;
            bool bExceeded = false;
        };
    }

    EPlacement Expand(const TArray<FPiece>& Parts, const FPiece& Origin, const FSelection& S, FConstructionPlan& Out)
    {
        Out = {};
        if (Origin.Kind != EPart::Foundation || !Accepts(S)) return EPlacement::Invalid;
        if (!ValidLevel(S.Kind, S.Level)) return EPlacement::Invalid;
        if (S.End.X <= -MaxSide || S.End.X >= MaxSide || S.End.Y <= -MaxSide || S.End.Y >= MaxSide)
            return EPlacement::Limit;
        if ((S.Mode == EGHBuildRecipe::Line && S.End.X && S.End.Y) ||
            (S.Mode == EGHBuildRecipe::Stairwell && S.End != FIntPoint::ZeroValue)) return EPlacement::Invalid;
        const int32 MinX = FMath::Min(S.End.X,0), MaxX = FMath::Max(S.End.X,0);
        const int32 MinY = FMath::Min(S.End.Y,0), MaxY = FMath::Max(S.End.Y,0);
        int32 Last = Parts.IsEmpty() ? 0 : Parts.Last().Id;
        if (Last > MAX_int32 - MaxPieces) return EPlacement::Limit;
        for (int32 Y = MinY; Y <= MaxY; ++Y)
        for (int32 X = MinX; X <= MaxX; ++X)
        {
            const uint8 Edges = uint8(X == MaxX) | (uint8(Y == MaxY) << 1) |
                (uint8(X == MinX) << 2) | (uint8(Y == MinY) << 3);
            if (!Edges && S.Mode == EGHBuildRecipe::Perimeter) continue;
            FPiece Grid;
            if (!Geometry::SetGrid(Grid, Origin, FIntPoint(X,Y))) return EPlacement::Limit;
            const auto* Root = Parts.FindByPredicate([&](const FPiece& P)
            {
                return P.Fixed() && P.Kind == EPart::Foundation && P.Floor.Equals(Grid.Floor,.01);
            });
            if (S.Kind == EPart::Foundation)
            {
                if (Root) Out.Kept.Add(*Root);
                else
                {
                    if (!X && !Y) Grid = Origin;
                    else Grid.bSnappedRoot = true;
                    Grid.FloorId = Grid.Id = ++Last;
                    Grid.GuideId = 0;
                    Grid.GuideAxis = INDEX_NONE;
                    Grid.Body.Reset();
                    Out.Added.Add(MoveTemp(Grid));
                }
                continue;
            }
            if (!Root) return EPlacement::NeedFloor;
            const auto Result = FBay(Parts,*Root,S,Last,Out).Fill(Edges);
            if (Result != EPlacement::Ready) return Result;
        }
        return Out.Added.IsEmpty() ? EPlacement::NoChange : EPlacement::Ready;
    }
}
