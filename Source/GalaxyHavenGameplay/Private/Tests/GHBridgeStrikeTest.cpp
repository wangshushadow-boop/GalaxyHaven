#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBuildValidation.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBuildingDebris.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"

// 相邻两格各有两组 1 m + 2 m 对角竖杆。只准备既有支架，选板和提交都由角色射线完成。
static void TestRodDeck(FAutomationTestBase& Test, AGHPlanetCharacter& Walker, AGHGalaxyGameState& State,
    TFunctionRef<bool(TArray<GH::Building::FPiece>&)> Commit)
{
    using namespace GH::Building;
    const int32 Base = State.GetHomePieces().Last().Id+1;
    const auto Up = Walker.GetActorUpVector();
    const FTransform Frame(Walker.GetActorQuat(), Walker.GetActorLocation()+Up*1800.);
    TArray<FPiece> Parts;
    Parts.SetNum(2);
    Parts[0].Floor = Frame;
    Parts[0].Id = Parts[0].FloorId = Base;
    Parts[1].Id = Parts[1].FloorId = Base+1;
    if (!Test.TestTrue(TEXT("相邻竖杆架沿同一地基网格排列"),
        Geometry::SetGrid(Parts[1],Parts[0],FIntPoint(1,0)))) return;
    for (int32 Root = 0; Root < 2; ++Root)
    for (int32 X : {-110,110})
    for (int32 H : {50,200})
    {
        auto& P = Parts.AddDefaulted_GetRef();
        P.Kind = EPart::Module;
        P.Id = Base+Parts.Num()-1;
        P.FloorId = Base+Root;
        P.HostId = H == 50 ? P.FloorId : P.Id-1;
        P.Floor = Parts[Root].Floor;
        P.LocalCm = FIntVector(X,X,H);
        P.Spec.Material = Block::Wood;
        P.Spec.Shape = H == 50 ? EGHShape::Rod1 : EGHShape::Rod2;
    }
    int32 Rejected = 0;
    if (!Test.TestTrue(TEXT("两格实心杆架均可承重"),
        Validation::CheckBatch({},Parts,{},{},Rejected) == EPlacement::Ready && Commit(Parts))) return;
    const auto Stand = [&](double X,double Y,double Z)
    {
        Walker.SetActorLocation(Frame.TransformPosition(FVector(X,Y,Z)),false,nullptr,ETeleportType::TeleportPhysics);
    };
    const auto Eye = [&] { return Walker.GetActorLocation()+Up*50.; };
    const auto Aim = [&](double X,double Y,double Z)
    {
        return (Frame.TransformPosition(FVector(X,Y,Z))-Eye()).GetSafeNormal();
    };
    FPiece Plan;
    FGHBuildRequest Request;
    const auto Preview = [&](double Z)
    {
        return Walker.PreviewBuild(Eye(),Aim(-110.,-110.,Z),EPart::Deck,0,Plan,Request);
    };
    const int32 Before = State.GetBuildRevision();
    Stand(-1240.,-110.,100.);
    Test.TestTrue(TEXT("杆顶在射程内但板心超出 12 米时拒绝"),Preview(300.) == EPlacement::TooFar);
    Stand(0.,0.,360.);
    Test.TestTrue(TEXT("角色占用板面时拒绝"),Preview(300.) == EPlacement::Occupied);
    Stand(0.,0.,100.);
    Test.TestTrue(TEXT("命中杆腰不换锚点"),Preview(220.) == EPlacement::NeedSupport);
    TArray<FPiece> Batch;
    Test.TestTrue(TEXT("仰视拖铺沿顶面选中相邻两板"),
        Walker.PreviewBatch(Eye(),Aim(-110.,-110.,300.),Aim(400.,0.,300.),EGHBuildRecipe::Rectangle,
            EPart::Deck,0,AutoLevel,Batch,Request) == EPlacement::Ready && Batch.Num() == 2 &&
            Request.TargetId == Base+3 && Request.EndOffset == FIntPoint(1,0));
    int32 Id = 0;
    Test.TestTrue(TEXT("竖杆顶部侧面可接标准板，预览和权威结果一致"),
        Preview(300.) == EPlacement::Ready && Request.TargetId == Base+3 && !Plan.HostId &&
        Plan.FloorId == Base && Plan.Pose().GetLocation().Equals(Frame.TransformPosition(FVector(0,0,310.)),.01) &&
        AGHPlanetCharacter::BuildAuthority.Execute(Walker,Request,Id) == EPlacement::Ready && Id == Base+10 &&
        State.GetBuildRevision() == Before+1 && State.GetHomePieces().Last().Body.IsValid());
}

