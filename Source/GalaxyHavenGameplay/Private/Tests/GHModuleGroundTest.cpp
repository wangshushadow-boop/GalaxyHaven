#include "Building/GHModuleGround.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHBuildingGrid.h"
#include "Planet/GHHomeTerrain.h"
#include "Building/GHStockSolid.h"
#include "Inventory/GHStock.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockGroundTest,"GalaxyHaven.Building.StockGround",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockGroundTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece P;
    P.Id = P.FloorId = 1;
    P.Contacts = 1;
    P.Kind = EPart::Module;
    P.Floor = FTransform(FRotator(45,23,15),FVector(100.,250.,1230.));
    for (const auto& Shape : Module::Catalog())
    for (int32 Turn = 0; Turn < 24; ++Turn)
    {
        P.Spec.Shape = Shape.Shape;
        P.Rotation = uint8(Turn);
        P.LocalCm.Z = Module::GroundHeight(P);
        for (int32 I = 0; I < 9; ++I)
        {
            const auto Point = P.Footing(I);
            for (int32 J = 0; J < I; ++J)
                if (!TestFalse(TEXT("九个采样点不能重复计入承载"),Point.Equals(P.Footing(J)))) return false;
            const auto Local = P.Pose().InverseTransformPosition(P.Floor.TransformPosition(Point));
            if (!TestTrue(TEXT("地面采样与实际底面吻合"),
                P.ContainsLocal(Local) && FMath::Abs(Point.Z) < .0001)) return false;
        }
        for (uint8 Material = 1; Material <= GH::Stock::MaterialCount; ++Material)
        {
            P.Spec.Material = Material;
            int32 Risk = 0;
            if (!TestTrue(TEXT("每种方材均可独立接地"),
                Validation::CheckLoad({P},{},Risk) == EPlacement::Ready && !Risk)) return false;
        }
    }

    // 三轴均平移，格点落在八块共享顶点。地形用星心局部米，建筑索引用世界厘米。
    const GH::Planet::FPlanetFrame Shifted{FVector(85400., -52300., 31700.)};
    const FVector Site(83000., -47500., 41300.);
    const FBox Corner(Site, Site);
    const auto Keys = GH::Planet::FChunkBox::FromWorld(Shifted, Corner);
    using GH::Planet::FHomeTerrain;
    TestTrue(TEXT("负轴共享格点两侧的区块都受影响"), Keys &&
        Keys->Min == FIntVector(-2, 1, 3) && Keys->Max == FIntVector(-1, 2, 4) &&
        FHomeTerrain::IntersectsChunk(Shifted, Keys->Min, Corner) &&
        FHomeTerrain::IntersectsChunk(Shifted, Keys->Max, Corner) &&
        !FHomeTerrain::IntersectsChunk(Shifted, FIntVector(0), Corner) &&
        !FHomeTerrain::IntersectsChunk(Shifted, Keys->Max, FBox(ForceInit)));

    auto Anchor = P;
    Anchor.Floor = FTransform(Site);
    Anchor.Rotation = 0;
    Anchor.Spec.Shape = EGHShape::Rod1;
    Anchor.LocalCm = FIntVector(0, 0, 50);
    auto Other = Anchor;
    Other.Id = Other.FloorId = 2;
    Other.Floor.AddToTranslation(FVector(300., 0., 0.));
    const TArray<FPiece> Parts{Anchor, Other};
    FBuildingGrid Grid;
    Grid.Reset(Parts);
    const TSet<FIntVector> Samples{FIntVector(-25, 48, 96)};
    const auto Indexed = Module::AffectedFootings(&Grid, Parts, Shifted, Samples);
    const auto Scanned = Module::AffectedFootings(nullptr, Parts, Shifted, Samples);
    TestTrue(TEXT("平移星心后格点只影响一米内的地锚，索引与全扫一致"),
        Indexed.Num() == 1 && Indexed.Contains(0) && Scanned.Num() == 1 && Scanned.Contains(0));

    P.Rotation = 2;
    P.LocalCm.Z = Module::GroundHeight(P);
    const FVector Foot = P.Pose().InverseTransformPosition(P.Floor.TransformPosition(P.Footing(0)));
    TestTrue(TEXT("钻空底角后接地点失效"),P.CutLocal(Foot,20.) && !P.HasFooting(0) && !(P.Contacts & 1));
    P.Drill = {};
    P.Contacts = 1;
    P.Spec.Shape = EGHShape::Rod2;
    P.Rotation = 0;
    P.LocalCm.Z = 100;
    P.Floor = FTransform(FRotator(0,37,0),FVector(800,-300,50));
    const auto Aligned = [&](FVector Point)
    {
        auto Next = P;
        Next.FloorId = Next.Id = 2;
        Next.Floor = FTransform(P.Floor.TransformPosition(Point));
        Module::AlignGround({P},Next);
        return Next.Floor.GetRelativeTransform(P.Floor);
    };
    TestTrue(TEXT("轻微高差自动贴合"),Aligned(FVector(178.,-2.,1.)).Equals(FTransform(FVector(180.,0.,0.)),.01));
    auto Occupied = P;
    Occupied.Id = Occupied.FloorId = 2;
    Occupied.Floor = Aligned(FVector(8.,-2.,0.))*P.Floor;
    TestTrue(TEXT("被占位置保留原格，完全重合由查重拒绝"),
        Occupied.Floor.Equals(P.Floor,.01) && Module::Solid::Intersects(P,Occupied) &&
        Validation::IsDuplicate(P,Occupied));
    TestTrue(TEXT("明显高差不抹平"),Aligned(FVector(178.,1.,12.)).Equals(FTransform(FVector(180.,0.,12.)),.01));
    const FVector Far(620.,-2.,0.);
    TestTrue(TEXT("超出六米自由起步"),(Aligned(Far)*P.Floor).Equals(FTransform(P.Floor.TransformPosition(Far)),.01));
    auto Moved = P;
    Moved.LocalCm.X = 117;
    auto Snapped = P;
    Snapped.Id = Snapped.FloorId = 3;
    Snapped.Floor = FTransform(P.Floor.TransformPosition(FVector(140,0,1)));
    Module::AlignGround({Moved},Snapped);
    TestTrue(TEXT("移动后的方材沿实际起点对齐"),
        Snapped.Floor.GetRelativeTransform(P.Floor).Equals(FTransform(FVector(137,0,0)),.01));
    auto Fresh = P;
    Fresh.Id = Fresh.FloorId = 2;
    Fresh.Contacts = 0;
    const auto Free = FTransform(P.Floor.TransformPosition(FVector(55,0,0)));
    Fresh.Floor = Free;
    P.bRemoved = true;
    P.ModuleDamage = 7;
    Module::AlignGround({P},Fresh);
    TestTrue(TEXT("移走的地脚不再参与对齐或传递旧伤痕"),
        Fresh.Floor.Equals(Free) && !Fresh.ModuleDamage && Fresh.Fixed() && Fresh.Id == 2);
    UWorld* Empty = UWorld::CreateWorld(EWorldType::Game,false);
    if (!TestNotNull(TEXT("空地形测试世界"),Empty)) return false;
    ON_SCOPE_EXIT { Empty->DestroyWorld(false); };
    TestTrue(TEXT("没有地面不得生成支点"),
        Module::CheckGround(*Empty,Fresh) == EPlacement::NeedSupport && !Fresh.Contacts);
    return true;
}
#endif
