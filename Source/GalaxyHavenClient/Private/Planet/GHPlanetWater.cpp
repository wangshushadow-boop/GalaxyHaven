#include "Planet/GHPlanetWater.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTerrain.h"
#include "Planet/GHPlanetMesh.h"
#include "Algo/Reverse.h"
#include "Async/Async.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Materials/MaterialInterface.h"

namespace GH::Planet
{
    namespace
    {
        using UE::Geometry::FDynamicMesh3;
        using UE::Geometry::FIndex3i;
        constexpr double ClearanceM = .08;

        struct FWaterPoint
        {
            FVector P;
            double Depth;
        };

        using FWaterRow = TArray<FWaterPoint, TInlineAllocator<16>>;

        struct FWaterPatch
        {
            TArray<FWaterPoint> Points;
            TArray<FIndex3i> Faces;
            FBox Bounds{ForceInit};

            void Join(const FWaterRow& A, const FWaterRow& B)
            {
                const int32 First = Points.Num(), Next = First + A.Num();
                Points.Append(A);
                Points.Append(B);
                const auto Face = [&](int32 I, int32 J, int32 K)
                {
                    const FVector P = Points[I].P;
                    const double Facing = (Points[K].P - P).Cross(Points[J].P - P).Dot(P);
                    if (FMath::Abs(Facing) < .0001) return;
                    if (Facing < 0.) Swap(J, K);
                    Faces.Emplace(I, J, K);
                };
                for (int32 I = 0; I < A.Num() - 1; ++I)
                {
                    Face(First + I, Next + I, Next + I + 1);
                    Face(First + I, Next + I + 1, First + I + 1);
                }
                for (int32 I = First; I < Points.Num(); ++I)
                {
                    const auto& Point = Points[I];
                    Bounds += Point.P;
                    Bounds += Point.P - Point.P.GetSafeNormal() * (Point.Depth + .4);
                }
            }

            // 只在施工影响到水顶或原床底的插值格点时复核。回填封住水面或开挖掏空底部就裁掉相邻面。
            static bool Visible(const FHomeTerrain& Field, const FWaterPoint& Point)
            {
                const auto Changed = [&](FVector P)
                {
                    const FIntVector Base(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
                    for (int32 I = 0; I < 8; ++I)
                        if (Field.GetChanges().Contains(Base + FIntVector(I & 1, (I >> 1) & 1, I >> 2))) return true;
                    return false;
                };
                const FVector Bed = Point.P - Point.P.GetSafeNormal() * (Point.Depth + .4);
                return (!Changed(Point.P) || !Field.IsSolid(Point.P)) && (!Changed(Bed) || Field.IsSolid(Bed));
            }

            FDynamicMesh3 Mesh(const FHomeTerrain& Field) const
            {
                FDynamicMesh3 Result;
                Result.EnableAttributes();
                Result.Attributes()->EnablePrimaryColors();
                auto* Colors = Result.Attributes()->PrimaryColors();
                auto* Normals = Result.Attributes()->PrimaryNormals();
                TBitArray<> Hidden(false, Points.Num());
                bool bEdited = false;
                if (!Field.GetChanges().IsEmpty())
                    if (const auto Keys = FChunkBox::Query(Bounds, 1.))
                        Keys->Visit([&](FChunkKey Key) { bEdited |= Field.IsEdited(Key); });
                for (const auto& Point : Points)
                {
                    const int32 I = Result.AppendVertex(Point.P * 100.);
                    if (bEdited && !Visible(Field, Point)) Hidden[I] = true;
                    Normals->AppendElement(FVector3f(Point.P.GetSafeNormal()));
                    const float Depth = float(FMath::Clamp(Point.Depth / 2., 0., 1.));
                    const FLinearColor Tint = FMath::Lerp(FLinearColor(.09f, .45f, .39f),
                        FLinearColor(.015f, .115f, .24f), Depth);
                    Colors->AppendElement(FVector4f(Tint.R, Tint.G, Tint.B, Depth));
                }
                for (const auto& T : Faces)
                {
                    if (Hidden[T.A] || Hidden[T.B] || Hidden[T.C]) continue;
                    const int32 I = Result.AppendTriangle(T);
                    if (I < 0) continue;
                    Normals->SetTriangle(I, T);
                    Colors->SetTriangle(I, T);
                }
                return Result;
            }
        };

