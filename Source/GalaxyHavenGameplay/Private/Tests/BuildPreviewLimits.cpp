#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"

// 紧接 TestGridBuild，使用本轮实际落点、编号和底行五格碰撞。
void TestBuildPreviewLimits(FAutomationTestBase& Test, AGHPlanetCharacter& Walker,
    AGHGalaxyGameState& State, int32& TerrainRevision)
{
    using namespace GH::Building;
    const auto& Authority = AGHPlanetCharacter::BuildAuthority;
    const auto& Parts = State.GetHomePieces();
    const int32 Count = Parts.Num();
    constexpr int32 Middle = Wall::Columns / 2;
    if (!Test.TestTrue(TEXT("复用本轮铺设的五格底行"), Authority.IsBound() && Count >= 2 &&
        Parts.Last().Fixed() && Parts.Last().Kind == EPart::Wall && Parts.Last().Body.IsValid() &&
        Parts.Last().Cells.Num() == Wall::Count && Algo::Count(Parts.Last().Cells, uint8(1)) == 5 &&
        Parts.Last().Cells[Middle - 2] && Parts.Last().Cells[Middle] && Parts.Last().Cells[Middle + 2] &&
        Parts[Count - 2].Id == Parts.Last().FloorId)) return;
    const FPiece WallPart = Parts.Last();
    const auto FloorBody = Parts[Count - 2].Body;
    const auto Pose = WallPart.Pose();
    const int32 Revision = State.GetBuildRevision();
    const auto Unchanged = [&]
    {
        return State.GetBuildRevision() == Revision && Parts.Num() == Count &&
            Parts.Last().Fixed() && Parts.Last().Id == WallPart.Id && Parts.Last().Cells == WallPart.Cells &&
            Parts.Last().Body == WallPart.Body && WallPart.Body.IsValid() && Parts[Count - 2].Body == FloorBody;
    };
    const FVector Original = Walker.GetActorLocation();
    ON_SCOPE_EXIT { Walker.SetActorLocation(Original, false, nullptr, ETeleportType::TeleportPhysics); };
    const FVector Eye = Pose.TransformPosition(FVector(140, 0, 0));
    const auto MoveToWall = [&]
    {
        Walker.SetActorLocation(Pose.TransformPosition(FVector(260, 0, 100)), false, nullptr,
            ETeleportType::TeleportPhysics);
    };
    FGHBuildRequest Request;
    FPiece Plan;
    for (const auto Action : {EGHBuildAction::Cut, EGHBuildAction::Patch})
    {
        const int32 Cell = Middle + (Action == EGHBuildAction::Cut ? 0 : Wall::Columns);
        const FVector Local = Wall::CellCenter(Cell);
        const FVector Center = Pose.TransformPosition(Local);
        const FVector Edge = Pose.TransformPosition(Wall::CellCenter(Cell - 2));
        const auto Preview = [&](FVector From, FWallEdit* Edit = nullptr)
        {
            const FVector Aim = (Center - From).GetSafeNormal();
            return Walker.PreviewWall(From, Aim, Aim, Action, Plan, Request, Edit);
        };
        const auto Rejected = [&](FVector From, EPlacement Expected)
        {
            FWallEdit Edit;
            Edit.Changed.Add(INDEX_NONE);
            int32 Id = 0;
            return Preview(From) == Expected && Request.TargetId == WallPart.Id &&
                Preview(From, &Edit) == Expected && Edit.Pending.IsEmpty() &&
                Edit.Changed.Num() == 1 && Edit.Changed[0] == INDEX_NONE &&
                Authority.Execute(Walker, Request, Id) == Expected && !Id && Unchanged();
        };
        MoveToWall();
        const FVector Sight = Walker.GetActorLocation() + Walker.GetActorUpVector() * 50;
        for (const FVector& From : {Eye, Sight})
        {
            if (!Test.TestTrue(TEXT("无遮挡时切补包含笔心和边格"), Preview(Eye) == EPlacement::Ready &&
                Request.TargetId == WallPart.Id && Plan.Cells[Cell] && Plan.Cells[Cell - 2])) return;
            auto* Block = NewObject<UBoxComponent>(State.GetHomeScene());
            ON_SCOPE_EXIT { Block->DestroyComponent(); };
            Block->SetWorldTransform(FTransform(Pose.GetRotation(), (From + Edge) * .5));
            Block->InitBoxExtent(FVector(1));
            Block->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Block->SetCollisionResponseToAllChannels(ECR_Ignore);
            Block->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Block->SetGenerateOverlapEvents(false);
            Block->RegisterComponent();
            const auto Hit = [&](FVector Start, FVector End)
            {
                FHitResult Result;
                return Block->LineTraceComponent(Result, Start, End, FCollisionQueryParams::DefaultQueryParam);
            };
            if (!Test.TestTrue(TEXT("仅遮挡边格的一条视线，切补整笔拒绝且状态不变"),
                Hit(From, Edge) && !Hit(From == Eye ? Sight : Eye, Edge) &&
                !Hit(Eye, Center) && !Hit(Sight, Center) && Rejected(Eye, EPlacement::Blocked))) return;
        }
        // 笔心仍在 12 米内，横向偏移两格的首个变化格由界内移动到界外。
        const FVector FarEye = Pose.TransformPosition(FVector(350, 0, 150));
        const auto AtRange = [&](double Distance)
        {
            const double X = FMath::Sqrt(FMath::Square(Distance) - FMath::Square(500. - Local.Z));
            Walker.SetActorLocation(Pose.TransformPosition(FVector(X, Local.Y, 500)), false, nullptr,
                ETeleportType::TeleportPhysics);
        };
        AtRange(1199.);
        if (!Test.TestTrue(TEXT("边格在 12 米内可切补"), FVector::Dist(Walker.GetActorLocation(), Edge) < 1200. &&
            Preview(FarEye) == EPlacement::Ready && Request.TargetId == WallPart.Id && Plan.Cells[Cell - 2])) return;
        AtRange(1199.8);
        if (!Test.TestTrue(TEXT("笔心可达而边格越距，切补整笔拒绝且状态不变"),
            FVector::Dist(Walker.GetActorLocation(), Center) < 1200. && FVector::Dist(Walker.GetActorLocation(), Edge) > 1200. &&
            Rejected(FarEye, EPlacement::TooFar))) return;
    }

    MoveToWall();
    const FVector Face = Pose.TransformPosition(Wall::CellCenter(Middle) + FVector(Wall::Thickness * .5, 0, 0));
    const FVector Aim = (Face - Eye).GetSafeNormal();
    const int32 Serial = Walker.GetWinch().Serial;
    int32 Id = 0;
    if (!Test.TestTrue(TEXT("地形就绪时可命中墙体挂点"), Walker.PreviewWinch(Eye, Aim, Request) == EPlacement::Ready &&
        Request.TargetId == WallPart.Id && Request.TerrainRevision == TerrainRevision)) return;
    {
        // 与 ClientSamples 非末批使用同一个未就绪标记。
        TGuardValue<int32> Partial(TerrainRevision, INDEX_NONE);
        if (!Test.TestTrue(TEXT("地形中间批拒绝挂点并清除上次请求"),
            Walker.PreviewWinch(Eye, Aim, Request) == EPlacement::Stale && !Request.TargetId &&
            Walker.GetWinch().Serial == Serial && !Walker.GetWinch().A.Id && Unchanged())) return;
    }
    const auto Control = [&](EGHBuildAction Action)
    {
        FGHBuildRequest Command;
        Command.Action = Action;
        Command.Aim = FVector::ForwardVector;
        Command.WinchSerial = Walker.GetWinch().Serial;
        return Authority.Execute(Walker, Command, Id);
    };
    ON_SCOPE_EXIT { if (Walker.GetWinch().A.Id) Control(EGHBuildAction::Release); };
    if (!Test.TestTrue(TEXT("末批后在原墙格和地基完成挂绳"),
        Walker.PreviewWinch(Eye, Aim, Request) == EPlacement::Ready && Request.TerrainRevision == TerrainRevision &&
        Authority.Execute(Walker, Request, Id) == EPlacement::Ready && Id == WallPart.Id &&
        Walker.GetWinch().A.Cell == Middle && Walker.PreviewWinch(Pose.TransformPosition(FVector(-100, 0, 0)),
            -Pose.GetUnitAxis(EAxis::Z), Request) == EPlacement::Ready && Request.TargetId == WallPart.FloorId &&
        Authority.Execute(Walker, Request, Id) == EPlacement::Ready && Id == WallPart.FloorId)) return;
    TGuardValue<int32> Partial(TerrainRevision, INDEX_NONE);
    if (!Test.TestTrue(TEXT("后续地形更新期间仍可收绳、停绳和解除"),
        Control(EGHBuildAction::Reel) == EPlacement::Ready && Walker.GetWinch().bReeling &&
        Control(EGHBuildAction::Reel) == EPlacement::Ready && !Walker.GetWinch().bReeling &&
        Control(EGHBuildAction::Release) == EPlacement::Ready && !Walker.GetWinch().A.Id &&
        !Walker.GetWinch().B.Id && Unchanged())) return;
    UE_LOG(LogTemp, Display, TEXT("ServerPreviewLimits OK wall=%d blocked=4 range=2 winch=1 rev=%d"), WallPart.Id, Revision);
}
#endif
