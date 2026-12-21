#include "Building/GHBlueprintInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCurvedTowerTest,"GalaxyHaven.GameTools.CurvedTower",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHCurvedTowerTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Root;
    Root.Id = Root.FloorId = 1;
    for (int32 I = 2; I <= 7; ++I)
    {
        const auto Source = BlueprintPreset(I);
        TArray<uint8> Bytes;
        FBlueprintDesign Copy;
        if (!TestTrue(*FString::Printf(TEXT("组合 %d 可序列化"),I),
            EncodeBlueprint(Source,Bytes) && DecodeBlueprint(Bytes,Copy))) return false;
        for (int32 Rotation = 0; Rotation < 4; ++Rotation)
        for (bool bMirror : {false,true})
        {
            FConstructionPlan Plan;
            if (!TestTrue(TEXT("外接展开"),Blueprint::Expand({Root},Copy,Root,Rotation,bMirror,nullptr,Plan)
                == EPlacement::Ready && Plan.Added.Num() == Source.Parts.Num())) return false;
            int32 Id = 0;
            const auto Status = Validation::CheckBatch({Root},Plan.Added,{},{},Id);
            if (!TestTrue(*FString::Printf(TEXT("组合 %d 旋转 %d 镜像 %d，结果 %d，成员 %d"),I,Rotation,
                bMirror,int32(Status),Id),Status == EPlacement::Ready)) return false;
        }
    }

    for (int32 Radius : {200,400})
    {
        FPiece Roof;
        Roof.Kind = EPart::Module;
        Roof.Spec.Shape = Radius == 200 ? EGHShape::Cone : EGHShape::OuterCone;
        Roof.Spec.Material = 1;
        const auto Shell = Roof.CollisionBoxes();
        const FVector Origin = Roof.Extent();
        double Volume = 0.;
        FGHDrillShape ConnectedShell;
        TMap<FIntPoint,int32> Tops;
        for (const auto& B : Shell)
        {
            const auto Lower = Origin + B.Center - B.Extent, Upper = Origin + B.Center + B.Extent;
            Volume += ConnectedShell.Boxes.Emplace_GetRef(Lower,Upper).GetVolume();
            for (int32 X = int32(Lower.X)+5; X < Upper.X; X += 10)
            for (int32 Y = int32(Lower.Y)+5; Y < Upper.Y; Y += 10)
            {
                const FIntPoint Tile(X,Y);
                // 从下方检查每条竖线仅穿过一层屋面，顶圈下方必须保留内腔。
                if (Tops.Contains(Tile) || X*X+Y*Y >= Radius*Radius)
                {
                    AddError(TEXT("锥顶各圈重叠或伸出外檐"));
                    return false;
                }
                const int32 U = (X/20)*20+10, V = (Y/20)*20+10;
                int32 Ring = Radius;
                while (Ring > 40 && U*U+V*V < (Ring-40)*(Ring-40)) Ring -= 40;
                if (Lower.Z != (Radius-Ring)/2 || Upper.Z-Lower.Z != (Ring == 40 ? 20 : 24))
                {
                    AddError(TEXT("锥顶环带高度或接面厚度错误"));
                    return false;
                }
                Tops.Add(Tile,int32(Upper.Z));
            }
        }
        // 完整构件的 Connected() 快速路径不看盒子，显式用余料格式验证每层都有面接触。
        ConnectedShell.Remaining = .99f;
        if (!TestTrue(TEXT("首刀前壳体各圈按面连通"),
            ConnectedShell.Valid() && ConnectedShell.Connected())) return false;
        if (!TestTrue(TEXT("壳体体积、木材自重和整件计价一致"),
            Volume == (Radius == 200 ? 753600. : 3009600.) &&
            FMath::IsNearlyEqual(Module::Mass(Roof),Volume*.0005) &&
            Module::Cost(Roof.Spec) == (Radius == 200 ? 4 : 16))) return false;
        auto Stone = Roof;
        Stone.Spec.Material = 2;
        if (!TestTrue(TEXT("石材锥顶单片自重不能超过额定承载"),
            FMath::IsNearlyEqual(Module::Mass(Stone),Radius == 200 ? 1507.2 : 6019.2) &&
            Module::Mass(Stone)*.0098 <= Module::CapacityKN(Stone))) return false;
        for (int32 X = 5; X < Radius; X += 10)
        for (int32 Y = 5; Y < Radius; Y += 10)
            if (X*X+Y*Y < Radius*Radius && !Tops.Contains(FIntPoint(X,Y)))
            {
                AddError(TEXT("锥顶内圈或外檐有漏缝"));
                return false;
            }
        // 分别从未受损的实体顶面钻穿檐口、斜面和顶圈，重复同一刀不能扣除更多体积。
        for (const auto& Tile : {FIntPoint(Radius-15,25),FIntPoint(Radius/2+5,Radius/2-5),FIntPoint(5,5)})
        {
            auto Cut = Roof;
            const FVector Hit = FVector(Tile.X,Tile.Y,Tops.FindChecked(Tile)) - Origin;
            if (!TestTrue(TEXT("新锥顶首刀后余料可复制，接面仍连通"),
                Cut.CutLocal(Hit,50.) && Cut.Drill.Valid() && Cut.Drill.Connected() &&
                Cut.Drill.Remaining > 0.f && Cut.Drill.Remaining < 1.f)) return false;
            const auto Before = Cut.Drill;
            if (!TestTrue(TEXT("孔洞不留碰撞，不可重复命中"),
                !Cut.CollisionBoxes().ContainsByPredicate([&](const Wall::FBoxPart& B)
                {
                    return FMath::Abs(B.Center.X-Hit.X) < B.Extent.X &&
                        FMath::Abs(B.Center.Y-Hit.Y) < B.Extent.Y;
                }) && !Cut.CutLocal(Hit,50.) && Cut.Drill == Before)) return false;
        }

        UE_LOG(LogTemp,Display,TEXT("CurvedTower coneRadius=%d boxes=%d volumeCm3=%.0f price=%d"),
            Radius,Shell.Num(),Volume,Module::Cost(Roof.Spec));
        TSet<FIntPoint> Surface;
        for (int32 I = 0; I < 4; ++I)
        {
            FPiece P;
            P.Kind = EPart::Module;
            P.Spec.Shape = Radius == 200 ? EGHShape::ArcWall : EGHShape::OuterWall;
            P.Spec.Material = 1;
            P.LocalCm = FIntVector((I==0 || I==3 ? 1 : -1)*Radius/2,(I<2 ? 1 : -1)*Radius/2,130);
            P.Rotation = 6*I;
            const auto Boxes = P.CollisionBoxes();
            for (const auto& Box : Boxes)
                for (double X = Box.Center.X-Box.Extent.X+5; X < Box.Center.X+Box.Extent.X; X += 10)
                {
                    auto Q = P.Pose().TransformPosition(FVector(X, Box.Center.Y, 0.));
                    const FIntPoint Key(FMath::RoundToInt(Q.X),FMath::RoundToInt(Q.Y));
                    if (!TestFalse(TEXT("扇区边界不重复"),Surface.Contains(Key))) return false;
                    Surface.Add(Key);
                }
            if (!TestTrue(TEXT("外缘钻切保留余料"),P.CutLocal(Boxes[0].Center,30.) && P.Drill.Edited() &&
                P.Drill.Remaining > 0.f && P.Drill.Valid())) return false;
        }
        for (int32 X = -Radius+5; X < Radius; X += 10)
        for (int32 Y = -Radius+5; Y < Radius; Y += 10)
        {
            const int32 R2 = X*X+Y*Y;
            const bool bWall = R2 < Radius*Radius && R2 >= (Radius-20)*(Radius-20);
            if (!TestEqual(TEXT("四段闭环覆盖两个同心圆之间的全部模数格"),Surface.Contains(FIntPoint(X,Y)),bWall))
                return false;
        }
    }
    return true;
}
#endif
