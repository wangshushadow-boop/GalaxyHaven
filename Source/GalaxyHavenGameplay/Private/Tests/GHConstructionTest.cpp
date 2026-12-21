#include "Building/GHConstructionInternal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintInternal.h"
#include "Building/GHBuildGeometry.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHConstructionTest, "GalaxyHaven.GameTools.Construction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHConstructionTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Construction;
    FPiece Origin;
    Origin.Floor = FTransform(FRotator(10.,15.,1.),FVector(2000.,-175.,300.));
    FConstructionPlan Plan;
    const FSelection Area{EGHBuildRecipe::Rectangle,EPart::Foundation,0,0,FIntPoint(2,1)};
    if (!TestTrue(TEXT("矩形六地基"), Expand({}, Origin,Area,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 6 && CheckStructure({},Plan,{}, {}) == EPlacement::Ready)) return false;
    auto Roots = Plan.Added;
    auto Back = Area;
    Back.End = FIntPoint(-2,-1);
    if (!TestTrue(TEXT("反向拖动"), Expand({},Roots.Last(),Back,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 6)) return false;
    for (int32 I = 0; I < 6; ++I)
        TestTrue(TEXT("共用局部标高"), Roots[I].Floor.Equals(Plan.Added[I].Floor,.001) &&
            Roots[I].GridCell == Plan.Added[I].GridCell);
    TestTrue(TEXT("全部保留"), Expand(Roots,Roots[0],Area,Plan) == EPlacement::NoChange &&
        Plan.Kept.Num() == 6 && Plan.Added.IsEmpty());
    Back.End.X = MIN_int32;
    TestTrue(TEXT("极端坐标先拒绝"), Expand({},Origin,Back,Plan) == EPlacement::Limit && Plan.Added.IsEmpty());
    FConstructionPlan Wide;
    const FSelection Grid{EGHBuildRecipe::Rectangle,EPart::Foundation,0,0,FIntPoint(4,3)};
    if (!TestTrue(TEXT("五乘四地基"),Expand({},Origin,Grid,Wide) == EPlacement::Ready)) return false;
    auto& Last = Wide.Added.Last();
    Last.Id = Last.FloorId = MAX_int32 - MaxPieces;
    FSelection Frame{EGHBuildRecipe::Frame,EPart::Beam,0,0,FIntPoint(3,3)};
    TestTrue(TEXT("十六格框架恰好达到上限"),Expand(Wide.Added,Wide.Added[0],Frame,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == MaxPieces && Plan.Added.Last().Id == MAX_int32);
    Frame.End = Grid.End;
    TestTrue(TEXT("超限时不再分配编号"),Expand(Wide.Added,Wide.Added[0],Frame,Plan) == EPlacement::Limit &&
        Plan.Added.Num() == MaxPieces && Plan.Added.Last().Id == MAX_int32);

    auto Wall = Area;
    Wall.Kind = EPart::Wall;
    Wall.Mode = EGHBuildRecipe::Perimeter;
    TestTrue(TEXT("围墙只取十条外边"), Expand(Roots,Roots[0],Wall,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 10 && CheckStructure(Roots,Plan,{}, {}) == EPlacement::Ready);
    Wall.Mode = EGHBuildRecipe::Pair;
    Wall.End = FIntPoint::ZeroValue;
    TestTrue(TEXT("两面墙共用一次静载"), Expand(Roots,Roots[0],Wall,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 2 && Plan.Added[0].Slot == 0 && Plan.Added[1].Slot == 2);

    auto Parts = BlueprintPreset(0).Parts;
    auto Post = Parts[1];
    Post.Id = 5;
    Post.HostId = 4;
    Post.Slot = 1; // 远离 0、2 对角柱的支撑线。
    Post.Level = 1;
    Post.JointDamageA = 9;
    Parts.Add(Post);
    const FSelection Stairs{EGHBuildRecipe::Stairwell,EPart::StairDeck,0,0,FIntPoint::ZeroValue};
    if (!TestTrue(TEXT("改造先分配新板再重挂原柱"), Expand(Parts,Parts[0],Stairs,Plan) == EPlacement::Ready &&
        Plan.Added.Num() == 3 && Plan.Retired.Num() == 2 && Plan.Added[0].Kind == EPart::StairDeck &&
        Plan.Added[1].HostId == 6 && Plan.Added[1].JointDamageA == 9 && Plan.Added[2].HostId == 6 &&
        Parts[3].Fixed() && Parts[3].Kind == EPart::Deck && Parts[4].HostId == 4)) return false;
    // 单柱偏载的旧平台不可直接换板，已分配的仅是临时编号。
    TestTrue(TEXT("换板必须复核上层偏载"), CheckStructure(Parts,Plan,{}, {}) == EPlacement::Overload &&
        Parts.Num() == 5 && Parts[3].Fixed());
    auto Strong = Parts;
    Strong[4].JointDamageA = 0;
    auto Extra = Strong[1];
    Extra.Id = 6;
    Extra.Slot = 1;
    Strong.Add(Extra);
    Extra.Id = 7;
    Extra.Slot = 3;
    Strong.Add(Extra);
    TestTrue(TEXT("加固后改造可重试"), Expand(Strong,Strong[0],Stairs,Plan) == EPlacement::Ready &&
        CheckStructure(Strong,Plan,{}, {}) == EPlacement::Ready);
    Parts[3].Drill.Remaining = .8f;
    TestTrue(TEXT("不能用梯间修复钻损"), Expand(Parts, Parts[0],Stairs,Plan) == EPlacement::Conflict &&
        Parts[3].Drill.Remaining == .8f && Plan.Added.IsEmpty() && Plan.Retired.IsEmpty());
    Parts[3].Drill = {};
    Parts[3].BrokenSupports.Add(2);
    TestTrue(TEXT("不能用梯间恢复断边"), Expand(Parts,Parts[0],Stairs,Plan) == EPlacement::Conflict &&
        Parts[3].BrokenSupports.Contains(2) && Plan.Added.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHThreeStoreyHouseTest, "GalaxyHaven.GameTools.ThreeStoreyHouse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHThreeStoreyHouseTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using namespace GH::Building::Construction;
    TArray<FPiece> Parts;
    const auto Build = [&](const FPiece& Root, FSelection S)
    {
        FConstructionPlan Plan;
        auto Status = Expand(Parts,Root,S,Plan);
        if (Status == EPlacement::Ready) Status = CheckStructure(Parts,Plan,{}, {});
        if (Status != EPlacement::Ready)
        {
            AddError(FString::Printf(TEXT("住宅施工失败 mode=%d kind=%d level=%d status=%d id=%d"),
                int32(S.Mode),int32(S.Kind),S.Level,int32(Status),Plan.Problem));
            return false;
        }
        Parts.Append(MoveTemp(Plan.Added));
        return true;
    };
    const FIntPoint End(2,2);
    if (!Build({}, {EGHBuildRecipe::Rectangle,EPart::Foundation,0,0,End})) return false;
    const auto Base = Parts[0];
    for (int32 Level = 0; Level < 3; ++Level)
    {
        const auto Frame = Level == 0 ? EGHBuildRecipe::Braced : EGHBuildRecipe::Frame;
        if (!Build(Base,{Frame,EPart::Post,Level,1,End})) return false;
        if (!Build(Base,{EGHBuildRecipe::Perimeter,EPart::Wall,Level,0,End})) return false;
        if (Level < 2 && !Build(Parts[3+Level],{EGHBuildRecipe::Stairwell,EPart::StairDeck,Level,Level ? 0 : 2,{0,0}}))
            return false;
        if (!Build(Base,{EGHBuildRecipe::Rectangle, Level == 2 ? EPart::Roof : EPart::Deck,Level,0,End})) return false;
    }
    int32 Decks = 0, Stairs = 0, Walls = 0, Roofs = 0;
    for (const auto& P : Parts)
    {
        Decks += int32(IsDeck(P.Kind));
        Stairs += int32(P.Kind == EPart::Stairs);
        Walls += int32(P.Kind == EPart::Wall);
        Roofs += int32(P.Kind == EPart::Roof);
    }
    TestTrue(TEXT("三层主体完整"), Decks == 18 && Stairs == 2 && Walls == 36 && Roofs == 9);
    for (int32 I = 0; I < 9; ++I)
        TestTrue(TEXT("逐根复核静载"), DetachedGroups(Parts,Parts[I].Id).IsEmpty());
    // 模板只采集一个根，保留三层宿主链，不能把现场钻切写进设计。
    TArray<int32> Selected;
    TArray<FPiece> Original;
    for (const auto& P : Parts)
        if (P.FloorId == 1) Selected.Add(P.Id);
    FBlueprintDesign Design, Decoded;
    TArray<uint8> Bytes;
    TArray<int32> Full;
    for (const auto& P : Parts) Full.Add(P.Id);
    if (!TestTrue(TEXT("九根住宅同时采集并保留两处梯口"),
        CaptureBlueprint(Parts,Full,1,Design,Original) == EPlacement::Ready &&
        EncodeBlueprint(Design,Bytes) && DecodeBlueprint(Bytes,Decoded) &&
        Decoded.Parts.Num() == Parts.Num() && Decoded.Parts[8].Kind == EPart::Foundation)) return false;
    Parts[0].Drill.Remaining = .99f;
    Parts[0].Drill.Boxes.Add(FBox::BuildAABB(FVector::ZeroVector,FVector(10)));
    if (!TestTrue(TEXT("三层设计往返"),CaptureBlueprint(Parts,Selected,1,Design,Original) == EPlacement::Ready &&
        EncodeBlueprint(Design,Bytes) && Bytes[0] == 5 && DecodeBlueprint(Bytes,Decoded) &&
        Decoded.Parts.Num() == Selected.Num() && Decoded.Parts.Last().Level == 2 &&
        !Decoded.Parts[0].Drill.Edited() && Parts[0].Drill.Edited())) return false;
    Decoded.Parts.Last().HostId = 1;
    TestTrue(TEXT("越层宿主拒绝"),ValidateBlueprint(Decoded) == EPlacement::NeedSupport);
    UE_LOG(LogTemp,Display,TEXT("ThreeStoreyHouse parts=%d decks=%d stairs=%d walls=%d roofs=%d"),
        Parts.Num(),Decks,Stairs,Walls,Roofs);
    return true;
}
#endif
