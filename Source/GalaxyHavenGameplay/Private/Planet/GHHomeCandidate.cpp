#include "Planet/GHHomeLayout.h"
#include "Planet/GHChunkStreaming.h"
#include "Planet/GHHomeGeometry.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"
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
        FVector WorldPoint(FVector P) { return HomeCenter + P * 100.; }

        bool SurveyChunks(const FHomeLayout& Layout, TConstArrayView<FResourceRoute> Routes, FChunkDemand& Demand)
        {
            const auto Include = [&](FVector A, FVector B, double Margin)
            {
                return Demand.AddBox(FBox(ForceInit) + A + B, Margin);
            };
            if (!Demand.RequireSphere(Layout.Sites.Plateau, 8.)) return false;
            for (int32 I = 1; I < Layout.Trail.Num(); ++I)
                if (!Include(Layout.Trail[I - 1], Layout.Trail[I], 4.)) return false;
            for (const auto& Adit : Layout.Adit)
                if (!Include(FromPointM(Adit.Axis[0]), FromPointM(Adit.Axis.Last()), 6.)) return false;
            for (int32 I = 1; I < Layout.MineFloor.Num(); ++I)
                if (!Include(Layout.MineFloor[I - 1], Layout.MineFloor[I], Layout.Cave.Radius + 3.)) return false;
            for (const auto& Route : Routes)
                if (Route.Kind == EResourceRoute::Wood)
                    for (int32 I = 1; I < Route.PointsM.Num(); ++I)
                        if (!Include(Route.PointsM[I - 1], Route.PointsM[I], 4.)) return false;
            return true;
        }

        bool Trace(const UWorld& World, FVector A, FVector B, FHitResult& Hit)
        {
            return World.LineTraceSingleByChannel(Hit, A, B, ECC_Visibility,
                FCollisionQueryParams(SCENE_QUERY_STAT(HomeCandidate), true)) &&
                Hit.GetComponent() && Hit.GetComponent()->ComponentHasTag(TEXT("HomeSurface"));
        }

        // 逐米找真实地面，并用角色默认胶囊扫过相邻落脚点，防止只检查端点漏掉悬崖或洞顶。
        bool Walk(const UWorld& World, TConstArrayView<FVector> Path, double MinUp = .8, TArray<FVector>* Samples = nullptr)
        {
            const auto* Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent();
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(HomeWalk), true);
            FVector Previous = FVector::ZeroVector;
            for (int32 I = 0; I < Path.Num(); ++I)
            {
                const FVector A = Path[FMath::Max(0, I - 1)], B = Path[I];
                const int32 N = FMath::Max(1, FMath::CeilToInt(FVector::Dist(A, B)));
                for (int32 J = 1; J <= N; ++J)
                {
                    const double T = double(J) / N;
                    const FVector Up = FMath::Lerp(A, B, T).GetSafeNormal();
                    const FVector Ground = WorldPoint(Up * FMath::Lerp(A.Size(), B.Size(), T));
                    FHitResult Hit;
                    if (!Trace(World, Ground + Up * 110., Ground - Up * 100., Hit) ||
                        Hit.ImpactNormal.Dot(Up) < MinUp) return false;
                    const FVector Center = Hit.ImpactPoint + Up * (Capsule->GetScaledCapsuleHalfHeight() + 12.);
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

        bool CheckShortcut(const UWorld& World, const FHomeLayout& Layout)
        {
            FVector Aim[2];
            for (int32 I = 0; I < 2; ++I)
            {
                const auto& Branch = Layout.Adit[I];
                const FVector Stop = FromPointM(Branch.Axis.Last());
                const FVector Floor = Stop - Stop.GetSafeNormal() * Branch.Radius;
                const FVector Path[] = {Layout.Trail[I ? Layout.Trail.Num() - 2 : 1], Floor};
                if (!Walk(World, Path)) return false;
                Aim[I] = WorldPoint(Floor + Floor.GetSafeNormal() * 1.3);
            }
            FHitResult A, B;
            if (!Trace(World, Aim[0], Aim[1], A) || !Trace(World, Aim[1], Aim[0], B)) return false;
            const double Thickness = (B.ImpactPoint - A.ImpactPoint).Dot((Aim[1] - Aim[0]).GetSafeNormal());
            return Thickness >= 150. && Thickness <= FHomeTerrain::TunnelLength * 100.;
        }

        FString CheckOre(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
            const FGHPlanetTemplateRow& Config)
        {
            // 从可走的洞底向两侧瞄准，只累计默认挖掘能触及的实体点。重叠刷区只计一次。
            TSet<FIntVector> Seen;
            Inventory::FAmounts Amounts{};
            bool bExposed = false;
            for (FVector Floor : Layout.MineFloor)
            {
                const FVector Up = Floor.GetSafeNormal();
                FHitResult Ground;
                if (!Trace(World, WorldPoint(Floor) + Up * 110., WorldPoint(Floor) - Up * 100., Ground)) continue;
                const FVector Eye = Ground.ImpactPoint + Up * 140.;
                for (double Sign : {-1., 1.})
                {
                    FTerrainBrush Brush(ETool::Dig);
                    const FVector Aim = Layout.Side * Sign;
                    FHitResult Hit;
                    if (!Trace(World, Eye, Eye + Aim * Brush.RangeCm, Hit) ||
                        Hit.Distance > (Layout.Cave.Radius + 1.) * 100.) continue;
                    const FVector Point = (Hit.ImpactPoint - HomeCenter) * .01;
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
            for (const auto& Route : Field.Routes())
            {
                const bool bWood = Route.Kind == EResourceRoute::Wood;
                UE_LOG(LogTemp, Display, TEXT("GalaxyHaven route diameter_m=%d kind=%s length_m=%.2f points=%d trees=%d wood=%d copper=%d stone=%d"),
                    FMath::RoundToInt32(Field.Radius() * 2.), bWood ? TEXT("wood") : TEXT("copper"),
                    Route.LengthM, Route.PointsM.Num(), Route.TreeIds.Num(), Route.TreeIds.Num() * Field.TreeWood(),
                    bWood ? 0 : Copper, bWood ? 0 : Stone);
            }
            return {};
        }
    }

    TArray<FVector> SampleWalkablePath(const UWorld& World, TConstArrayView<FVector> PathM)
    {
        TArray<FVector> Samples;
        if (!Walk(World, PathM, .8, &Samples)) return {};
        return Samples;
    }

    FString CheckHomeCandidate(const UWorld& World, const FHomeTerrain& Field, const FHomeLayout& Layout,
        const FGHPlanetTemplateRow& Config)
    {
        auto* Owner = World.GetGameState();
        if (!Owner || !Owner->HasAuthority()) return TEXT("缺少专服游戏状态");

        // 候选只持有临时组件，不发布星图、场景、地形修订或建筑。离开作用域即撤下碰撞。
        FChunkDemand Demand;
        if (!SurveyChunks(Layout, Field.Routes(), Demand)) return TEXT("候选区块范围无效");
        TArray<UDynamicMeshComponent*> Surfaces;
        ON_SCOPE_EXIT { for (auto* Surface : Surfaces) Surface->DestroyComponent(); };
        for (auto& Chunk : BuildChunks(Field, Demand.Keys(EChunkTier::Required)))
        {
            if (Chunk.Result == EChunkResult::Failed) return TEXT("候选地形生成失败");
            if (Chunk.Result == EChunkResult::Empty) continue;
            auto* Surface = NewHomeSurface(*Owner);
            Surfaces.Add(Surface);
            Surface->SetMesh(MoveTemp(Chunk.Mesh));
            Surface->RegisterComponent();
            if (!Surface->IsRegistered()) return TEXT("候选区块注册失败");
        }

        for (const FVector Slot : Layout.Sites.Landing)
        {
            const FVector Path[] = {Slot, Layout.Sites.Plateau};
            if (!Walk(World, Path, .95)) return TEXT("台地双人落地或通往空地的净空不足");
        }
        if (!Building::CheckHomeFootprint(World, Layout.Sites.Plateau)) return TEXT("空地不平或方材地基不稳");
        if (!Walk(World, Layout.Trail)) return TEXT("山口通路受阻");
        if (!Walk(World, Layout.MineFloor)) return TEXT("铜矿洞入口或洞道受阻");
        for (const auto& Route : Field.Routes())
            if (Route.Kind == EResourceRoute::Wood && !Walk(World, Route.PointsM)) return TEXT("河岸林采集通路受阻");
        if (!CheckShortcut(World, Layout)) return TEXT("山脊近路受阻或岩壁厚度不符");
        return CheckOre(World, Field, Layout, Config);
    }
}