        struct FWaterSection
        {
            FVector Up, Side;
            double Bed, Width, Level;
            int32 Incoming = 0, Next = INDEX_NONE;
            bool bLake = false;

            bool Wet() const { return Level > Bed + ClearanceM; }
        };

        // 水位用星心半径。向岸边逐米采样，遇到首次露地便在最后一格内裁到岸线。
        void Shore(const FHomeTerrain& Field, const FWaterSection& S, FVector Side, int32 Count, FWaterRow& Row)
        {
            FWaterPoint Previous{S.Up * S.Level, S.Level - S.Bed};
            for (int32 I = 1; I <= Count; ++I)
            {
                const FVector Direction = (S.Up * Field.Radius() + Side * (S.Width * I / Count)).GetSafeNormal();
                const double Depth = S.Level - Field.Radius() - Field.SurfaceHeight(Direction);
                if (Depth <= 0.)
                {
                    const double T = Previous.Depth / (Previous.Depth - Depth);
                    const FVector Edge = FMath::Lerp(Previous.P, Direction * S.Level, T).GetSafeNormal() * S.Level;
                    for (; I <= Count; ++I) Row.Add({Edge, 0.});
                    break;
                }
                Previous = {Direction * S.Level, Depth};
                Row.Add(Previous);
            }
        }

        using FWaterMap = TMap<FChunkKey, FWaterPatch>;

        FWaterPatch& PatchFor(FWaterMap& Map, FVector P)
        {
            constexpr double Size = 3. * FHomeTerrain::ChunkSize;
            return Map.FindOrAdd(FChunkKey(FMath::FloorToInt(P.X / Size), FMath::FloorToInt(P.Y / Size),
                FMath::FloorToInt(P.Z / Size)));
        }

        FWaterSection BuildLake(const FHomeTerrain& Field, const FWaterReach& Lake, FWaterMap& Map)
        {
            const FVector Up = Lake.A.GetSafeNormal();
            FVector X, Y;
            Up.FindBestAxisVectors(X, Y);
            const double Bed = Field.Radius() + Field.SurfaceHeight(Up);
            FWaterSection S{Up, X, Bed, Lake.Width, Bed + Lake.Depth * .62};
            constexpr int32 Sides = 56;
            const auto Spoke = [&](int32 I) { return X.RotateAngleAxis(360. * (I % Sides) / Sides, Up); };
            // 入湖河槽不作为溢流岸顶，湖的所有顶点取同一个半径。
            for (int32 I = 0; I < Sides; ++I)
            {
                FEnvironment Env;
                const double Rim = Field.Radius() + Field.SurfaceHeight(Lake.A + Spoke(I) * Lake.Width, &Env);
                if (Env.River <= 0.) S.Level = FMath::Min(S.Level, Rim - ClearanceM);
            }
            if (!S.Wet()) return S;
            auto& Patch = PatchFor(Map, Lake.A);
            FWaterRow Previous;
            for (int32 I = 0; I <= Sides; ++I)
            {
                FWaterRow Row;
                Row.Add({Up * S.Level, S.Level - Bed});
                Shore(Field, S, Spoke(I), FMath::CeilToInt(S.Width), Row);
                if (I) Patch.Join(Previous, Row);
                Previous = MoveTemp(Row);
            }
            return S;
        }

