#include "Building/GHHomeBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPostJointTest, "GalaxyHaven.GameTools.BuildingPostJoint",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHPostJointTest::RunTest(const FString&)
{
    using namespace GH::Building;
    using FGroups = TArray<TArray<int32>>;
    FPiece Floor;
    Floor.Id = Floor.FloorId = 10;
    Floor.Floor = FTransform(FQuat(FVector::RightVector, 1.9), FVector(1500,0,95500));
    FPiece Post;
    Post.Kind = EPart::Post;
    Post.Floor = Floor.Floor;
    Post.FloorId = Floor.Id;
    for (int32 Slot = 0; Slot < 4; ++Slot)
    {
        if (!TestTrue(TEXT("倾斜地基四角均有一对柱脚"),
            PlanStructure({Floor}, FVector(180,180,0), Slot, Post) == EPlacement::Ready &&
            Post.Slot == Slot && Post.Id == 11)) return false;
    }
    const uint64 Pair = JointId(Post, Floor);
    const uint64 A = PostJointId(Post, Floor, 0);
    const uint64 B = PostJointId(Post, Floor, 1);
    TestTrue(TEXT("端点与整对断边分别编号"), Pair != A && Pair != B && A != B);
    const uint64 First[] = {A, A};
    const uint64 Both[] = {B, A};
    const uint64 All[] = {Pair};
    TArray<FPiece> Model{Floor, Post};
    const FGroups Dropped{{Post.Id}};
    TestTrue(TEXT("单端试断不影响另一端，整对断边语义不变"), DetachedGroups(Model, 10, First).IsEmpty() &&
        DetachedGroups(Model, 10, Both) == Dropped && DetachedGroups(Model, 10, All) == Dropped &&
        Model[1].JointDamageA == 0 && Model[1].JointDamageB == 0 && Model[1].BrokenSupports.IsEmpty());

    auto CutBase = Floor;
    auto CutPost = Post;
    const double Bottom = -Post.Extent().Z;
    TestTrue(TEXT("钻掉柱端 A 后只剩 B 承重，不再允许击打 A"),
        CutPost.CutLocal(FVector(-10.,0.,Bottom),15.) && Floor.Supports(CutPost) &&
        StrikePostJoint(CutPost,Floor,0) == EPlacement::BrokenJoint && CutPost.JointDamageA == 0 &&
        DetachedGroups({Floor,CutPost},10).IsEmpty() &&
        StrikePostJoint(CutPost,Floor,1) == EPlacement::Ready);
    const auto SeatB = Floor.Pose().InverseTransformPosition(Post.Pose().TransformPosition(FVector(10.,0.,Bottom)));
    TestTrue(TEXT("再钻掉地基侧的座孔 B 后两端均断，原件的耐久不变"),
        CutBase.CutLocal(SeatB,15.) && CutBase.Supports(Post) && !CutBase.Supports(CutPost) &&
        StrikePostJoint(CutPost,CutBase,1) == EPlacement::BrokenJoint && CutPost.JointDamageB == 50 &&
        DetachedGroups({CutBase,CutPost},10) == Dropped && Post.JointDamageB == 0);

    auto& Target = Model[1];
    TestTrue(TEXT("第一击只损伤 B"), StrikePostJoint(Target, Floor, 1) == EPlacement::Ready &&
        Target.JointDamageA == 0 && Target.JointDamageB == 50 && DetachedGroups(Model, 10).IsEmpty());
    auto Wrong = Floor;
    Wrong.Id = Wrong.FloorId = 9;
    TestTrue(TEXT("拒绝越界端点和错配地基，不改伤痕"), StrikePostJoint(Target, Floor, 2) == EPlacement::Invalid &&
        StrikePostJoint(Target, Wrong, 1) == EPlacement::Stale && Target.JointDamageA == 0 && Target.JointDamageB == 50);
    TestTrue(TEXT("B 断后 A 保持承重，重复命中无效"), StrikePostJoint(Target, Floor, 1) == EPlacement::Ready &&
        Target.JointDamageB == JointHealth && StrikePostJoint(Target, Floor, 1) == EPlacement::BrokenJoint &&
        Target.JointDamageA == 0 && Floor.Supports(Target) && DetachedGroups(Model, 10).IsEmpty() &&
        Failures(Model, Floor.Floor).IsEmpty() && DetachedGroups(Model, 10, First) == Dropped);
    Target.BrokenSupports.Add(Floor.Id);
    TestTrue(TEXT("已整对断裂的柱脚不能再打"), StrikePostJoint(Target, Floor, 0) == EPlacement::BrokenJoint &&
        Target.JointDamageA == 0 && DetachedGroups(Model, 10) == Dropped);
    Target.BrokenSupports.Reset();
    TestTrue(TEXT("末端损毁只移交一次，试算不写组号"), StrikePostJoint(Target, Floor, 0) == EPlacement::Ready &&
        StrikePostJoint(Target, Floor, 0) == EPlacement::Ready && !Floor.Supports(Target) &&
        DetachedGroups(Model, 10) == Dropped && Target.Fixed() && Failures(Model, Floor.Floor) == TArray<int32>{1});
    Target.GroupId = Target.Id;
    TestTrue(TEXT("脱落后不可重复命中或移交"), StrikePostJoint(Target, Floor, 0) == EPlacement::NeedPost &&
        DetachedGroups(Model, 10).IsEmpty());

    FPiece Rebuilt = Post;
    TestTrue(TEXT("同槽重建不受旧断边影响"), PlanStructure(Model, FVector(180,180,0), 3, Rebuilt) == EPlacement::Ready &&
        Rebuilt.Id == 12 && Rebuilt.Slot == Post.Slot && DetachedGroups({Floor, Rebuilt}, 10, Both).IsEmpty());
    Rebuilt.Floor.AddToTranslation(FVector(10,0,0));
    TestTrue(TEXT("柱脚和地基不对齐时拒绝试放"),
        PlanStructure({Floor}, FVector(180,180,0), 3, Rebuilt) == EPlacement::NeedSupport);

    // 断柱与屋顶仍有物理连接，但不能反向传力。单柱超出弯矩后与断柱一起脱落的是屋顶。
    FPiece Opposite = Post;
    Opposite.Id = 12;
    Opposite.Slot = 1;
    FPiece Roof = Floor;
    Roof.Id = 13;
    Roof.Kind = EPart::Roof;
    Post.JointDamageA = JointHealth;
    TestTrue(TEXT("两个对角支点仍可分担屋顶"), DetachedGroups({Floor, Post, Opposite, Roof}, 10).IsEmpty());
    Post.JointDamageB = JointHealth;
    TestTrue(TEXT("断柱和屋顶同组，另一柱继续站立"),
        DetachedGroups({Roof, Opposite, Post, Floor}, 10) == FGroups{{11,13}});
    return true;
}
#endif
