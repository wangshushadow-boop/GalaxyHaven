#include "Building/GHPartShape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHConstructionInternal.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHStockSolid.h"
#include "Building/GHSupportIndex.h"
#include "Inventory/GHStock.h"
#include "Misc/AutomationTest.h"
#include <limits>

namespace GH::Building::StockTests
{
    static FPiece Piece(int32 Id, EGHShape Shape, FVector Center, int32 Root = 1)
    {
        FPiece P;
        P.Id = Id;
        P.FloorId = Root;
        P.Contacts = Id == Root;
        P.Kind = EPart::Module;
        P.Spec.Shape = Shape;
        P.Spec.Material = 1;
        verify(Module::SetCenter(P,Center));
        return P;
    }

    static double MeshVolume(const FPiece& Part)
    {
        TArray<FVector> Points;
        TArray<int32> Triangles;
        Module::Mesh(Part,Points,Triangles);
        double Total = 0.;
        for (int32 I = 0; I < Triangles.Num(); I += 3)
            Total += Points[Triangles[I]].Dot(Points[Triangles[I+1]].Cross(Points[Triangles[I+2]]));
        return Total/6.;
    }

    static bool Meets(const FPiece& A, const FPiece& B)
    {
        int32 Direction;
        FVector Local;
        return Module::ContactFace(A,B,Local,Direction);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockGeometryTest,"GalaxyHaven.Building.StockGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockGeometryTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::StockTests;
    TestEqual(TEXT("四个规格"),Module::Catalog().Num(),4);
    const double Lengths[] = {20.,100.,200.,400.};
    for (const auto& Row : Module::Catalog())
    for (uint8 Mat = 1; Mat <= GH::Stock::MaterialCount; ++Mat)
    {
        auto P = Piece(1,Row.Shape,FVector::ZeroVector);
        P.Spec.Material = Mat;
        const double L = Lengths[int32(Row.Shape)-1];
        TestTrue(TEXT("截面、长度和材质"),Row.Size == FIntVector(20,20,int32(L)) &&
            Module::ValidSpec(P.Spec) && Module::StockCm(Row.Shape) == L);
        P.Twist = FQuat(FVector::RightVector,UE_DOUBLE_HALF_PI);
        TestTrue(TEXT("转向后同一方材可作梁"),P.Pose().GetUnitAxis(EAxis::Z).Equals(FVector::ForwardVector,1.e-7)
            && Module::VolumeCm3(P) == 400.*L && FMath::IsNearlyEqual(MeshVolume(P),400.*L,.0001));
    }
    auto P = Piece(2,EGHShape::Rod4,FVector::ZeroVector);
    auto Invalid = P.Spec;
    Invalid.Shape = EGHShape(255);
    TestFalse(TEXT("旧编号拒绝"),Module::ValidSpec(Invalid));
    Invalid = P.Spec;
    Invalid.StartCm = std::numeric_limits<double>::quiet_NaN();
    TestFalse(TEXT("非有限值拒绝"),Module::ValidSpec(Invalid));
    Invalid = P.Spec;
    Invalid.StartSlope.X = 2.;
    Invalid.EndCm = 20.;
    TestFalse(TEXT("角点相切会退化"),Module::ValidSpec(Invalid));

    const FVector A = FVector::ZeroVector;
    const FVector B(200.,0.,200.);
    const FVector Up = FVector::UpVector;
    const double L = FMath::Sqrt(80000.);
    if (!TestTrue(TEXT("45 度双端斜切"),Module::Span(P,A,B,Up,-Up))) return false;
    TestTrue(TEXT("轴长与最小毛坯分别计算"),FMath::IsNearlyEqual(Module::SpanCm(P.Spec),L,.0001) &&
        FMath::IsNearlyEqual(Module::RequiredCm(P.Spec),L+20.,.0001));
    TestTrue(TEXT("斜切体积"),FMath::IsNearlyEqual(MeshVolume(P),400.*L,.0001));
    TArray<TArray<FVector>> Hulls;
    Module::Hulls(P,Hulls);
    if (!TestTrue(TEXT("一个八顶点凸体"),Hulls.Num() == 1 && Hulls[0].Num() == 8)) return false;
    for (const auto& V : Hulls[0])
    {
        const double Z = P.Pose().TransformPosition(V).Z;
        TestTrue(TEXT("端头贴合水平支座"),FMath::Abs(Z) < .0001 || FMath::Abs(Z-200.) < .0001);
    }
    for (const double X : {-10.,10.})
    for (const double Y : {-10.,10.})
    {
        const FVector Low(X,Y,-.5*L+P.Spec.StartSlope.X*X+P.Spec.StartSlope.Y*Y);
        const FVector High(X,Y,.5*L+P.Spec.EndSlope.X*X+P.Spec.EndSlope.Y*Y);
        TestTrue(TEXT("两支座平行时四条实际纵棱都与中心线等长"),
            Hulls[0].ContainsByPredicate([&](FVector V){ return V.Equals(Low,1.e-6); }) &&
            Hulls[0].ContainsByPredicate([&](FVector V){ return V.Equals(High,1.e-6); }) &&
            FMath::IsNearlyEqual(FVector::Dist(Low,High),L,.0001));
    }
    const auto Foot = Piece(1,EGHShape::Cube,FVector(0.,0.,-10.));
    const auto Head = Piece(3,EGHShape::Cube,FVector(200.,0.,210.),3);
    TestTrue(TEXT("斜杆双端有效且外包盒不误判"),Meets(P,Foot) && Meets(Head,P) &&
        !Validation::Overlaps(P,Foot,0.) && !Validation::Overlaps(Head,P,0.));
    for (const double S : {280.,L})
    {
        // 与斜坡横向平行的截面边中点处切面无额外偏移。
        const auto World = P.Pose().TransformPosition(FVector(10.,0.,S-.5*L));
        FVector Snap;
        TestTrue(TEXT("末格与端头可分别选中"),Module::SnapPoint(P,World,P.Pose().GetUnitAxis(EAxis::X),Snap) &&
            Snap.Equals(World,1.e-6));
    }
    const auto Before = P;
    TestFalse(TEXT("四米中心线的斜切件毛坯超限"),
        Module::Span(P,A,B.GetSafeNormal()*400.,Up,-Up));
    TestFalse(TEXT("轴平行支座拒绝"),Module::Span(P,A,FVector(20.,0.,0.),Up,-Up));
    TestTrue(TEXT("拒绝后姿态和形状不变"),P.Spec == Before.Spec && P.Pose().Equals(Before.Pose()));
    TestFalse(TEXT("不允许截短时补回旧斜面一角"),Module::Shorten(P,true,L-2.));
    TestTrue(TEXT("30 度支撑"),Module::Span(P,A,FVector(100.*FMath::Sqrt(3.),0.,100.),Up,-Up) &&
        FMath::IsNearlyEqual(Module::RequiredCm(P.Spec),200.+20.*FMath::Sqrt(3.),.0001));
    TestTrue(TEXT("斜端钻损实际体积"),P.CutLocal(FVector(0.,0.,-100.),10.) &&
        Module::VolumeCm3(P) < 80000. && FMath::IsNearlyEqual(MeshVolume(P),Module::VolumeCm3(P),.0001));

    // 8.2 m 的斜撑横向为 +Y。远端斜面在两条横轴各偏 0.5，单独选轴会把末段拧转 45°。
    {
        TArray<FPiece> Supports;
        const auto Seat = [&](FVector Point,FVector Normal)
        {
            const int32 Id = Supports.Num()+1;
            auto& Pile = Supports.Add_GetRef(Piece(Id,EGHShape::Cube,Point-Normal*10.,Id));
            Pile.Twist = FRotationMatrix::MakeFromZ(Normal).ToQuat();
            Pile.Body = NewObject<UGHBuildingBox>();
            Pile.Body->PieceIndex = Id-1;
            return FHitResult(nullptr,Pile.Body.Get(),Point,Normal);
        };
        const auto NearHit = Seat(A,Up);
        const auto FarHit = Seat(FVector(492.,0.,656.),FVector(-1.,.5,-.5).GetSafeNormal());
        FGHBuildRequest Request;
        Request.Pattern = EGHBuildPattern::Span;
        Request.Spec.Material = 1;
        Request.Spec.Shape = EGHShape::Rod4;
        FGHInventorySnapshot Bag;
        Bag.Stock.Init(0,GH::Stock::SlotCount);
        const int32 Slot = GH::Stock::Index(1,EGHShape::Rod4);
        Bag.Stock[Slot] = 3;
        FConstructionPlan Trial;
        if (!TestTrue(TEXT("不平行支座自动拼成三段斜撑"),
            Construction::Span(Supports,Bag,Request,NearHit,FarHit,Trial) == EPlacement::Ready &&
            Trial.Added.Num() == 3 && Trial.Cost.Required(Slot) == 3)) return false;
        double Required = 0.;
        for (int32 I = 0; I < Trial.Added.Num(); ++I)
        {
            const auto& PieceAt = Trial.Added[I];
            Required += Module::RequiredCm(PieceAt.Spec);
            TestTrue(TEXT("跨内截面不拧转，接缝平切并实际相连"),
                PieceAt.Pose().GetUnitAxis(EAxis::X).Equals(FVector::RightVector,1.e-6) &&
                (!I || (PieceAt.Spec.StartSlope.IsZero() && Trial.Added[I-1].Spec.EndSlope.IsZero() &&
                    Module::Supports(Trial.Added[I-1],PieceAt) &&
                    !Validation::Overlaps(Trial.Added[I-1],PieceAt,0.))));
        }
        TestTrue(TEXT("两端真实斜切余量与整跨选料一致"),
            Trial.Added.Last().Spec.EndSlope.Equals(FVector2D(.5,.5),1.e-6) &&
            FMath::IsNearlyEqual(Required,820.+7.5+10.,.001));
    }

    const auto Base = Piece(1,EGHShape::Rod1,A);
    auto Side = Piece(2,EGHShape::Rod1,FVector(20.,0.,80.));
    TestTrue(TEXT("20% 搭接仍合法"),Meets(Base,Side));
    Module::FContactPatches Patches;
    Module::ContactFaces(Base,Side,Patches);
    TestTrue(TEXT("格点不重复增加面积"),Patches.Num() == 1 && Patches[0].Area == 400.);
    for (FVector Center : {FVector(20.,20.,0.),FVector(20.,20.,100.),FVector(20.,0.,10.)})
    {
        Module::SetCenter(Side,Center);
        TestFalse(TEXT("共边、共角与格距不符"),Meets(Base,Side));
    }
    Module::SetCenter(Side,FVector(19.99,0.,0.));
    TestTrue(TEXT("最终穿插拒绝"),Validation::Overlaps(Base,Side,0.));

    auto Trim = Piece(5,EGHShape::Rod4,FVector(0.,0.,135.));
    Trim.Spec.EndCm = 270.;
    Trim.ModuleDamage = 7;
    Trim.BrokenSupports.Add(9);
    const auto Original = Trim;
    for (const double Length : {0.,270.,271.,-10.})
        TestFalse(TEXT("非法截短或无变化"),Module::Shorten(Trim,true,Length));
    TestTrue(TEXT("截短失败不动原件"),Trim.Spec == Original.Spec && Trim.Pose().Equals(Original.Pose()));
    TestTrue(TEXT("从首端截短保留原件、断边和损伤"),Module::Shorten(Trim,true,200.) &&
        Trim.Spec.StartCm == 70. && Trim.Id == 5 && Trim.ModuleDamage == 7 && Trim.BrokenSupports.Contains(9));
    FVector Snap;
    TestTrue(TEXT("截首端不重排旧网格"),Module::SnapPoint(Trim,FVector(10.,0.,80.),FVector::ForwardVector,Snap) &&
        Snap.Equals(FVector(10.,0.,80.)));
    TestTrue(TEXT("从尾端截短后保留首端"),Module::Shorten(Trim,false,120.) &&
        Trim.Pose().TransformPosition(FVector(0.,0.,-60.)).Equals(FVector(0.,0.,70.)));

    auto Angled = Piece(6,EGHShape::Rod4,FVector(8.4,-4.2,199.7));
    Angled.Floor = FTransform(FRotator(12.,-8.,23.),FVector(1245.,654.,231.));
    Angled.Twist = FQuat(FVector::RightVector,UE_DOUBLE_PI/6.);
    const auto Former = Angled.Pose();
    const FVector Notch(10.,0.,80.);
    const auto HitAt = [&](double Z)
    {
        return Geometry::BlastHits(Angled,Former.TransformPosition(FVector(0.,0.,Z)),.5);
    };
    if (!TestTrue(TEXT("连续旋转件先钻孔再截去首端，保留区仍有材料"),
        Angled.CutLocal(Notch,18.) && Module::Shorten(Angled,true,260.) &&
        Validation::ValidPlacement(Angled) && HitAt(190.) && !HitAt(-190.))) return false;
    const auto Now = Angled.Pose();
    TestTrue(TEXT("截去首端后，钻孔和原尾端在世界中均未偏移"),
        !Geometry::BlastHits(Angled,Former.TransformPosition(Notch),.5) &&
        Now.TransformPosition(FVector(0.,0.,130.)).Equals(Former.TransformPosition(FVector(0.,0.,200.)),1.e-5) &&
        FMath::IsNearlyEqual(MeshVolume(Angled),Module::VolumeCm3(Angled),.0001));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockSupportTest,"GalaxyHaven.Building.StockSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockSupportTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::StockTests;
    auto Base = Piece(1,EGHShape::Rod1,FVector(-40.,0.,50.));
    auto Beam = Piece(2,EGHShape::Rod2,FVector(0.,0.,110.));
    Beam.Rotation = 2;
    auto Pillar = Piece(3,EGHShape::Rod1,FVector(40.,0.,50.),3);
    TArray<FPiece> Model{Base,Beam};
    TArray<int32> Changed;
    RebuildContacts(Model,{2},Changed);
    TestTrue(TEXT("先架梁"),Model[1].ReferencesSupport(1));
    Model.Add(Pillar);
    RebuildContacts(Model,{3},Changed);
    TestTrue(TEXT("后补柱自动接入旧件"),Model[1].ReferencesSupport(3) && Changed.Contains(1));
    TArray<FPiece> Reverse{Pillar,Beam,Base};
    RebuildContacts(Reverse,{3,1,2},Changed);
    TestTrue(TEXT("反序拼搭结果一致"),Reverse[1].SupportCount() == 2 && Reverse[1].ReferencesSupport(1) &&
        Reverse[1].ReferencesSupport(3));
    Model[1].BrokenSupports.Add(1);
    RebuildContacts(Model,{1,2,3},Changed);
    TestFalse(TEXT("补柱不复活断边"),Module::Supports(Model[0],Model[1]));
    TestTrue(TEXT("截短支柱"),Module::Shorten(Model[2],false,80.));
    RebuildContacts(Model,{3},Changed);
    TestFalse(TEXT("失去的接面不留旧边"),Model[1].ReferencesSupport(3));
    const auto Detached = DetachedGroups(Model,1);
    TestTrue(TEXT("失去支柱的梁脱落"),Detached.Num() == 1 && Detached[0].Num() == 1 && Detached[0][0] == 2);

    const auto Anchor = Piece(1,EGHShape::Cube,FVector(0.,0.,10.));
    auto Long = Piece(2,EGHShape::Rod4,FVector(0.,0.,220.));
    Long.HostId = 1;
    int32 Problem = 0;
    TestTrue(TEXT("正常承重"),Validation::CheckBatch({Anchor},{Long},{},{},Problem) == EPlacement::Ready && !Problem);
    TestTrue(TEXT("预警不中止"),Validation::CheckBatch({Anchor},{Long},{},FLoadRules(.02),Problem) ==
        EPlacement::Ready && Problem > 0);
    TArray<FPiece> Pending{Anchor,Long};
    TArray<TArray<int32>> Groups;
    Changed.Reset();
    TestTrue(TEXT("提交时真实断裂"),EvaluateStock(Pending,1,FLoadRules(.02),Groups,Changed) &&
        !Changed.IsEmpty() && !Groups.IsEmpty() && Pending[1].BrokenSupports.Contains(1));
    TestTrue(TEXT("试算未修改快照"),Anchor.Contacts && Long.BrokenSupports.IsEmpty());
    auto Island = Anchor;
    Island.Contacts = 0;
    TestTrue(TEXT("无锚不得借超载提交"),Validation::CheckBatch({Island},{Long},{},FLoadRules(.02),Problem) ==
        EPlacement::NeedSupport);
    auto Invalid = Long;
    Invalid.Twist = FQuat(0.,0.,0.,0.);
    TestTrue(TEXT("旋转非法拒绝"),Validation::CheckBatch({Anchor},{Invalid},{},{},Problem) == EPlacement::Invalid);
    return true;
}
#endif