        FWaterMap BuildWater(const FHomeTerrain& Field)
        {
            FWaterMap Map;
            const auto Reaches = Field.WaterReaches();
            const auto* Sink = Reaches.FindByPredicate([](const auto& R) { return R.bLake; });
            if (!Sink) return Map;
            const FWaterSection Lake = BuildLake(Field, *Sink, Map);
            TArray<FWaterSection> Nodes;
            TMap<FVector, int32> Junctions;
            for (const auto& Reach : Reaches)
            {
                if (Reach.bLake) continue;
                const FVector Side = Reach.A.Cross(Reach.B).GetSafeNormal();
                const int32 Steps = FMath::CeilToInt(FVector::Distance(Reach.A, Reach.B));
                int32 Previous = INDEX_NONE;
                for (int32 I = 0; I <= Steps; ++I)
                {
                    const FVector P = I == 0 ? Reach.A : I == Steps ? Reach.B :
                        FMath::Lerp(Reach.A, Reach.B, double(I) / Steps).GetSafeNormal() * Field.Radius();
                    const bool bEnd = !I || I == Steps;
                    const int32 Id = bEnd ? Junctions.FindOrAdd(P, Nodes.Num()) : Nodes.Num();
                    if (Id == Nodes.Num())
                    {
                        FEnvironment Env;
                        const double Bed = Field.Radius() + Field.SurfaceHeight(P, &Env);
                        FWaterSection S{P.GetSafeNormal(), Side, Bed, Reach.Width, Bed};
                        S.bLake = Lake.Wet() && Env.Lake > 0. && Bed < Lake.Level;
                        if (S.bLake) S.Level = Lake.Level;
                        else if (Env.River > 0. && Env.Lake <= 0.) S.Level += Reach.Depth * .62;
                        Nodes.Add(S);
                    }
                    auto& S = Nodes[Id];
                    if (!S.bLake)
                    {
                        const double Left = Field.SurfaceHeight(P - Side * Reach.Width);
                        const double Right = Field.SurfaceHeight(P + Side * Reach.Width);
                        S.Level = FMath::Min(S.Level, Field.Radius() + FMath::Min(Left, Right) - ClearanceM);
                    }
                    if (I < Steps)
                    {
                        S.Side = Side;
                        S.Width = Reach.Width;
                    }
                    if (Previous != INDEX_NONE)
                    {
                        Nodes[Previous].Next = Id;
                        ++S.Incoming;
                    }
                    Previous = Id;
                }
            }

            // 单汇点图按上游到下游处理。每个交汇点只保留一个水位，所有支流到齐后才向下传播。
            TArray<int32> Queue;
            for (int32 I = 0; I < Nodes.Num(); ++I)
                if (!Nodes[I].Incoming) Queue.Add(I);
            int32 Breaks = 0;
            const auto RowAt = [&](const FWaterSection& S)
            {
                FWaterRow Row;
                Shore(Field, S, -S.Side, 5, Row);
                Algo::Reverse(Row);
                Row.Add({S.Up * S.Level, S.Level - S.Bed});
                Shore(Field, S, S.Side, 5, Row);
                return Row;
            };
            for (int32 Head = 0; Head < Queue.Num(); ++Head)
            {
                const auto& From = Nodes[Queue[Head]];
                if (From.Next == INDEX_NONE) continue;
                auto& To = Nodes[From.Next];
                if (From.Wet() && !To.bLake) To.Level = FMath::Min(To.Level, From.Level);
                if (--To.Incoming == 0) Queue.Add(From.Next);
            }
            // 同一河段的断面按下游顺序存放，相邻两段共用一次岸线采样。
            FWaterRow Row;
            int32 RowId = INDEX_NONE;
            for (int32 I = 0; I < Nodes.Num(); ++I)
            {
                const auto& From = Nodes[I];
                if (From.Next == INDEX_NONE) continue;
                const auto& To = Nodes[From.Next];
                if (From.bLake && To.bLake) continue;
                // 无法同时满足床底、岸顶和顺流约束的一米断面只保留湿床。
                if (!From.Wet() || !To.Wet() || To.Level > From.Level)
                {
                    ++Breaks;
                    continue;
                }
                if (RowId != I) Row = RowAt(From);
                if (From.Side.Dot(To.Side) < 0.) Algo::Reverse(Row);
                FWaterRow Next = RowAt(To);
                PatchFor(Map, From.Up * From.Level).Join(Row, Next);
                Row = MoveTemp(Next);
                RowId = From.Next;
            }
            UE_LOG(LogTemp, Display, TEXT("GalaxyHaven water reaches=%d sections=%d breaks=%d lake=%d patches=%d"),
                Reaches.Num(), Nodes.Num(), Breaks, int32(Lake.Wet()), Map.Num());
            return Map;
        }
    }

