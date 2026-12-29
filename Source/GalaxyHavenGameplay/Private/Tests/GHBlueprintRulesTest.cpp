#include "Building/GHBlueprintTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBlueprintLayout.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHDragPlane.h"
#include "Building/GHModuleGround.h"
#include "Building/GHModulePlacement.h"
#include "Building/GHPartShape.h"
#include "Building/GHRigidPlacement.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRulesTest, "GalaxyHaven.GameTools.BlueprintRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRulesTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Blueprint;
    constexpr auto Ready = EPlacement::Ready;
    // 五根两米方材横拼，在倾斜地脚上偏航后，拖建仍应沿板边连续铺设。
    for (uint8 Material = 1; Material <= GH::Stock::MaterialCount; ++Material)
    {
        FBlueprintDesign Panel;
        for (int32 I = 0; I < 5; ++I)
        {
            auto& Beam = Panel.Parts.AddDefaulted_GetRef();
            Beam.Id = I+1;
            Beam.Kind = EPart::Module;
            Beam.Spec.Shape = EGHShape::Rod2;
            Beam.Spec.Material = Material;
            Beam.Rotation = 2;
            Beam.LocalCm = FIntVector(100,I*20,10);
        }
        const FLayout Layout(MoveTemp(Panel));
        const FTransform Floor(FQuat(FVector::RightVector,.43),FVector(250,-30,800));
        FGHBuildRequest R;
        R.Pattern = EGHBuildPattern::Line;
        R.Twist = FQuat(FVector::UpVector,FMath::DegreesToRadians(10.));
        R.Hit = Floor.GetLocation();
        R.Eye = Floor.TransformPosition(FVector(0,0,500));
        R.Aim = (R.Hit-R.Eye).GetSafeNormal();
        const GH::Interaction::FSiteArea Area{R.Hit,2000.};
        const auto AimAt = [&](FVector End)
        {
            R.Drag = FGHDragRay(R.Eye,(Floor.TransformPosition(R.Twist.RotateVector(End))-R.Eye).GetSafeNormal());
        };
        AimAt(FVector(0,200,0));
        Construction::FDragPlane Line;
        if (!TestTrue(TEXT("三块平板按实际板宽排列，件数预算恰好用尽"),
            Line.Plan(R,Floor,Layout.DragSize,2,Area,{15,Layout.BoxCount}) == Ready && Line.Num() == 3 &&
            R.Twist.UnrotateVector(Line.Offset(2)).Equals(FVector(0,200,0),1.e-6))) return false;
        auto Left = Layout.Design.Parts.Last();
        auto Right = Layout.Design.Parts[0];
        Right.Id = 6;
        if (!Orient(Left,Left.Pose(),R.Twist,false) || !Orient(Right,Right.Pose(),R.Twist,false)) return false;
        Left.Floor = Right.Floor = Floor;
        Right.Floor.SetLocation(Floor.TransformPosition(Line.Offset(1)));
        TestTrue(TEXT("相邻板的边材形成真实接面"),Module::ContactFace(Left,Right));
        R.Pattern = EGHBuildPattern::Volume;
        R.Layers = 2;
        AimAt(FVector(-200,100,0));
        Construction::FDragPlane Volume;
        TestTrue(TEXT("反向铺设和叠层按板长、板宽和厚度计步"),
            Volume.Plan(R,Floor,Layout.DragSize,2,Area,{40,Layout.BoxCount}) == Ready && Volume.Num() == 8 &&
            R.Twist.UnrotateVector(Volume.Offset(7)).Equals(FVector(-200,100,20),1.e-6));
        Construction::FDragPlane Limited;
        TestTrue(TEXT("整组超出一件预算即拒绝"),
            Limited.Plan(R,Floor,Layout.DragSize,2,Area,{39,Layout.BoxCount}) == EPlacement::Limit && !Limited.Num());

        // 从五根立柱的中柱起拖，分别检查轻吸附和错开格心时整块拼板的承重。
        TArray<FPiece> Wall;
        for (int32 I=0; I<5; ++I)
        {
            auto& Post = Wall.AddDefaulted_GetRef();
            Post.Id = Post.FloorId = I+1;
            Post.Kind = EPart::Module;
            Post.Spec = Layout.Design.Parts[I].Spec;
            Post.Floor = Floor;
            Post.LocalCm = FIntVector(0,I*20,100);
            Post.Contacts = 1;
        }
        Wall[2].Body = NewObject<UGHBuildingBox>();
        Wall[2].Body->PieceIndex = 2;
        const FHitResult Hit(nullptr,Wall[2].Body.Get(),Floor.TransformPosition(FVector(0,40,200)),
            Floor.GetUnitAxis(EAxis::Z));
        const auto AutoCenter = [&](double X, bool bDrag, FVector Expected)
        {
            auto Probe = Hit;
            Probe.ImpactPoint = Floor.TransformPosition(FVector(X,40,200));
            FGHBuildRequest Input;
            Input.Pattern = EGHBuildPattern::Plane;
            if (bDrag) Input.Drag = FGHDragRay(R.Eye,R.Aim);
            Module::FPlacementSeats Seats(Input);
            FPiece Support;
            TArray<FPiece> Fitted;
            return FitAssembly(Wall,Probe,FPlacement(Layout.Design),Input,Support,Fitted,Seats,nullptr,nullptr) == Ready &&
                !Seats.Items.IsEmpty() && (Seats.Items[0].Offset+FVector(100,40,10)).Equals(Expected,1.e-5);
        };
        for (double X : {-8.,0.,8.})
        {
            const FVector Expected(FMath::Sign(X)*90.,40.,210.);
            TestTrue(TEXT("窄柱上整板左伸、居中、右伸，拖建首件一致"),
                AutoCenter(X,false,Expected) && AutoCenter(X,true,Expected));
        }
        const auto Mount = [&](FVector Grip, FVector Expected)
        {
            FGHBuildRequest Manual;
            Manual.Grip.bManual = true;
            Manual.Grip.Local = Grip;
            Module::FPlacementSeats Seats(Manual);
            FPlacement Placement(Layout.Design);
            TArray<FPiece> Fitted;
            FPiece Support;
            if (FitAssembly(Wall,Hit,Placement,Manual,Support,Fitted,Seats,nullptr,nullptr) != Ready ||
                Seats.Items.Num() != 1 || !Seats.Items[0].Match.Local.Equals(Expected,1.e-6)) return false;
            Placement.Fitted = Fitted;
            Placement.Shift = Seats.Items[0].Offset;
            FConstructionPlan Mounted;
            int32 Problem = 0;
            return Expand(Wall,Placement,Support,Mounted) == Ready && Mounted.Added.Num() == 5 &&
                Validation::CheckBatch(Wall,Mounted.Added,FLoadRules(),Problem) == Ready;
        };
        TestTrue(TEXT("各材料拼板靠近格心时轻吸附并承重"),Mount(FVector(.13,.05,-1.),FVector(.1,0,-1.)));
        const FVector Offset(0.,.14,-1.);
        TestTrue(TEXT("各材料拼板错格搭接时保持手调位置并承重"),Mount(Offset,Offset));
        auto Neighbor = Layout.Design.Parts[0];
        Neighbor.Id = 6;
        Neighbor.FloorId = Neighbor.Id;
        Neighbor.Contacts = 1;
        Neighbor.Floor = Floor;
        Neighbor.LocalCm = FIntVector(3,104,210);
        Wall.Add(Neighbor);
        TestTrue(TEXT("整板补齐四厘米侧缝并对齐邻件端头，拖建复用同一位置"),
            AutoCenter(0.,false,FVector(3,44,210)) && AutoCenter(0.,true,FVector(3,44,210)));
        const FVector ManualCenter(0.,0.,-1.);
        TestTrue(TEXT("手动微调不被邻件拉走"),Mount(ManualCenter,ManualCenter));
    }

    FPiece A;
    A.Id = 9;
    A.FloorId = 7;
    A.Kind = EPart::Module;
    A.Spec.Shape = EGHShape::Rod4;
    A.Spec.Material = 1;
    A.Spec.StartCm = .125;
    A.Spec.EndCm = A.Spec.StartCm + FMath::Sqrt(80000.);
    A.Floor = FTransform(FQuat(FVector::UpVector,.38),FVector(3421.,-1820.,985.));
    A.SubCm = FVector(.25,-.1,.14);
    A.LocalCm = FIntVector(31,42,164);
    A.HostId = 7;
    A.LinkId = 12;
    A.Twist = FQuat(FVector::RightVector,UE_DOUBLE_PI/6.);
    A.ModuleDamage = 2;
    auto B = A;
    B.Id = 12;
    B.HostId = 9;
    B.LinkId = 0;
    B.ModuleDamage = 0;
    B.Spec.Shape = EGHShape::Cube;
    B.Spec.StartCm = B.Spec.EndCm = 0.;
    B.Floor.AddToTranslation(FVector(0,320.,0));

    FBlueprintDesign Design, Restored;
    const TArray<FPiece> Scene{B,A};
    TArray<int32> Indices;
    if (!TestTrue(TEXT("采集悬挂件只保留内部闭环，按基准件顺序定位原件和损伤"),
        CaptureBlueprint(Scene,{12,9},9,Design,&Indices) == Ready &&
        Indices == TArray<int32>{1,0} && Scene[Indices[0]].ModuleDamage == 2 &&
        Design.Parts[0].ModuleDamage == 0 && !Design.Parts[0].FloorId &&
        Design.Parts[0].HostId == 2 && Design.Parts[1].HostId == 1 &&
        (Design.Parts[1].Pose()*A.Floor).Equals(B.Pose(),1.e-6))) return false;
    TArray<uint8> Encoded, Rebuilt;
    FBlueprintDesign Cached;
    Design.Parts[0].Contacts = 3;
    Design.Parts[0].GuideAxis = 1;
    if (!TestTrue(TEXT("非整长、平端和任意旋转无损保存"),
        EncodeBlueprint(Design,Encoded,&Cached) && DecodeBlueprint(Encoded,Restored) &&
        Restored.Parts[0].Spec == A.Spec && Restored.Parts[0].Twist.Equals(A.Twist) &&
        Restored.Parts[0].SubCm == A.SubCm && EncodeBlueprint(Restored,Rebuilt) && Rebuilt == Encoded))
        return false;
    TestTrue(TEXT("登记缓存与上传内容一致，不带现场接触和辅助轴"),
        Cached.Parts.Num() == 2 && !Cached.Parts[0].Contacts && Cached.Parts[0].GuideAxis == INDEX_NONE &&
        Design.Parts[0].Contacts == 3 && EncodeBlueprint(Cached,Rebuilt) && Rebuilt == Encoded);
    TestTrue(TEXT("缺件、重复编号不污染上次有效选择"),
        CaptureBlueprint({A},{9,12},9,Design,&Indices) == EPlacement::Stale &&
        CaptureBlueprint(Scene,{9,9},9,Design,&Indices) == EPlacement::Invalid &&
        Design.Parts.Num() == 2 && Indices == TArray<int32>{1,0});
    for (int32 I = 0; I < 4; ++I)
    {
        auto P = Design.Parts[0];
        const auto Pose = P.Pose();
        const auto Rotation = Module::PlacementRotation(I,FQuat::Identity);
        Orient(P,P.Pose(),Rotation,true);
        TestTrue(TEXT("镜像保持平端规格与长度"),P.Spec == A.Spec);
        Orient(P,P.Pose(),Rotation,true);
        TestTrue(TEXT("两次相同镜像还原"),P.Pose().Equals(Pose,1.e-6) && P.Spec == A.Spec);
    }
    auto Invalid = Design;
    Invalid.Parts[0].Spec.EndCm = Invalid.Parts[0].Spec.StartCm;
    TestTrue(TEXT("零长度方材拒绝且不覆盖已编码蓝图"),!EncodeBlueprint(Invalid,Rebuilt) && Rebuilt == Encoded);
    Invalid = Design;
    Invalid.Parts[0].Floor.SetScale3D(FVector(2,1,1));
    TestTrue(TEXT("设计不允许放大毛坯"),!EncodeBlueprint(Invalid,Rebuilt) && Rebuilt == Encoded);
    Invalid = Design;
    Invalid.Parts[0].Spec.Material = 255;
    TestFalse(TEXT("非法材质拒绝"),EncodeBlueprint(Invalid,Rebuilt));
    Invalid = Design;
    Invalid.Parts[0].Spec.EndCm = 450.;
    TestFalse(TEXT("超长毛坯拒绝"),EncodeBlueprint(Invalid,Rebuilt));
    Invalid = Design;
    Invalid.Parts[0].ModuleDamage = 1;
    TestFalse(TEXT("模板不携带损伤状态"),EncodeBlueprint(Invalid,Rebuilt));

    FBlueprintDesign Pair;
    for (int32 I = 0; I < 2; ++I)
    {
        auto& P = Pair.Parts.AddDefaulted_GetRef();
        P.Kind = EPart::Module;
        P.Spec.Shape = EGHShape::Cube;
        P.Spec.Material = 1;
        P.Id = I+1;
        P.LocalCm = FIntVector(20*I,0,10);
    }
    TestTrue(TEXT("共面无穿插"),ValidateBlueprint(Pair) == Ready);
    Pair.Parts[1].SubCm.X = -.4;
    TestTrue(TEXT("局部穿插允许保存"),ValidateBlueprint(Pair) == Ready);
    Pair.Parts[1].SubCm.X = 0.;
    Pair.Parts[1].LocalCm.X = 0;
    TestTrue(TEXT("完全重合拒绝保存"),ValidateBlueprint(Pair) == EPlacement::Occupied);
    Pair.Parts[1].LocalCm.X = 20;
    FPiece Anchor;
    Anchor.Floor = A.Floor;
    FConstructionPlan Plan;
    if (!TestTrue(TEXT("现场分配坐标基准，接地仍由地形采样决定"),
        Expand({},Pair,Anchor,Plan) == Ready && Plan.Added.Num() == 2 &&
        Plan.Added[0].GroundModule() && Plan.Added[1].GroundModule() &&
        !Plan.Added[0].Contacts && !Plan.Added[1].Contacts &&
        Plan.Added[1].Pose().Equals(Pair.Parts[1].Pose()*A.Floor,1.e-6))) return false;
    Plan.Added[0].Contacts = 1;
    FConstructionPlan Suspended;
    const auto& Root = Plan.Added[0];
    TestTrue(TEXT("完全重合只保留反馈稿，部分复用只保留连续编号的新增件"),
        Expand(Plan.Added,Pair,Anchor,Suspended) == EPlacement::NoChange &&
        Suspended.Added.IsEmpty() && Suspended.BlueprintDraft.Num() == 2 && Suspended.ReusedCount == 2 &&
        Expand({Root},Pair,Anchor,Suspended) == Ready && Suspended.BlueprintDraft.IsEmpty() &&
        Suspended.Added.Num() == 1 && Suspended.Added[0].Id == 2 && Suspended.ReusedCount == 1 &&
        Suspended.ReuseDigest == HashCombineFast(0,HashCombineFast(GetTypeHash(1),GetTypeHash(Root.Id))));
    for (auto& P : Pair.Parts) P.LocalCm.Z = 30;
    int32 Rejected = 0;
    if (!TestTrue(TEXT("同一组合可贴靠已安装件，真实接面承重"),
        Expand(Plan.Added,Pair,Root,Suspended) == Ready && Suspended.Added[0].Id == 3 &&
        !Suspended.Added[0].GroundModule() &&
        Validation::CheckBatch(Plan.Added,Suspended.Added,FLoadRules(),Rejected) == Ready)) return false;
    for (auto& P : Pair.Parts) P.LocalCm.Z += 10;
    TestTrue(TEXT("旧支点编号不能伪造悬空连接"),
        Expand(Plan.Added,Pair,Root,Suspended) == Ready &&
        Validation::CheckBatch(Plan.Added,Suspended.Added,FLoadRules(),Rejected) == EPlacement::NeedSupport);
    return true;
}
#endif
