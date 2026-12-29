#include "Building/GHPartShape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildBaseline.h"
#include "Building/GHBuildPreview.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHConstructionInternal.h"
#include "Inventory/GHInventoryComponent.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHStockSolid.h"
#include "Inventory/GHStock.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/GHSupportTest.h"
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
        return Module::ContactFace(A,B);
    }

    // 同一根 4 m 方材，按 20 cm 间隔在侧面开槽。单独保留切断整截面的对照。
    static bool MeasureCuts(int32 Count, bool bThrough)
    {
        constexpr int32 Warmup = 3, Samples = 40;
        const double Radius = bThrough ? 22. : 10.;
        const int32 Volume = 160000 - (bThrough ? 8000 : Count*500);
        TArray<double> Times;
        double First = 0.;
        int32 Boxes = 0;
        for (int32 I = -Warmup-1; I < Samples; ++I)
        {
            auto Stock = Piece(1,EGHShape::Rod4,FVector::ZeroVector);
            const double Start = FPlatformTime::Seconds();
            FVector Center = FVector::ZeroVector;
            for (int32 J = 0; J < Count; ++J)
            {
                Center = bThrough ? FVector::ZeroVector : FVector(10.,0.,20.*J-150.);
                if (!Stock.CutLocal(Center,Radius)) return false;
            }
            const bool bConnected = Stock.Connected();
            const double Ms = 1000.*(FPlatformTime::Seconds()-Start);
            if (bConnected == bThrough || Stock.VolumeCm3() != Volume) return false;
            const auto Shape = Stock.Drill;
            if (Stock.CutLocal(Center,Radius) || Stock.Drill != Shape) return false;
            Boxes = Stock.BoxCount();
            if (I == -Warmup-1) First = Ms;
            if (I >= 0) Times.Add(Ms);
        }
        Times.Sort();
        UE_LOG(LogTemp,Display,TEXT("StockPerf drill cuts=%d through=%d boxes=%d volume_cm3=%d connected=%d ")
            TEXT("warmup=%d n=%d first_ms=%.6f median_ms=%.6f p95_ms=%.6f max_ms=%.6f"),
            Count,int32(bThrough),Boxes,Volume,int32(!bThrough),Warmup,Samples,First,
            .5*(Times[(Samples-1)/2]+Times[Samples/2]),Times[(Samples*95+99)/100-1],Times.Last());
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockGeometryTest,"GalaxyHaven.Building.StockGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStockGeometryTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::StockTests;
    if (Baseline::Enabled())
    {
        for (int32 Count : {1,8,16})
            if (!TestTrue(FString::Printf(TEXT("侧切 %d 次的体积、连通与重复切削"),Count),MeasureCuts(Count,false)))
                return false;
        if (!TestTrue(TEXT("切断截面的两段余料不连通"),MeasureCuts(1,true))) return false;
    }
    {
        using namespace Module::Solid;
        using gametools::math::signed_area;
        auto Inside = gametools::math::axis_rectangle<FOutline>(FVector(-2.,-1.,0.),FVector(2.,1.,0.),2,0.,true);
        auto Outside = Inside;
        Clip(Inside,FVector::ForwardVector,1.,&Outside);
        FVector Center;
        TestTrue(TEXT("内外侧共享裁切边，面积与形心保持方向"),
            signed_area(Inside,FVector::UpVector,&Center) == 6. && Center.Equals(FVector(-.5,0.,0.)) &&
            signed_area(Outside,FVector::UpVector) == 2. && signed_area(Inside,-FVector::UpVector) == -6.);
        Clip(Inside,FVector::ForwardVector,1.,&Outside);
        TestTrue(TEXT("只在边界相交时不扣面积"),signed_area(Inside,FVector::UpVector) == 6. &&
            signed_area(Outside,FVector::UpVector) == 0.);
    }
    TestEqual(TEXT("四个规格"),Module::Catalog().Num(),4);
    {
        auto Grooved = Piece(1,EGHShape::Rod1,FVector::ZeroVector);
        for (int32 Z = -30; Z <= 30; Z += 20)
            if (!TestTrue(TEXT("连续侧切"),Grooved.CutLocal(FVector(10,0,Z),10.))) return false;
        const auto Snapshot = Grooved;
        TestTrue(TEXT("复杂余料使用位图且保留体积"),Snapshot.Drill.Voxelized() &&
            Snapshot.VolumeCm3() == 38000. && Snapshot.Connected());
        TArray<uint8> Bytes;
        FMemoryWriter Writer(Bytes);
        if (!TestTrue(TEXT("只传占用位"),Grooved.Drill.Serialize(Writer) &&
            Bytes.Num() == Snapshot.Drill.VoxelBytes())) return false;
        FMemoryReader Reader(Bytes);
        FGHDrillShape Copy;
        TestTrue(TEXT("解码后几何一致"),Copy.Serialize(Reader) && Reader.AtEnd() && Copy == Snapshot.Drill);
        TestTrue(TEXT("切除带槽半边后恢复为单盒，原快照不变"),
            Grooved.CutLocal(FVector(60,0,0),60.*FMath::Sqrt(3.)) && Grooved.BoxCount() == 1 &&
            !Grooved.Drill.Voxelized() && Grooved.VolumeCm3() == 20000. && Snapshot.Drill == Copy);
    }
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
            && P.VolumeCm3() == 400.*L && FMath::IsNearlyEqual(MeshVolume(P),400.*L,.0001));
    }
    auto P = Piece(2,EGHShape::Rod4,FVector::ZeroVector);
    auto Invalid = P.Spec;
    Invalid.Shape = EGHShape(255);
    TestFalse(TEXT("旧编号拒绝"),Module::ValidSpec(Invalid));
    Invalid = P.Spec;
    Invalid.StartCm = std::numeric_limits<double>::quiet_NaN();
    TestFalse(TEXT("非有限值拒绝"),Module::ValidSpec(Invalid));
    Invalid = P.Spec;
    Invalid.StartCm = -1.;
    TestFalse(TEXT("截短起点超出毛坯时拒绝"),Module::ValidSpec(Invalid));

    {
        const FVector Half(10.,10.,100.);
        const auto EdgeX = ProjectStockEdge(FVector(210.,15.,35.),-FVector::ForwardVector,Half,6.);
        const auto EdgeY = ProjectStockEdge(FVector(-15.,-210.,-35.),FVector::RightVector,Half,6.);
        TestTrue(TEXT("擦过两种长边时保留沿边位置"),EdgeX && EdgeY &&
            EdgeX->Point.Equals(FVector(10.,10.,35.)) && EdgeY->Point.Equals(FVector(-10.,-10.,-35.)));
        const auto Tip = ProjectStockEdge(FVector(-15.,3.,300.),-FVector::UpVector,Half,6.);
        TestTrue(TEXT("移出端面仍保留左右方向和沿棱坐标"),Tip && Tip->Point.Equals(FVector(-10.,3.,100.)));
        const FStockEdge Near{FVector::ZeroVector,100.,25.,2};
        TestTrue(TEXT("较近面优先，同深度比较准星距离与编号"),
            Near.Before({FVector::ZeroVector,110.,1.,1}) && !Near.Before({FVector::ZeroVector,100.,1.,1}) &&
            Near.Before({FVector::ZeroVector,100.,25.,3}));
        TestFalse(TEXT("背对构件时不吸附"),ProjectStockEdge(
            FVector(-15.,3.,300.),FVector::UpVector,Half,6.).IsSet());
        TestFalse(TEXT("超出侧边吸附范围时放开"),ProjectStockEdge(
            FVector(210.,17.,35.),-FVector::ForwardVector,Half,6.).IsSet());
        TestFalse(TEXT("关闭吸附后不补射侧边"),ProjectStockEdge(
            FVector(210.,11.,35.),-FVector::ForwardVector,Half,0.).IsSet());
    }
    const FVector A = FVector::ZeroVector;
    const FVector B(200.,0.,200.);
    const FVector Up = FVector::UpVector;
    const double L = FMath::Sqrt(80000.);
    if (!TestTrue(TEXT("45 度斜撑可跨接"),Module::Span(P,A,B,Up,-Up))) return false;
    TestTrue(TEXT("端面中心在两处接点，用料等于实际轴长"),
        P.Pose().TransformPosition(FVector(0.,0.,-.5*L)).Equals(A,1.e-6) &&
        P.Pose().TransformPosition(FVector(0.,0.,.5*L)).Equals(B,1.e-6) &&
        FMath::IsNearlyEqual(Module::SpanCm(P.Spec),L,.0001));
    TestTrue(TEXT("斜撑体积"),FMath::IsNearlyEqual(MeshVolume(P),400.*L,.0001));
    TArray<FVector> Vertices;
    TArray<int32> Indices;
    Module::Mesh(P,Vertices,Indices);
    if (!TestTrue(TEXT("方材网格八个顶点、十二个三角形"),Vertices.Num() == 8 && Indices.Num() == 36)) return false;
    for (const double X : {-10.,10.})
    for (const double Y : {-10.,10.})
    {
        const FVector Low(X,Y,-.5*L), High(X,Y,.5*L);
        TestTrue(TEXT("两端垂直于轴线，四条纵棱都与中心线等长"),
            Vertices.ContainsByPredicate([&](FVector V){ return V.Equals(Low,1.e-6); }) &&
            Vertices.ContainsByPredicate([&](FVector V){ return V.Equals(High,1.e-6); }) &&
            FMath::IsNearlyEqual(FVector::Dist(Low,High),L,.0001));
    }
    const auto Foot = Piece(1,EGHShape::Cube,FVector(0.,0.,-10.));
    const auto Head = Piece(3,EGHShape::Cube,FVector(200.,0.,210.),3);
    TestTrue(TEXT("斜撑两端与支座局部交叠并传力"),Meets(P,Foot) && Meets(Head,P) &&
        Module::Solid::Intersects(P,Foot) && Module::Solid::Intersects(Head,P));
    const auto LastCell = P.Pose().TransformPosition(FVector(10.,0.,270.-.5*L));
    FVector Selected;
    TestTrue(TEXT("末格和端面中心可分别选中"),
        Module::SnapPoint(P,LastCell,P.Pose().GetUnitAxis(EAxis::X),Selected) && Selected.Equals(LastCell,1.e-6) &&
        Module::SnapPoint(P,B,P.Pose().GetUnitAxis(EAxis::Z),Selected) && Selected.Equals(B,1.e-6));
    const auto Before = P;
    TestFalse(TEXT("超过四米毛坯拒绝"),Module::Span(P,A,B.GetSafeNormal()*401.,Up,-Up));
    TestFalse(TEXT("重合端点拒绝"),Module::Span(P,A,A,Up,-Up));
    TestTrue(TEXT("拒绝后姿态和形状不变"),P.Spec == Before.Spec && P.Pose().Equals(Before.Pose()));
    TestTrue(TEXT("斜撑截首端保留尾端"),Module::Shorten(P,true,L-2.) &&
        P.Pose().TransformPosition(FVector(0.,0.,.5*L-1.)).Equals(B,1.e-6));
    TestTrue(TEXT("平端斜撑可用满四米毛坯"),Module::Span(P,A,B.GetSafeNormal()*400.,Up,-Up) &&
        Module::SpanCm(P.Spec) == 400.);
    TestTrue(TEXT("支座法线只辅助定向"),Module::Span(P,A,FVector(20.,0.,0.),Up,-Up));
    TestTrue(TEXT("30 度支撑"),Module::Span(P,A,FVector(100.*FMath::Sqrt(3.),0.,100.),Up,-Up) &&
        FMath::IsNearlyEqual(Module::SpanCm(P.Spec),200.,.0001));
    TestTrue(TEXT("斜撑钻损实际体积"),P.CutLocal(FVector(0.,0.,-100.),10.) &&
        P.VolumeCm3() < 80000. && FMath::IsNearlyEqual(MeshVolume(P),P.VolumeCm3(),.0001));

    // 8.2 m 的斜撑横向为 +Y，远端支座倾斜也不改变跨内各段朝向。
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
            Required += Module::SpanCm(PieceAt.Spec);
            TestTrue(TEXT("跨内截面不拧转，接缝平切并实际相连"),
                PieceAt.Pose().GetUnitAxis(EAxis::X).Equals(FVector::RightVector,1.e-6) &&
                (!I || (Module::Supports(Trial.Added[I-1],PieceAt) &&
                    !Module::Solid::Intersects(Trial.Added[I-1],PieceAt))));
        }
        TestTrue(TEXT("平端不额外占用毛坯"),FMath::IsNearlyEqual(Required,820.,.001));
    }

    const auto Base = Piece(1,EGHShape::Rod1,A);
    auto Side = Piece(2,EGHShape::Rod1,FVector(20.,0.,80.));
    TestTrue(TEXT("20% 搭接仍合法"),Meets(Base,Side));
    Module::FContactGroups Patches;
    Module::ContactGroups(Base,Side,Patches);
    TestTrue(TEXT("按实际搭接长度计算面积"),Patches.Num() == 1 && Patches[0].Num() == 1 &&
        !Patches[0][0].bBroken && Patches[0][0].Area == 400.);
    Module::SetCenter(Side,FVector(20.,0.,10.));
    Module::ContactGroups(Base,Side,Patches);
    TestTrue(TEXT("错开半格时按九十厘米搭接计算面积与形心"),
        Patches.Num() == 1 && Patches[0].Num() == 1 && Patches[0][0].Area == 1800. &&
        Patches[0][0].Center.Equals(FVector(10.,0.,5.)) && Meets(Side,Base));
    for (FVector Center : {FVector(20.,20.,0.),FVector(20.,20.,100.),FVector(20.01,0.,10.)})
    {
        Module::SetCenter(Side,Center);
        TestFalse(TEXT("共边、共角或留缝没有有效接面"),Meets(Base,Side));
    }
    Module::SetCenter(Side,FVector(19.99,0.,0.));
    int32 Problem = 0;
    TestTrue(TEXT("局部交叠形成接头，允许放置"),Module::Solid::Intersects(Base,Side) && Meets(Base,Side) &&
        Validation::CheckBatch({Base},{Side},{},Problem) == EPlacement::Ready && !Problem);
    Module::SetCenter(Side,A);
    Side.Rotation = 1;
    TestTrue(TEXT("同位置反向放置仍完全重合"),
        Validation::CheckBatch({Base},{Side},{},Problem) == EPlacement::Occupied && Problem == Side.Id);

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
        Snap.Equals(FVector(10.,0.,90.)));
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
        FMath::IsNearlyEqual(MeshVolume(Angled),Angled.VolumeCm3(),.0001));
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
    auto Beam = Piece(2,EGHShape::Rod2,FVector(10.,0.,110.));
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
    TestTrue(TEXT("正常承重"),Validation::CheckBatch({Anchor},{Long},{},Problem) == EPlacement::Ready && !Problem);
    auto Partial = Long;
    Partial.LocalCm.X = 10;
    TestTrue(TEXT("半个端面的接触面积足以承重"),
        Validation::CheckBatch({Anchor},{Partial},FLoadRules(1.),Problem) == EPlacement::Ready && !Problem);
    Module::SetCenter(Partial,FVector(19.5,0.,220.));
    TestTrue(TEXT("只剩十平方厘米时仍有接面，但承载力不足，试算不写入断边"),
        Anchor.Supports(Partial) &&
        Validation::CheckBatch({Anchor},{Partial},FLoadRules(1.),Problem) == EPlacement::Overload &&
        Problem > 0 && Partial.BrokenSupports.IsEmpty() && Anchor.Contacts);
    TestTrue(TEXT("新增方材过载拒绝并指出问题件"),Validation::CheckBatch({Anchor},{Long},FLoadRules(.02),Problem) ==
        EPlacement::Overload && Problem > 0);
    TArray<FPiece> Pending{Anchor,Long};
    TArray<TArray<int32>> Groups;
    Changed.Reset();
    TestTrue(TEXT("已存在的超载结构会断裂"),EvaluateStock(Pending,{0,1},FLoadRules(.02),Groups,Changed) &&
        !Changed.IsEmpty() && !Groups.IsEmpty() && Pending[1].BrokenSupports.Contains(1));
    TestTrue(TEXT("试算未修改快照"),Anchor.Contacts && Long.BrokenSupports.IsEmpty());
    auto Island = Anchor;
    Island.Contacts = 0;
    TestTrue(TEXT("无锚不得借超载提交"),Validation::CheckBatch({Island},{Long},FLoadRules(.02),Problem) ==
        EPlacement::NeedSupport);
    auto Invalid = Long;
    Invalid.Twist = FQuat(0.,0.,0.,0.);
    TestTrue(TEXT("旋转非法拒绝"),Validation::CheckBatch({Anchor},{Invalid},{},Problem) == EPlacement::Invalid);
    return true;
}
#endif