    struct FWaterView
    {
        explicit FWaterView(TSharedRef<const FHomeTerrain> Terrain) : Field(MoveTemp(Terrain))
        {
            MaterialLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(
                FSoftObjectPath(TEXT("/Game/GalaxyHaven/Terrain/M_GHWater.M_GHWater")));
            Work = Async(EAsyncExecution::ThreadPool, [Source = Field->GeometrySnapshot(ESurfaceSource::Natural)]
            {
                return BuildWater(Source);
            });
        }

        TSharedRef<const FHomeTerrain> Field;
        TSharedPtr<FStreamableHandle> MaterialLoad;
        TFuture<FWaterMap> Work;
        FWaterMap Patches;
        TMap<FChunkKey, TArray<FChunkKey>> ByChunk;
        TMap<FChunkKey, TWeakObjectPtr<UDynamicMeshComponent>> Visuals;
        TArray<FChunkKey> Pending;
    };

}

UGHPlanetWater::UGHPlanetWater()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGHPlanetWater::Attach(AGHHomeScene& Scene, TSharedRef<const GH::Planet::FHomeTerrain> Field)
{
    if (Field->WaterReaches().IsEmpty() || Scene.FindComponentByClass<UGHPlanetWater>()) return;
    auto* Water = NewObject<UGHPlanetWater>(&Scene, NAME_None, RF_Transient);
    Water->View = MakeShared<GH::Planet::FWaterView>(MoveTemp(Field));
    Scene.OnTerrainInvalidated.AddUObject(Water, &ThisClass::TerrainInvalidated);
    Water->RegisterComponent();
}

void UGHPlanetWater::TerrainInvalidated(TConstArrayView<FIntVector> Keys)
{
    for (const auto& Key : Keys)
    {
        const auto* Patches = View->ByChunk.Find(Key);
        if (!Patches) continue;
        for (const auto Patch : *Patches)
        {
            View->Pending.AddUnique(Patch);
            if (auto* Old = View->Visuals.FindRef(Patch).Get()) Old->SetVisibility(false);
        }
    }
    if (!View->Pending.IsEmpty()) SetComponentTickEnabled(true);
}

void UGHPlanetWater::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, TickType, Tick);
    auto* Scene = Cast<AGHHomeScene>(GetOwner());
    if (!View || !IsValid(Scene)) return;
    if (View->Work.IsValid())
    {
        auto& Load = View->MaterialLoad;
        if (!View->Work.IsReady() || (Load && !Load->HasLoadCompleted())) return;
        WaterMaterial = Load ? Load->GetLoadedAsset<UMaterialInterface>() : nullptr;
        Load.Reset();
        if (!WaterMaterial)
        {
            UE_LOG(LogTemp, Warning, TEXT("GalaxyHaven failed to load M_GHWater"));
            DestroyComponent();
            return;
        }
        View->Patches = View->Work.Consume();
        for (const auto& Pair : View->Patches)
        {
            View->Pending.Add(Pair.Key);
            if (const auto Keys = GH::Planet::FChunkBox::Query(Pair.Value.Bounds, 1.))
                Keys->Visit([&](FIntVector Key) { View->ByChunk.FindOrAdd(Key).Add(Pair.Key); });
        }
    }

    // 任务只准备天然断面。安装时再取最新施工记录，避免在途结果覆盖挖填。
    const double Deadline = FPlatformTime::Seconds() + .001;
    while (!View->Pending.IsEmpty())
    {
        const auto Key = View->Pending.Pop(EAllowShrinking::No);
        auto Mesh = View->Patches.FindChecked(Key).Mesh(*View->Field);
        auto& Ref = View->Visuals.FindOrAdd(Key);
        auto* Visual = Ref.Get();
        if (Mesh.TriangleCount())
        {
            if (!Visual)
            {
                Visual = GH::Planet::MakeScenery(*Scene, WaterMaterial.Get());
                Ref = Visual;
            }
            Visual->SetMesh(MoveTemp(Mesh));
            if (!Visual->IsRegistered()) Visual->RegisterComponent();
            Visual->SetVisibility(true);
        }
        else if (Visual) Visual->DestroyComponent();
        if (FPlatformTime::Seconds() >= Deadline) break;
    }
    if (View->Pending.IsEmpty()) SetComponentTickEnabled(false);
}
