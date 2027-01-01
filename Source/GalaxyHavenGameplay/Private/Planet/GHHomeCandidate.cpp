#include "Planet/GHHomeLayout.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHHomeTrees.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHResourcePlanner.h"
#include "Building/GHHomeFootprint.h"
#include "Components/CapsuleComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "Misc/ScopeExit.h"

namespace GH::Planet
{
    namespace
    {
        bool SurveyChunks(const FHomeLayout& Layout, TConstArrayView<FResourceRoute> Routes, FChunkDemand& Demand)
        {
            const auto Include = [&](FVector A, FVector B, double Margin)
            {
                return Demand.AddBox(FBox(ForceInit) + A + B, Margin);
            };
            if (!Demand.RequireSphere(Layout.Sites.Plateau, 8.)) return false;
            for (int32 I = 1; I < Layout.Trail.Num(); ++I)
                if (!Include(Layout.Trail[I - 1], Layout.Trail[I], 4.)) return false;
            // 洞段包围盒已包含两端最大半径和插值带，额外留出洞壁试挖的范围。
            for (const auto& Section : Layout.Caves.Sections())
                if (!Demand.AddBox(Section.Box, 2.)) return false;
            for (const auto& Route : Routes)
            {
                if (Route.Kind != EResourceRoute::Wood) continue;
                if (Route.PointsM.IsEmpty() || !Demand.RequireSphere(Route.PointsM.Last(), NearTreeM + 2.)) return false;
                for (int32 I = 1; I < Route.PointsM.Num(); ++I)
                    if (!Include(Route.PointsM[I - 1], Route.PointsM[I], 4.)) return false;
            }
            return true;
        }

        bool Trace(const UWorld& World, FVector A, FVector B, FHitResult& Hit)
        {
            return TraceGround(World, Hit, A, B, FCollisionQueryParams(SCENE_QUERY_STAT(HomeCandidate), true), FVector::ZeroVector, 0.);
        }

