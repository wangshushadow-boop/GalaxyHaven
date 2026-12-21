#include "Building/GHBuildGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildingLoad.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlueprintInternal.h"
#include "Building/GHSpiralSteps.h"
#include "Building/GHWallReplacement.h"
#include "Building/GHBuildSockets.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHConstructionInternal.h"
#include "Building/GHModulePlacement.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMultiStoreyTest, "GalaxyHaven.GameTools.MultiStorey",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHMultiStoreyTest::RunTest(const FString&)
{
    using namespace GH::Building;
    FPiece Root;
    Root.Id = Root.FloorId = 1;
    for (int32 Angle : {15,45,90})
    {
        Root.Floor = FTransform(FQuat(FVector::RightVector,1.57) * FQuat(FVector::UpVector,Angle*UE_PI/180.),
            FVector(22000000.,-670000.,6600.));
        for (int32 Z : {-160,0,160,320,1920,2560,81600})
        {
            const FIntVector Cm(-810, -392, Z);
            FIntVector Local = FIntVector::ZeroValue;
            TestTrue(TEXT("倾斜基准下半格和柱脚偏移精确往返"),
                Geometry::LocalCentimeters(Root.Floor, Root.Floor.TransformPosition(FVector(Cm)), Local) && Local == Cm);
            TestTrue(TEXT("非法标高不改输出"),
                !Geometry::LocalCentimeters(Root.Floor, Root.Floor.TransformPosition(FVector(0,0,double(MAX_int32)+1)), Local)
                && Local == Cm);
        }
        FPiece Anchor = Root;
        int32 X = 0, Y = 0;
        for (int32 I = 0; I < 100; ++I)
        {
            const FIntPoint Delta(-1, I%2 ? 1 : -1);
            X += Delta.X;
            Y += Delta.Y;
            FPiece Next;
            if (!TestTrue(TEXT("每块从共同基准直接计算，首块移走不影响扩建"),
                Geometry::SetGrid(Next,Anchor,Delta) && Next.GridCell == FIntPoint(X,Y) &&
                Next.Floor.GetLocation().Equals(Root.Floor.TransformPosition(FVector(400*X,400*Y,0.)),1e-6)))
                return false;
            Anchor = Next;
        }
        Anchor.GridCell.X = MAX_int32;
        FPiece Refused;
        TestTrue(TEXT("格号溢出不产生部分变更"), !Geometry::SetGrid(Refused,Anchor,FIntPoint(1,0)) &&
            Refused.GridCell == FIntPoint::ZeroValue);
    }
    Root.Floor = FTransform::Identity;
    {
        FPiece A = Root;
        A.Kind = EPart::Module;
        A.Spec.Shape = EGHShape::Bar4;
        FPiece B = A;
        B.Id = 2;
        B.HostId = A.Id;
        B.LocalCm = FIntVector(200,-20,0);
        FVector Seat;
        int32 Axis = 0;
        TestTrue(TEXT("侧接取实体重叠面的中心，方向为负 Y"),
            Module::Contact(A,B,Seat,Axis) && Axis == -2 && Seat.Equals(FVector(100,-10,0),.01) &&
            !Validation::Overlaps(A,B,0.));
        B.LocalCm.X = 400;
        TestTrue(TEXT("仅接触一条棱不提供安装面，拒绝不改输出"),
            !Module::Contact(A,B,Seat,Axis) && Axis == -2 && Seat.Equals(FVector(100,-10,0),.01));
        B.LocalCm = FIntVector::ZeroValue;
        A.Floor = FTransform(FRotator(0.,45.,0.),FVector::ZeroVector);
        const auto Offset = FVector(1.,-1.,-1.).GetSafeNormal();
        B.Floor = FTransform(FRotator(45.,0.,0.),Offset*40.);
        TestTrue(TEXT("斜交长杆六个面轴投影重叠，叉积轴分离，交换次序一致"),
            !Validation::Overlaps(A,B,0.) && !Validation::Overlaps(B,A,0.));
        B.Floor.SetLocation(Offset*10.);
        TestTrue(TEXT("斜交长杆相交"),Validation::Overlaps(A,B,0.) && Validation::Overlaps(B,A,0.));
    }
    {
        FPiece Panel = Root;
        Panel.Id = 2;
        Panel.Kind = EPart::Wall;
        FPiece Left = Root;
        Left.Kind = EPart::Module;
        Left.Id = 3;
        Left.HostId = Panel.Id;
        Left.Spec.Shape = EGHShape::Rod1;
        Left.Spec.Material = Block::Wood;
        Left.LocalCm = FIntVector(170,-100,130);
        FPiece Right = Left;
        Right.Id = 4;
        Right.LocalCm.Y = 100;
        FPiece Beam = Panel;
        Beam.Kind = EPart::Beam;
        Beam.Id = 5;
        int32 Rejected = 0;
        TestTrue(TEXT("墙侧两根杆互不占孔，不挤占墙顶梁座"),
            Validation::CheckBatch({Root,Panel},{Left,Right,Beam},{},{},Rejected) == EPlacement::Ready);
        auto Linked = Left;
        Linked.LinkId = Root.Id;
        TestTrue(TEXT("墙侧吊杆不能谎报第二处地基连接"),
            Validation::CheckBatch({Root,Panel},{Linked},{},{},Rejected) == EPlacement::NeedSupport &&
            Rejected == Linked.Id);
        Linked.LocalCm.Z = 50;
        TestTrue(TEXT("侧面接墙、底端接地基，两接点均有效"),
            Validation::CheckBatch({Root,Panel},{Linked},{},{},Rejected) == EPlacement::Ready);
        FPiece Next;
        TestTrue(TEXT("未迁移面附件前不能换墙割断宿主"),
            PlanWallReplacement({Root,Panel,Left,Right},2,false,Next) == EPlacement::NeedSupport);
    }
    {
        FPiece Surface = Root;
        Surface.Kind = EPart::Deck;
        Surface.Level = 6;
        Surface.Id = 2;
        FPiece Rod = Root;
        Rod.Kind = EPart::Module;
        Rod.Id = 3;
        Rod.Spec.Shape = EGHShape::Rod2;
        Rod.LocalCm = FIntVector(-130,-110,2440);
        FPiece Plate;
        Plate.Kind = EPart::StairDeck;
        const auto Snap = [&](int32 Preferred)
        {
            return Sockets::SnapRodDeck(MakeArrayView(&Surface,1),Rod,Rod.Pose().TransformPosition(FVector(0.,0.,100.)),Preferred,Plate);
        };
        TestTrue(TEXT("杆顶按实际厘米求第八层梯口板宿主"),Snap(AutoLevel) == EPlacement::Ready &&
            Plate.HostId == Surface.Id && Plate.Level == 7);
        TestTrue(TEXT("高杆不能跨层借用下方支座"),Snap(0) == EPlacement::NeedSupport);
        --Rod.LocalCm.Z;
        TestTrue(TEXT("杆端差一厘米不接板"),Snap(AutoLevel) == EPlacement::NeedSupport);
        Rod.LocalCm = FIntVector(0,0,2440);
        TestTrue(TEXT("杆端处于梯口不接板"),Snap(AutoLevel) == EPlacement::NeedSupport);
        Rod.LocalCm.X = -130;
        Rod.Drill.Remaining = .5f;
        Rod.Drill.Boxes.Add(FBox(FVector(-10,-10,-100),FVector(10,10,0)));
        TestTrue(TEXT("被削去上半部的杆不能提供完整端面"),Snap(AutoLevel) == EPlacement::NeedSupport);
    }
    TSet<Geometry::FSlotKey> Keys;
    Geometry::FSlotTable Forward, Reverse;
    const int32 Levels[] = {-257,-1,0,5,6,7,8,9,255,256,257};
    for (int32 Id : {1,2,MAX_int32})
    for (int32 L : Levels)
    {
        for (int32 S = 0; S < 4; ++S)
            Keys.Add(Geometry::SlotKey(Id,L,EPart::Wall,S,FIntPoint::ZeroValue));
        for (int32 X : {-175,0,175})
            Keys.Add(Geometry::SlotKey(Id,L,EPart::Decor,0,FIntPoint(X,-175)));
        const auto Roof = Geometry::SlotKey(Id,L,EPart::Roof,0,FIntPoint::ZeroValue);
        Keys.Add(Roof);
        TestTrue(TEXT("同层楼板和屋面互斥"),
            Geometry::SlotKey(Id,L,EPart::Deck,0,FIntPoint::ZeroValue) == Roof &&
            Geometry::SlotKey(Id,L,EPart::StairDeck,0,FIntPoint::ZeroValue) == Roof);
    }
    TestEqual(TEXT("层号不占根 ID，负偏移不占槽类"),Keys.Num(),3*int32(UE_ARRAY_COUNT(Levels))*8);
    const auto Distinct = Keys.Array();
    for (int32 I = 0; I < Distinct.Num(); ++I)
    {
        Forward.Add(Distinct[I]);
        Reverse.Add(Distinct[Distinct.Num()-I-1]);
        Reverse.Add(Distinct[I]);
    }
    Forward.Seal();
    Reverse.Seal();
    for (const auto& Key : Distinct)
        if (!TestTrue(TEXT("紧凑编号去重、顺序无关、完整反查"),
            Forward.Id(Key) == Reverse.Id(Key) && Forward.KeyFor(Forward.Id(Key)) == Key)) return false;

    TArray<FPiece> Parts{Root};
    const auto Try = [&](EPart Kind, int32 L, int32 Host, int32 Slot, FPiece& P, FText* Detail = nullptr)
    {
        P = {};
        P.Kind = Kind;
        P.Level = L;
        P.HostId = Host;
        P.FloorId = 1;
        return PlanStructure(Parts,FVector::ZeroVector,0,P,Slot,{},Detail);
    };
    const auto Add = [&](EPart Kind, int32 L, int32 Host, int32 Slot = INDEX_NONE)
    {
        FPiece P;
        if (Try(Kind,L,Host,Slot,P) != EPlacement::Ready) return false;
        Parts.Add(P);
        return true;
    };

    if (!TestTrue(TEXT("对角两柱与整板"),Add(EPart::Post,0,0,0) && Add(EPart::Post,0,0,2) &&
        Add(EPart::Deck,0,0))) return false;
    FPiece Trial;
    FText Detail;
    // 560 × 190 / (800 + 560) 再除以 √2，投影到对角线的距离约 55.32 cm。
    TestTrue(TEXT("偏载有可复核诊断且结构不变"),
        Try(EPart::Wall,1,4,0,Trial,&Detail) == EPlacement::Overload &&
        Detail.ToString().Contains(TEXT("55.32")) && Parts.Num() == 4);
    FPiece Opposite = Trial;
    Opposite.Slot = 2;
    Opposite.Id++;
    auto Balanced = Parts;
    Balanced.Add(Trial);
    Balanced.Add(Opposite);
    Load::FReport Report;
    TestTrue(TEXT("对墙一次验算合力居中，每柱约 11.56 kN"),
        Load::Check(Balanced,Root.Floor,nullptr,{},&Report).IsEmpty() &&
        FMath::IsNearlyEqual(Report.Ratio,1180.*.0098/16.,1.e-6));
    auto Edge = Parts;
    Edge[2].Slot = 3;
    TestTrue(TEXT("两根同侧角柱的支撑线距板心恰好 180 cm，容差取等号时通过"),
        Failures(Edge,Root.Floor,nullptr,{1.,180.}).IsEmpty() &&
        Failures(Edge,Root.Floor,nullptr,{1.,179.99}).Contains(3));
    TestTrue(TEXT("偏载侧增加第三柱后通过"),Add(EPart::Post,0,0,3) &&
        Try(EPart::Wall,1,4,0,Trial) == EPlacement::Ready &&
        FMath::IsNearlyEqual(Trial.LoadRatio, (220.+1360./3.)*.0098/16.,1.e-6));

    // 默认材料和承重倍率的三层住宅角格。底层第五根柱位于无墙侧。
    Parts = {Root};
    int32 Host = 0;
    for (int32 L = 0; L < 3; ++L)
    {
        for (int32 S = 0; S < 4; ++S)
            if (!TestTrue(TEXT("每层四角可立柱"),Add(EPart::Post,L,Host,S))) return false;
        if (!L && !TestTrue(TEXT("外墙角格增设边柱"),Add(EPart::Post,L,Host,6))) return false;
        if (!TestTrue(TEXT("三层同槽外墙和屋面"), Add(EPart::Wall,L,Host,0) && Add(EPart::Wall,L,Host,1) &&
            Add(L < 2 ? EPart::Deck : EPart::Roof,L,Host))) return false;
        Host = Parts.Last().Id;
    }
    TestTrue(TEXT("首层最大柱载约 15.48 kN"),FMath::IsNearlyEqual(Parts.Last().LoadRatio,1580.*.0098/16.,1.e-6));
    TestTrue(TEXT("失去边柱后不再承载相同重量"), !DetachedGroups(Parts,1,{}, {},6).IsEmpty());
    TestTrue(TEXT("三层墙拒绝错宿主"), Try(EPart::Wall,2,9,2,Trial,&Detail) == EPlacement::NeedSupport &&
        Detail.ToString().Contains(TEXT("承载面")));

    Parts = {Root};
    Host = 0;
    TestTrue(TEXT("负标高缺支撑与整数越界分别诊断"),
        Try(EPart::Wall,-1,0,0,Trial) == EPlacement::NeedSupport &&
        Try(EPart::Wall,MAX_int32,0,0,Trial) == EPlacement::Invalid &&
        Try(EPart::Wall,MIN_int32,0,0,Trial) == EPlacement::Invalid);
    // 30 根柱、7 块整板。最底层每柱 1525 kg，第二层每柱约 1606.67 kg。
    constexpr int32 Counts[] = {8,6,5,4,3,2,2};
    for (int32 L = 0; L < 7; ++L)
    {
        const int32 Count = Counts[L];
        for (int32 S = 0; S < Count; ++S)
            if (!TestTrue(TEXT("层层加固，实际安装板存在"),Add(EPart::Post,L,Host,Count == 2 ? S*2 : S)))
                return false;
        if (!TestTrue(TEXT("默认承重实际搭到第八层安装面"),Add(EPart::Deck,L,Host))) return false;
        const auto& Top = Parts.Last();
        TestTrue(TEXT("层高精确闭合"), FMath::IsNearlyEqual(Top.Pose().GetLocation().Z + Top.Extent().Z,320.*(L+1)));
        Host = Top.Id;
    }
    TestTrue(TEXT("全部接头稳定"),DetachedGroups(Parts,1).IsEmpty());
    TestTrue(TEXT("满载后加一根上柱由实际过载拒绝，已建构件不变"),
        Try(EPart::Post,7,Host,0,Trial) == EPlacement::Overload &&
        Trial.LoadRatio > 1. && Parts.Num() == 38 && DetachedGroups(Parts,1).IsEmpty());

    // 性能对照使用固定模型、独立预热和同一支撑域。超高样例预期由荷载拒绝。
    const auto Measure = [&](const TCHAR* Name, const TArray<FPiece>& Model, bool bStable)
    {
        TArray<double> Times;
        Times.Reserve(501);
        for (int32 I = -32; I < 501; ++I)
        {
            const double Before = FPlatformTime::Seconds();
            const bool bResult = DetachedGroups(Model,1).IsEmpty();
            const double Time = (FPlatformTime::Seconds() - Before) * 1.e6;
            if (bResult != bStable) return false;
            if (I >= 0) Times.Add(Time);
        }
        Times.Sort();
        UE_LOG(LogTemp, Display, TEXT("GHLoadProfile %s parts=%d warmup=32 samples=501 p50_us=%.3f p95_us=%.3f stable=%d"),
            Name,Model.Num(),Times[250],Times[475],int32(bStable));
        return true;
    };
    TestTrue(TEXT("七层稳定性重复试算"), Measure(TEXT("Tower7"),Parts,true));
    auto Tall = Parts;
    for (int32 L = 7; L < 20; ++L)
    {
        const int32 Support = Tall.Last().Id;
        for (int32 Slot : {0,2,-1})
        {
            auto& P = Tall.AddDefaulted_GetRef();
            P.Id = Tall.Num();
            P.FloorId = 1;
            P.Level = L;
            P.HostId = Support;
            P.Kind = Slot == INDEX_NONE ? EPart::Deck : EPart::Post;
            P.Slot = Slot == INDEX_NONE ? 0 : Slot;
        }
    }
    TestTrue(TEXT("二十层地址可表达，复核时拒绝实际过载"), Measure(TEXT("Tower20"),Tall,false));

    Parts[9].bRemoved = true;
    TestTrue(TEXT("缺少中间板不会跳层借力"),!DetachedGroups(Parts,1).IsEmpty());

    // 两根交界处各有一支边柱。普通板未选跨缝端点，不会因为贴得近而借用另一侧承载力。
    using FGroups = TArray<TArray<int32>>;
    Root.Floor = FTransform(FQuat(FVector::RightVector,1.57) * FQuat(FVector::UpVector,UE_PI/12),
        FVector(3200000.,-4400000.,6000.));
    Parts = {Root};
    FPiece East;
    if (!TestTrue(TEXT("相邻地基仍独立编号"), Geometry::SetGrid(East,Root,FIntPoint(1,0)) &&
        PlanStructure(Parts,FVector::ZeroVector,0,East) == EPlacement::Ready)) return false;
    Parts.Add(East);
    for (int32 Side = 0; Side < 2; ++Side)
    {
        FPiece Post;
        Post.FloorId = Parts[Side].Id;
        Post.Floor = Parts[Side].Floor;
        Post.Kind = EPart::Post;
        if (!TestTrue(TEXT("两根真实边柱"), PlanStructure(Parts,FVector::ZeroVector,0,Post,4+2*Side)
            == EPlacement::Ready)) return false;
        Parts.Add(Post);
    }
    FPiece Bridge;
    Bridge.Kind = EPart::Deck;
    Bridge.FloorId = Root.Id;
    Bridge.Floor = Root.Floor;
    const auto Seat = [&](int32 X) { return Root.Floor.TransformPosition(FVector(X,0.,300.)); };
    TestTrue(TEXT("内半柱头不产生跨根连接，独柱承载失败"),
        !Sockets::SnapBridge(Parts,Parts[2],Seat(170),Bridge) && !Bridge.LinkId &&
        PlanStructure(Parts,FVector::ZeroVector,0,Bridge) == EPlacement::Overload);
    if (!TestTrue(TEXT("瞄准外半柱头可跨缝，两柱各承 620 kg"),
        Sockets::SnapBridge(Parts,Parts[2],Seat(190),Bridge) && Bridge.LinkId == 4 &&
        PlanStructure(Parts,FVector::ZeroVector,0,Bridge) == EPlacement::Ready &&
        FMath::IsNearlyEqual(Bridge.LoadRatio,620.*.0098/16.,1.e-6) &&
        Bridge.Pose().GetLocation().Equals(Root.Floor.TransformPosition(FVector(200,0,310)), .001)))
        return false;
    Parts.Add(Bridge);
    TestTrue(TEXT("跨根结构静载与联通域不依赖从哪一侧起算"),
        DetachedGroups(Parts,1).IsEmpty() && DetachedGroups(Parts,2).IsEmpty() &&
        Failures(Parts,East.Floor).IsEmpty() && Measure(TEXT("Bridge"),Parts,true));
    auto Struck = Parts;
    for (uint8 Foot = 0; Foot < 2; ++Foot)
    {
        if (!TestTrue(TEXT("远端柱先伤一半，桥不脱落"),
            StrikePostJoint(Struck[3],Struck[1],Foot) == EPlacement::Ready &&
            Struck[3].JointDamage(Foot) == JointHealth/2 && DetachedGroups(Struck,1).IsEmpty())) return false;
        if (!TestTrue(TEXT("柱脚断开后拒绝重复敲击"),
            StrikePostJoint(Struck[3],Struck[1],Foot) == EPlacement::Ready &&
            StrikePostJoint(Struck[3],Struck[1],Foot) == EPlacement::BrokenJoint)) return false;
        const FGroups Expected = Foot == 0 ? FGroups{} : FGroups{{4,5}};
        TestTrue(TEXT("一脚可保留，两脚断开时远柱和桥只形成一组"),
            DetachedGroups(Struck,1) == Expected && DetachedGroups(Struck,2) == Expected);
    }
    Parts[4].BrokenSupports.Add(4);
    TestTrue(TEXT("远端断开后双方都查出跨缝板独自脱落"),
        DetachedGroups(Parts,1) == FGroups{{5}} && DetachedGroups(Parts,2) == FGroups{{5}});
    Parts[4].BrokenSupports.Reset();
    Parts[3].Id = 6;
    TestTrue(TEXT("替换柱不能接管已移除构件的挂点"), DetachedGroups(Parts,1) == FGroups{{5}});
    Parts[3].Id = 4;
    Parts[1].Floor.AddToTranslation(FVector(0.,0.,8.));
    Parts[3].Floor = Parts[1].Floor;
    TestTrue(TEXT("即使编号相同，错位端点也不传力"), DetachedGroups(Parts,1) == FGroups{{5}});
    Parts[1] = East;
    Parts[3].Floor = East.Floor;
    Parts[0].Contacts = Parts[1].Contacts = 0;
    TestTrue(TEXT("同时挖空两端只移交一个跨根组"), DetachedGroups(Parts,1) == FGroups{{1,2,3,4,5}});

    // 与双端 OpenHeight 独立构造同规格梯塔。逐层检查拟建杆件和梯间的真实接触、占位及支撑。
    Parts = {Root};
    int32 Landing = 0;
    constexpr int32 Extra[] = {6,4,2,1,0,0,0};
    for (int32 L = 0; L < 7; ++L)
    {
        for (int32 I = 0; I < Extra[L]; ++I)
        for (int32 H : {0,100})
        {
            FConstructionPlan Plan;
            auto& Rod = Plan.Added.AddDefaulted_GetRef();
            Rod.Id = Parts.Num() + 1;
            Rod.Spec.Shape = H ? EGHShape::Rod2 : EGHShape::Rod1;
            Rod.Spec.Material = Block::Stone;
            const FVector Center(-70 + (I/2)*60,I%2 ? 150 : -150,320*L+H);
            const auto& Base = H ? Parts.Last() : Parts[Landing];
            if (!TestTrue(TEXT("补强杆需独立贴合且能自立"),
                Module::Fit(Base, Root.Floor.TransformPosition(Center), Root.Floor.GetUnitAxis(EAxis::Z), 0, Rod)
                    == EPlacement::Ready && Construction::CheckStructure(Parts, Plan, {}, {}) == EPlacement::Ready))
                return false;
            Parts.Add(Rod);
        }
        FConstructionPlan Plan;
        const Construction::FSelection S{EGHBuildRecipe::Stairwell,EPart::StairDeck,L,0,FIntPoint::ZeroValue};
        if (!TestTrue(*FString::Printf(TEXT("第 %d 段梯间有实际承载和通行净空"), L+1),
            Construction::Expand(Parts,Parts[0],S,Plan) == EPlacement::Ready && Plan.Added.Num() == 6 &&
            Construction::CheckStructure(Parts, Plan, {}, {}) == EPlacement::Ready)) return false;
        Landing = Parts.Num() + 4;
        Parts.Append(Plan.Added);
    }
    TestTrue(TEXT("七段楼梯直接通达八楼"),Parts.Num() == 69 && DetachedGroups(Parts,1).IsEmpty() &&
        Root.Floor.InverseTransformPosition(Parts[Landing].Pose().GetLocation()).Equals(FVector(0,0,2230),.01));
    auto Damaged = Parts;
    Damaged[1].bRemoved = true;
    TestTrue(TEXT("抽掉底部补强杆会失稳，试算不改变原结构"),
        !DetachedGroups(Damaged,1).IsEmpty() && DetachedGroups(Parts,1).IsEmpty());
    // 三跑回转梯在四个朝向和镜像下都应有支撑，踏面高差取自独立的尺寸表。
    const auto Spiral = SpiralSteps();
    if (!TestTrue(TEXT("普通件组成可编码的无根回转梯"),Spiral.Parts.Num() == 36 &&
        ValidateBlueprint(Spiral) == EPlacement::Ready)) return false;
    for (bool bMirror : {false,true})
    for (int32 Quarter = 0; Quarter < 4; ++Quarter)
    {
        FConstructionPlan Plan;
        int32 Rejected = 0;
        if (!TestTrue(TEXT("转向及镜像后梯间接头完整，落脚净空有效"),
            Blueprint::Expand({Root},Spiral,Root,Quarter,bMirror,nullptr,Plan) == EPlacement::Ready &&
            Validation::CheckBatch({Root},Plan.Added,{},{},Rejected) == EPlacement::Ready))
            return false;
        constexpr int32 Heights[] = {20,40,60,80,100,120,140,160,180,200,220,220,240,260,280,300,320,320};
        int32 Surface = 0;
        for (const auto& Part : Plan.Added)
        {
            if (Part.Spec.Shape != EGHShape::Landing && Part.Spec.Shape != EGHShape::Step) continue;
            if (!TestTrue(TEXT("转角平台无高坎，终点正好接在二楼标高"), Surface < int32(UE_ARRAY_COUNT(Heights)) &&
                Part.LocalCm.Z+10 == Heights[Surface])) return false;
            ++Surface;
        }
        TestEqual(TEXT("15 个踏步和 3 处转角"),Surface,18);
        auto Overhead = Plan.Added[0];
        Overhead.Spec.Shape = EGHShape::Tile1;
        Overhead.LocalCm.Z += 180;
        TestTrue(TEXT("后装的板不能堵塞头顶，反向施工同样拒绝"),
            !Geometry::StairClearance(Plan.Added[0], Overhead) && !Geometry::StairClearance(Overhead, Plan.Added[0]));
        auto Broken = Plan.Added;
        Broken[1].LocalCm.Z -= 2;
        TestTrue(TEXT("支座离开 2 cm 时整梯拒绝"),Validation::CheckBatch({Root},Broken,{},{},Rejected) != EPlacement::Ready);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStairClearanceTest, "GalaxyHaven.GameTools.StairClearance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHStairClearanceTest::RunTest(const FString&)
{
    using namespace GH::Building;
    for (int32 Face = 0; Face < 4; ++Face)
    for (bool bLeft : {false,true})
    {
        FPiece Opening;
        Opening.Id = 6;
        Opening.FloorId = 1;
        Opening.Kind = EPart::StairDeck;
        Opening.Rotation = uint8(Face * 6);
        FPiece Stair = Opening;
        Stair.HostId = Opening.Id;
        Stair.Id = 7;
        Stair.Kind = EPart::Stairs;
        Stair.bLeftStairs = bLeft;
        FPiece Next = Stair;
        Next.Level = 1;
        Next.HostId = 12;
        Next.Id = 13;
        TestTrue(TEXT("楼梯由本层开口板承载"),Opening.Supports(Stair) && !Opening.Supports(Next) &&
            Geometry::StairClearance(Stair,Next));
        Next.bLeftStairs = !bLeft;
        TestFalse(TEXT("回转方向不一致不能同格叠放"),Geometry::StairClearance(Next,Stair));
        FPiece Obstacle;
        Obstacle.Id = 15;
        Obstacle.FloorId = 1;
        Obstacle.Kind = EPart::Decor;
        Obstacle.Level = 1;
        Obstacle.HostId = Opening.Id;
        const FVector Where = Geometry::Turn(FVector(-140,bLeft ? -54 : 54,0),Face);
        Obstacle.Offset = FIntPoint(int32(Where.X),int32(Where.Y));
        FText Hint;
        TestTrue(TEXT("出口被摆件占用，先放和后放均拒绝"),
            !Geometry::StairClearance(Obstacle,Stair,&Hint) && Hint.ToString().Contains(TEXT("出口")) &&
            !Geometry::StairClearance(Stair,Obstacle));
        Obstacle.Level = 0;
        Obstacle.HostId = 0;
        const FVector Entrance = Geometry::Turn(FVector(-140,bLeft ? 54 : -54,0),Face);
        Obstacle.Offset = FIntPoint(int32(Entrance.X),int32(Entrance.Y));
        TestTrue(TEXT("首层入口被挡明确提示"), !Geometry::StairClearance(Obstacle,Stair,&Hint) &&
            Hint.ToString().Contains(TEXT("入口")));
        Obstacle.Level = 1;
        Obstacle.HostId = Opening.Id;
        const FVector Landing = Geometry::Turn(FVector(112,0,0),Face);
        Obstacle.Offset = FIntPoint(int32(Landing.X),int32(Landing.Y));
        TestTrue(TEXT("转向平台上方净空不足明确提示"), !Geometry::StairClearance(Obstacle,Stair,&Hint) &&
            Hint.ToString().Contains(TEXT("转向平台")));
        Obstacle.Kind = EPart::Post;
        Obstacle.Offset = FIntPoint::ZeroValue;
        Obstacle.Slot = 4 + (Face+2)%4;
        TestFalse(TEXT("出口不得补边中柱"),Geometry::StairClearance(Stair,Obstacle));
        Obstacle.Kind = EPart::Wall;
        for (int32 I = 0; I < 4; ++I)
        {
            Obstacle.Slot = I;
            TestTrue(TEXT("出口周围可以封墙"),Geometry::StairClearance(Stair,Obstacle));
        }
    }

    // 将同格两段梯、三层外墙和两层开口的真实碰撞放进独立测试世界。
    UWorld* World = UWorld::CreateWorld(EWorldType::Game,false);
    if (!TestNotNull(TEXT("梯间测试世界"),World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* House = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("梯间碰撞体"),House)) return false;
    const auto Install = [&](EPart Kind,int32 Level,int32 Slot)
    {
        FPiece P;
        P.Kind = Kind;
        P.Level = Level;
        P.Slot = Slot;
        const auto Pose = P.Pose();
        for (const auto& Part : P.CollisionBoxes())
        {
            auto* Box = NewObject<UBoxComponent>(House);
            Box->SetWorldLocationAndRotation(Pose.TransformPosition(Part.Center),Pose.GetRotation());
            Box->InitBoxExtent(Part.Extent);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->SetGenerateOverlapEvents(false);
            Box->RegisterComponent();
        }
    };
    Install(EPart::Foundation,0,0);
    for (int32 L = 0; L < 3; ++L)
    {
        for (int32 Slot = 0; Slot < 4; ++Slot) Install(EPart::Wall,L,Slot);
        Install(L < 2 ? EPart::StairDeck : EPart::Roof,L,0);
        if (L < 2) Install(EPart::Stairs,L,0);
    }

    // 逐级射线确认落脚面，再以角色尺寸沿两跑、平台与出口双向扫掠。
    // 提高 40 cm 让胶囊前缘越过下两级踏面，保守检查头顶和两侧的余量。
    TArray<FVector> Route;
    for (int32 L = 0; L < 2; ++L)
    {
        const double Z = 320. * L;
        Route.Add(FVector(-138,-54,Z));
        for (int32 I = 0; I < 8; ++I) Route.Add(FVector(-86+20*I,-54,Z+(I+1)*20));
        Route.Add(FVector(112,-54,Z+160));
        Route.Add(FVector(112,54,Z+160));
        for (int32 I = 7; I >= 0; --I) Route.Add(FVector(-86+20*I,54,Z+320-I*20));
        Route.Add(FVector(-138,54,Z+320));
    }
    for (int32 I = 0; I < Route.Num(); ++I)
    {
        const FVector Foot = Route[I];
        FHitResult Hit;
        TestTrue(TEXT("每级落脚面标高与手算一致"), World->LineTraceSingleByChannel(Hit,
            Foot + FVector::UpVector*5.,Foot - FVector::UpVector*5.,ECC_Visibility) &&
            FMath::IsNearlyEqual(Hit.ImpactPoint.Z,Foot.Z,.05));
        if (!I) continue;
        const FVector A = Route[I-1] + FVector::UpVector*130.;
        const FVector B = Foot + FVector::UpVector*130.;
        const auto Capsule = FCollisionShape::MakeCapsule(35,90);
        TestFalse(TEXT("上行无头顶或侧向阻挡"),World->SweepTestByChannel(A,B,FQuat::Identity,ECC_Visibility,Capsule));
        TestFalse(TEXT("下行无头顶或侧向阻挡"),World->SweepTestByChannel(B,A,FQuat::Identity,ECC_Visibility,Capsule));
    }
    return true;
}
#endif