// 在专服重开测试完成后与旧场景隔空布置双根夹具。命中、裁决、失稳和碰撞移交走正式入口。
void TestBridgeStrike(FAutomationTestBase& Test, AGHPlanetCharacter& Walker, AGHGalaxyGameState& State,
    bool& bFailDebris, TFunctionRef<bool(TArray<GH::Building::FPiece>&)> Commit)
{
    using namespace GH::Building;
    auto* Scene = State.GetHomeScene();
    const auto& World = State.GetHomePieces();
    const int32 First = World.Num();
    const int32 BaseId = World.IsEmpty() ? 1 : World.Last().Id+1;
    const auto Up = Walker.GetActorUpVector();
    const FTransform Frame(Walker.GetActorQuat(),Walker.GetActorLocation()+Up*1800.);
    TArray<FPiece> Parts;
    Parts.SetNum(5);
    for (int32 I = 0; I < 5; ++I) Parts[I].Id = BaseId+I;
    Parts[0].FloorId = BaseId;
    Parts[0].Floor = Frame;
    Parts[1].FloorId = BaseId+1;
    if (!Test.TestTrue(TEXT("跨根现场共用同一网格"),
        Geometry::SetGrid(Parts[1],Parts[0],FIntPoint(1,0)))) return;
    for (int32 I = 0; I < 2; ++I)
    {
        auto& Post = Parts[2+I];
        Post.Kind = EPart::Post;
        Post.Floor = Parts[I].Floor;
        Post.FloorId = Parts[I].Id;
        Post.Slot = 4+2*I;
    }
    Parts[4].Kind = EPart::Deck;
    Parts[4].Floor = Frame;
    Parts[4].FloorId = BaseId;
    Parts[4].LinkId = Parts[3].Id;
    int32 Rejected = 0;
    if (!Test.TestTrue(TEXT("双地基两柱桥整批生成碰撞"),
        Validation::CheckBatch({},Parts,{},{},Rejected) == EPlacement::Ready &&
        Commit(Parts) && World.Num() == First+5)) return;

    Walker.SetActorLocation(Frame.TransformPosition(FVector(400.,0.,100.)),false,nullptr,ETeleportType::TeleportPhysics);
    const auto Eye = Walker.GetActorLocation()+Up*50.;
    const auto Aim = (World[First+3].Pose().GetLocation()-Eye).GetSafeNormal();
    const int32 Revision = State.GetBuildRevision();
    const int32 PostId = BaseId+3;
    const auto PostBody = World[First+3].Body;
    const auto DeckBody = World[First+4].Body;
    FGHBuildRequest Request;
    const auto Under = (Frame.TransformPosition(FVector(200.,100.,300.))-Eye).GetSafeNormal();
    for (uint8 End = 0; End < 2; ++End)
    {
        FPiece Plan;
        FVector Marker = FVector::ZeroVector;
        if (!Test.TestTrue(TEXT("桥板射线分别解析近柱与远柱的实际顶面"),
            Walker.PreviewJoint(Eye,Under,End,Plan,Request,&Marker) == EPlacement::Ready &&
            Request.TargetId == BaseId+4 && Request.LowerId == BaseId+2+End &&
            Marker.Equals(Frame.TransformPosition(FVector(180.+40.*End,0.,300.)),.01))) return;
        Request.LowerId = BaseId+3-End;
        int32 Forged = 0;
        if (!Test.TestTrue(TEXT("伪造另一端的承载件编号不会断边"),
            AGHPlanetCharacter::BuildAuthority.Execute(Walker,Request,Forged) == EPlacement::Stale &&
            !Forged && State.GetBuildRevision() == Revision && World[First+4].BrokenSupports.IsEmpty())) return;
    }
    for (int32 Hit = 0; Hit < 4; ++Hit)
    {
        FPiece Plan;
        if (!Test.TestTrue(TEXT("真实射线选择远端柱和所属地基"),
            Walker.PreviewJoint(Eye,Aim,uint8(Hit/2),Plan,Request) == EPlacement::Ready &&
            Request.TargetId == PostId && Request.LowerId == BaseId+1)) return;
        int32 Id = 0;
        if (Hit == 3)
        {
            TGuardValue<bool> Guard(bFailDebris,true);
            if (!Test.TestTrue(TEXT("残件创建失败，双根均保留碰撞和原伤害"),
                AGHPlanetCharacter::BuildAuthority.Execute(Walker,Request,Id) == EPlacement::Stale &&
                !Id && State.GetBuildRevision() == Revision+Hit && !Scene->FindDebris(PostId) &&
                World[First+3].JointDamageB == JointHealth/2 && World[First+3].Body == PostBody &&
                World[First+4].Body == DeckBody && PostBody.IsValid() && DeckBody.IsValid())) return;
        }
        if (!Test.TestTrue(TEXT("单次敲击只发布一个版本"),
            AGHPlanetCharacter::BuildAuthority.Execute(Walker,Request,Id) == EPlacement::Ready &&
            Id == PostId && State.GetBuildRevision() == Revision+Hit+1)) return;
        if (Hit < 3 && !Test.TestTrue(TEXT("保留一只完好柱脚时两端都不脱落"),
            World[First+3].Fixed() && World[First+4].Fixed() && !Scene->FindDebris(PostId))) return;
    }
    const auto* Group = Scene->FindDebris(PostId);
    Test.TestTrue(TEXT("最后一脚断开，远柱与桥板跨根合成一个活动组，近端完整"),
        World[First].Fixed() && World[First+1].Fixed() && World[First+2].Fixed() &&
        World[First+3].GroupId == PostId && World[First+4].GroupId == PostId &&
        !PostBody.IsValid() && !DeckBody.IsValid() && Group && Group->IsActiveGroup() &&
        Group->GetMembers().Num() == 2 && Group->GetMembers()[0].Id == PostId &&
        Group->GetMembers()[1].Id == PostId+1 && !Scene->FindDebris(PostId+1));
    int32 Replayed = 0;
    Test.TestTrue(TEXT("重放失效命中不创建新残件"),
        AGHPlanetCharacter::BuildAuthority.Execute(Walker,Request,Replayed) == EPlacement::Stale &&
        !Replayed && Scene->FindDebris(PostId) == Group && State.GetBuildRevision() == Revision+4);
    TestRodDeck(Test,Walker,State,Commit);
}
#endif