        // 逐米找真实地面，并用角色默认胶囊扫过相邻落脚点，防止只检查端点漏掉悬崖或洞顶。
        bool Walk(const UWorld& World, TConstArrayView<FVector> Path, double MinUp = .8,
            TArray<FVector>* Samples = nullptr, const FHomeTerrain* DryGround = nullptr, const AGHPlanetCharacter* Walker = nullptr)
        {
            const auto Coordinates = FrameFor(&World);
            const auto* Capsule = (Walker ? Walker : GetDefault<AGHPlanetCharacter>())->GetCapsuleComponent();
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeWalk), true, Walker);
            FVector Previous = FVector::ZeroVector;
            for (int32 I = 0; I < Path.Num(); ++I)
            {
                const FVector A = Path[FMath::Max(0, I - 1)], B = Path[I];
                const int32 N = FMath::Max(1, FMath::CeilToInt(FVector::Dist(A, B)));
                for (int32 J = 1; J <= N; ++J)
                {
                    const double T = double(J) / N;
                    const FVector Up = FMath::Lerp(A, B, T).GetSafeNormal();
                    if (DryGround && DryGround->Environment(Up).WaterBed()) return false;
                    const FVector Ground = Coordinates.ToWorld(Up * FMath::Lerp(A.Size(), B.Size(), T));
                    FHitResult Hit;
                    if (!TraceGround(World, Hit, Ground + Up * 110., Ground - Up * 100., Query, Up, MinUp)) return false;
                    const FVector Center = Hit.ImpactPoint + Up * (Capsule->GetScaledCapsuleHalfHeight() + GroundClearanceCm);
                    const FQuat Pose = FQuat::FindBetweenNormals(FVector::UpVector, Up);
                    const auto Channel = Capsule->GetCollisionObjectType();
                    if (World.OverlapBlockingTestByChannel(Center, Pose, Channel, Capsule->GetCollisionShape(), Query))
                        return false;
                    if (I && (FMath::Abs((Center - Previous).Dot(Up)) > 55. ||
                        World.SweepTestByChannel(Previous, Center, Pose, Channel, Capsule->GetCollisionShape(), Query)))
                        return false;
                    Previous = Center;
                    if (Samples) Samples->Add(Hit.ImpactPoint + Up * Capsule->GetScaledCapsuleHalfHeight());
                }
            }
            return true;
        }

        bool CheckPlaza(const UWorld& World, const FHomeTerrain& Field, const FHomeLandmarks& Sites)
        {
            const auto Frame = FrameFor(&World);
            const auto Eye = [&](FVector P) { return Frame.ToWorld(P) + P.GetSafeNormal() * 140.; };
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(PlazaSight), true);
            for (FVector Slot : Sites.Landing)
            for (FVector Target : {Sites.Service, Sites.Port})
            {
                const FVector Path[] = {Slot, Target};
                if (!Walk(World, Path, LandingMinUp, nullptr, &Field) ||
                    World.LineTraceTestByChannel(Eye(Slot), Eye(Target), ECC_Visibility, Query)) return false;
            }
            const FVector Road[] = {Sites.Service, Sites.Plateau, Sites.Port};
            return Walk(World, Road, LandingMinUp, nullptr, &Field);
        }

        bool CheckShortcut(const UWorld& World, const FHomeLayout& Layout)
        {
            const auto Coordinates = FrameFor(&World);
            FVector Aim[2];
            for (int32 I = 0; I < 2; ++I)
            {
                const FVector Floor = Layout.AditFloor[I];
                const FVector Path[] = {Layout.Trail[I ? Layout.Trail.Num() - 2 : 1], Floor};
                if (!Walk(World, Path)) return false;
                Aim[I] = Coordinates.ToWorld(Floor + Floor.GetSafeNormal() * 1.3);
            }
            FHitResult A, B;
            if (!Trace(World, Aim[0], Aim[1], A) || !Trace(World, Aim[1], Aim[0], B)) return false;
            const double Thickness = (B.ImpactPoint - A.ImpactPoint).Dot((Aim[1] - Aim[0]).GetSafeNormal());
            return Thickness >= 150. && Thickness <= FHomeTerrain::TunnelLength * 100.;
        }

        // 导航列出整片林木，终点收益只计从岸边落脚处可以直接命中的近树。
        int32 ReachableTrees(const UWorld& World, const FHomeTerrain& Field, const FResourceRoute& Route,
            const TMap<int32, UCapsuleComponent*>& Trunks)
        {
            const auto Coordinates = FrameFor(&World);
            const FVector End = Route.PointsM.Last(), Up = End.GetSafeNormal();
            FHitResult Ground;
            if (!Trace(World, Coordinates.ToWorld(End) + Up * 110., Coordinates.ToWorld(End) - Up * 100., Ground)) return 0;
            const FVector Eye = Ground.ImpactPoint + Up * 140.;
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeGrove), false);
            int32 Count = 0;
            for (const auto& Tree : Field.Trees())
            {
                if (FVector::DistSquared(End, Tree.RootM) > NearTreeM * NearTreeM || !Route.TreeIds.Contains(Tree.Id)) continue;
                const auto* Body = Trunks.FindRef(Tree.Id);
                if (!Body || !TreeHasGround(World, *Body->GetOwner(), Tree)) continue;
                const FVector Aim = Coordinates.ToWorld(Tree.RootM) + Tree.RootM.GetSafeNormal() * 120.;
                FHitResult Hit;
                if (World.LineTraceSingleByChannel(Hit, Eye, Aim, ECC_Visibility, Query) &&
                    Hit.GetComponent() == Body && Hit.Distance <= FTerrainBrush::ReachCm) ++Count;
            }
            return Count;
        }

        FString CheckOre(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
            const FGHPlanetTemplateRow& Config, Inventory::FAmounts& Amounts)
        {
            const auto Coordinates = FrameFor(&World);
            // 从可走的洞底向两侧瞄准，只累计默认挖掘能触及的实体点。重叠刷区只计一次。
            TSet<FIntVector> Seen;
            bool bExposed = false;
            for (const auto& Section : Layout.Caves.Sections())
            {
                if (Section.Part != ECavePart::Main) continue;
                const FVector Floor = Section.FloorAt(1.);
                const FVector Up = Floor.GetSafeNormal();
                FHitResult Ground;
                if (!Trace(World, Coordinates.ToWorld(Floor) + Up * 110., Coordinates.ToWorld(Floor) - Up * 100., Ground)) continue;
                const FVector Eye = Ground.ImpactPoint + Up * 140.;
                for (double Sign : {-1., 1.})
                {
                    FTerrainBrush Brush(ETool::Dig);
                    const FVector Aim = Section.WallDirection() * Sign;
                    FHitResult Hit;
                    if (!Trace(World, Eye, Eye + Aim * Brush.RangeCm, Hit)) continue;
                    const FVector Point = Coordinates.ToLocal(Hit.ImpactPoint);
                    if (!Layout.Caves.IsMineWall(Point)) continue;
                    bExposed |= Field.SurfaceMaterial(Point, Hit.ImpactNormal) == Inventory::CopperOre;
                    Brush.FitSurface(Hit, Aim);
                    const auto Plan = Field.PlanBrush(Brush, Point, Aim, 0);
                    for (FIntVector P : Plan.Cut)
                    {
                        bool Duplicate;
                        Seen.Add(P, &Duplicate);
                        if (!Duplicate) Amounts[Field.MaterialAt(P)] += Brush.Harvest;
                    }
                }
            }
            if (!bExposed) return TEXT("洞壁没有可见铜矿");
            const int32 Copper = Amounts[Inventory::CopperOre], Stone = Amounts[Inventory::Stone];
            if (Copper < Config.MinCopper || Stone < Config.MinStone)
                return FString::Printf(TEXT("洞内可采铜矿 %d/%d，石材 %d/%d"), Copper, Config.MinCopper, Stone, Config.MinStone);
            return {};
        }

        void LogRoutes(const FHomeTerrain& Field, int32 Reachable, const Inventory::FAmounts& Ore)
        {
            for (const auto& Route : Field.Routes())
            {
                const bool bWood = Route.Kind == EResourceRoute::Wood;
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven route diameter_m=%d kind=%s length_m=%.2f points=%d trees=%d reachable=%d wood=%d copper=%d stone=%d"),
                    FMath::RoundToInt32(Field.Radius() * 2.), bWood ? TEXT("wood") : TEXT("copper"),
                    Route.LengthM, Route.PointsM.Num(), Route.TreeIds.Num(), bWood ? Reachable : 0,
                    bWood ? Reachable * Field.TreeWood() : 0,
                    bWood ? 0 : Ore[Inventory::CopperOre], bWood ? 0 : Ore[Inventory::Stone]);
            }
        }
    }

    TArray<FVector> SampleWalkablePath(const UWorld& World, TConstArrayView<FVector> PathM,
        const AGHPlanetCharacter* Walker)
    {
        TArray<FVector> Samples;
        if (!Walk(World, PathM, .8, &Samples, nullptr, Walker)) return {};
        return Samples;
    }

    FString CheckHomeCandidate(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
        const FGHPlanetTemplateRow& Config)
    {
        auto* Owner = World.GetGameState();
        if (!Owner || !Owner->HasAuthority()) return TEXT("缺少专服游戏状态");

        // 候选只持有临时组件，不发布星图、场景、地形修订或建筑。离开作用域即撤下碰撞。
        FChunkDemand Demand;
        const auto Frame = FrameFor(&World);
        if (!SurveyChunks(Layout, Field.Routes(), Demand)) return TEXT("候选区块范围无效");
        TArray<UDynamicMeshComponent*> Surfaces;
        TMap<int32, UCapsuleComponent*> Trunks;
        ON_SCOPE_EXIT
        {
            for (const auto& Pair : Trunks) Pair.Value->DestroyComponent();
            for (auto* Surface : Surfaces) Surface->DestroyComponent();
        };
        for (auto& Chunk : BuildChunks(Field, Demand.RequiredKeys()))
        {
            if (Chunk.Result == EChunkResult::Failed) return TEXT("候选地形生成失败");
            if (Chunk.Result == EChunkResult::Empty) continue;
            auto* Surface = NewHomeSurface(*Owner);
            Surfaces.Add(Surface);
            Surface->SetMesh(MoveTemp(Chunk.Mesh));
            Surface->RegisterComponent();
            if (!Surface->IsRegistered()) return TEXT("候选区块注册失败");
        }
        for (const auto& Tree : Field.Trees())
        {
            const FTrunk Trunk(Frame, Tree);
            const auto Range = FChunkBox::FromWorld(Frame, Trunk.Bounds());
            if (!Range) return TEXT("候选树干范围无效");
            bool bNeeded = false;
            Range->Visit([&](FChunkKey Key) { bNeeded |= Demand.Contains(Key); });
            if (!bNeeded) continue;
            auto* Body = Trunk.Install(*Owner);
            if (!Body) return TEXT("候选树干注册失败");
            Trunks.Add(Tree.Id, Body);
        }

        for (const FVector Slot : Layout.Sites.Landing)
        {
            const FVector Path[] = {Slot, Layout.Sites.Plateau};
            if (!Walk(World, Path, LandingMinUp, nullptr, &Field)) return TEXT("落地通道坡度、积水或净空不合格");
        }
        if (!CheckPlaza(World, Field, Layout.Sites)) return TEXT("服务站或星港通道坡度、积水、净空或视线不合格");
        if (Config.Role == EGHPlanetRole::Hub) return {};
        if (!Building::CheckHomeFootprint(World, Layout.Sites.Plateau)) return TEXT("空地不平或方材地基不稳");
        if (!Walk(World, Layout.Trail)) return TEXT("山口通路受阻");
        if (!Walk(World, Layout.MineFloor)) return TEXT("铜矿洞入口或洞道受阻");
        for (const auto& Section : Layout.Caves.Sections())
        {
            if (Section.Part != ECavePart::Branch) continue;
            const FVector Path[] = {Section.FloorAt(0.), Section.FloorAt(1.)};
            if (!Walk(World, Path)) return TEXT("矿洞支路受阻");
        }
        int32 Reachable = 0;
        for (const auto& Route : Field.Routes())
        {
            if (Route.Kind != EResourceRoute::Wood) continue;
            if (!Walk(World, Route.PointsM)) return TEXT("河岸林采集通路受阻");
            Reachable = ReachableTrees(World, Field, Route, Trunks);
            if (!Reachable) return TEXT("河岸林终点附近没有可直接采伐的树干");
        }
        if (!CheckShortcut(World, Layout)) return TEXT("山脊近路受阻或岩壁厚度不符");
        Inventory::FAmounts Ore{};
        if (const FString Error = CheckOre(World, Field, Layout, Config, Ore); !Error.IsEmpty()) return Error;
        LogRoutes(Field, Reachable, Ore);
        return {};
    }
}
