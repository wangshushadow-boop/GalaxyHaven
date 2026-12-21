#include "Building/GHPartShape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHModulePlacement.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildValidation.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPartFitTest, "GalaxyHaven.GameTools.PartFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPartFitTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Root;
    Root.FloorId = Root.Id = 1;
    Root.Floor = FTransform(FRotator(0,15,0), FVector(1100,340,-30));
    const auto Make = [&](EGHShape Shape, int32 X, int32 Y, int32 Turns = 0)
    {
        FPiece P;
        P.Id = 2;
        P.Spec.Shape = Shape;
        P.Spec.Material = 1;
        const auto Status = Module::Fit(Root,Root.Floor.TransformPosition(FVector(X,Y,0)),
            Root.Floor.GetUnitAxis(EAxis::Z),Turns,P);
        TestTrue(TEXT("旋转基准贴合"), Status == EPlacement::Ready && Root.Supports(P));
        return P;
    };
    // 按世界厘米的 5cm 采样网格独立求铺设面积，不允许一处由两件重复覆盖。
    const auto Area = [&](TArray<FPiece> Tiles, int32 Expected)
    {
        TSet<FIntPoint> Cells;
        for (const auto& P : Tiles)
        {
            const auto Frame = P.Pose().GetRelativeTransform(Root.Floor);
            for (const auto& Box : P.CollisionBoxes())
            {
                const auto B = FBox::BuildAABB(Box.Center,Box.Extent).TransformBy(Frame);
                for (int32 X = FMath::RoundToInt(B.Min.X); X < FMath::RoundToInt(B.Max.X); X += 5)
                for (int32 Y = FMath::RoundToInt(B.Min.Y); Y < FMath::RoundToInt(B.Max.Y); Y += 5)
                {
                    const FIntPoint Key(X,Y);
                    if (Cells.Contains(Key) || X < -200 || Y < -200 || X >= 200 || Y >= 200) return false;
                    Cells.Add(Key);
                }
            }
        }
        return Cells.Num()*25 == Expected;
    };
    TestTrue(TEXT("四方板无缝拼成整板"),Area({Make(EGHShape::Tile2,-100,-100),Make(EGHShape::Tile2,100,-100),
        Make(EGHShape::Tile2,-100,100),Make(EGHShape::Tile2,100,100)},160000));
    TestTrue(TEXT("半板互补"),Area({Make(EGHShape::HalfPlate,0,-100),Make(EGHShape::HalfPlate,0,100)},160000));
    auto A = Make(EGHShape::Triangle,100,100);
    auto B = Make(EGHShape::Triangle,100,100,2);
    B.Id = 3;
    TestTrue(TEXT("三角板 180 度互补"),Area({A,B},40000));
    int32 Rejected = 0;
    TestTrue(TEXT("互补实体可同批通过"),Validation::CheckBatch({Root},{A,B},{},{},Rejected) == EPlacement::Ready);
    B.Rotation = A.Rotation;
    TestTrue(TEXT("同向实体重叠拒绝"),Validation::CheckBatch({Root},{A,B},{},{},Rejected) == EPlacement::Occupied);

    const auto Tile = Make(EGHShape::Tile1,-150,-150);
    int32 LowerId = 0;
    FVector Marker;
    TestTrue(TEXT("接头标记落在旋转基座的实际接触面上"),
        SelectJoint({Root},Tile,0,LowerId,&Marker) == EPlacement::Ready && LowerId == Root.Id &&
        Marker.Equals(Root.Floor.TransformPosition(FVector(-150,-150,0)),.01));
    auto Cut = Tile;
    Cut.BrokenSupports.Add(Root.Id);
    TestTrue(TEXT("断边保持原身份，重复敲击和伪造端点不转接"),
        SelectJoint({Root},Cut,0,LowerId,&Marker) == EPlacement::BrokenJoint && LowerId == Root.Id &&
        SelectJoint({Root},Cut,2,LowerId,&Marker) == EPlacement::Invalid &&
        !Root.Supports(Cut) && Cut.BrokenSupports.Num() == 1);
    const auto Aim = Tile.Pose().TransformPosition(FVector(200,100,0));
    FConstructionPlan Draw;
    FIntPoint End;
    TestTrue(TEXT("拖铺三乘二，计价和选区一致"),
        Module::Repeat({Root},Tile,Aim+FVector(0,0,500),-FVector::UpVector,End,Draw) == EPlacement::Ready &&
        Draw.Added.Num() == 6 && End == FIntPoint(2,1) && Draw.Cost.Required(GH::Inventory::Wood) == 6);
    const FVector Far = Tile.Pose().TransformPosition(FVector(800,0,500));
    FConstructionPlan TooWide;
    TestTrue(TEXT("超过选区先拒绝，无可执行件"),Module::Repeat({Root},Tile,Far,-FVector::UpVector,End,TooWide)
        == EPlacement::Limit && TooWide.Added.IsEmpty() && !TooWide.Cost.HasCharge());

    const auto Rod = Make(EGHShape::Rod1,10,10);
    FPiece Top;
    Top.Id = 3;
    Top.Spec = Rod.Spec;
    TestTrue(TEXT("杆端对心接长"),Module::Fit(Rod,Rod.Pose().TransformPosition(FVector(0,0,50)),
        FVector::UpVector,0,Top) == EPlacement::Ready && Top.LocalCm == FIntVector(10,10,150));
    FBlueprintDesign Assembly, Copy;
    TArray<FPiece> Built;
    TArray<uint8> Bytes;
    TestTrue(TEXT("不选地基仍可保存和重载杆件"), CaptureBlueprint({Root,Rod,Top},{3,2},2,Assembly,Built) ==
        EPlacement::Ready && EncodeBlueprint(Assembly,Bytes) && DecodeBlueprint(Bytes,Copy) &&
        Copy.Parts.Num() == 2 && !Copy.Parts[0].FloorId && Copy.Parts[1].HostId == 1);
    FConstructionPlan Repeated;
    TestTrue(TEXT("拼接到另一根杆不复制根"), Blueprint::Expand({Root,Rod,Top},Copy,Top,0,false,nullptr,Repeated) ==
        EPlacement::Ready && Repeated.Added.Num() == 2 && Repeated.Added[0].HostId == Top.Id &&
        Repeated.Added[0].LocalCm.Z == 250 && Top.Supports(Repeated.Added[0]));
    return true;
}
#endif
