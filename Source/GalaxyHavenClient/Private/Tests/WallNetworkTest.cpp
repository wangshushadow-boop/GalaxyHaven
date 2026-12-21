#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Building/GHWall.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::NetworkTest
{
    // 复用 BuildingNetworkTest.cpp 中检查过入口台阶高度的选址。
    bool FindSite(AGHPlanetCharacter& A, AGHPlanetCharacter& B, FGHBuildRequest& Request);
    bool OnFloor(AGHPlanetCharacter& Pawn, const FPiece& Base);
}

namespace GH::Building::WallTest
{
    // 晚加入场景中，第一块地基落下时乙还未连接。按 Land 首选的邻近落点预留走道，
    // 只用实际射线、地表和角色预览选址，不生成占位角色。
    bool SoloSite(AGHPlanetCharacter& A, FGHBuildRequest& Request)
    {
        const FVector Side = A.GetActorRightVector();
        const FVector Mid = A.GetActorLocation() + Side * 130;
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Across = Up.Cross(Side).GetSafeNormal();
        for (double Range : {440., 500., 380., 560., 620.})
        for (double Sign : {1., -1.})
        {
            const FVector Forward = Across * Sign;
            const FVector Eye = Mid + Forward * Range + Up * 200;
            FPiece Plan;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Plan, Request) != EPlacement::Ready) continue;
            const FVector Dir = Plan.Floor.InverseTransformVector(Forward);
            const int32 Turns = (24 + FMath::RoundToInt(FMath::Atan2(Dir.Y, Dir.X) * 12 / UE_PI)) % 24;
            if (A.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Plan, Request) != EPlacement::Ready) continue;
            const FVector Edge = Plan.Floor.TransformPosition(FVector(-215, 0, 0));
            FHitResult Hit;
            if (A.GetWorld()->LineTraceSingleByObjectType(Hit, Edge + Up * 100, Edge - Up * 100,
                FCollisionObjectQueryParams(ECC_WorldStatic)) && (Edge - Hit.ImpactPoint).Dot(Up) < 37) return true;
        }
        return false;
    }

    // 竖向扫掠从 Z=-110 到 34，底下十排各开五格，门拱再开三格。
    // 横切移除中央五排。预期值独立于编辑、连通片和碰撞生成函数。
    bool Door(int32 Row, int32 Column)
    {
        const int32 D = FMath::Abs(2 * Column - 35);
        return (Row < 10 && D <= 5) || (Row == 10 && D <= 3);
    }

    // 基准只描述每个版本的最终材料分布。G5 在原墙上方跨第 15/16 列和第 15/16 行扩建，
    // 框擦后仍保留两排，晚加入的快照必须同时恢复延伸格和原墙内的洞。
    bool Solid(bool bGrid, int32 Rev, int32 I)
    {
        const int32 Row = I / Wall::Columns, Col = I % Wall::Columns;
        if (Row < 13 && Col >= 8 && Col <= 27)
        {
            if (Rev == (bGrid ? 6 : 3)) return !Door(Row, Col);
            return bGrid || Rev != 5 || Row < 4;
        }
        if (!bGrid) return false;
        if (Row == 13) return Rev >= 3 && Col >= 10 && Col <= 22;
        return Rev >= 4 && Col >= 11 && Col <= 21 && (Row == 14 || (Rev == 4 && Row >= 15 && Row <= 16));
    }

    bool HasModel(const USceneComponent& Root, FName Tag, const FTransform& Pose, int32 Cells)
    {
        const UDynamicMeshComponent* Model = nullptr;
        for (const USceneComponent* Child : Root.GetAttachChildren())
        {
            if (!Child->ComponentHasTag(Tag)) continue;
            if (Model) return false;
            Model = Cast<UDynamicMeshComponent>(Child);
        }
        if (!Model || !Model->IsRegistered() || Model->IsCollisionEnabled() ||
            !Model->GetComponentTransform().Equals(Pose, .1)) return false;
        // 投影到墙面核对两侧的实际模型面积，避免只更新了碰撞、仍绘制原墙。
        const auto* Mesh = Model->GetMesh();
        if (!Mesh) return false;
        double Area = 0;
        for (int32 I : Mesh->TriangleIndicesItr())
            Area += FMath::Abs(Mesh->GetTriNormal(I).X) * Mesh->GetTriArea(I);
        return FMath::IsNearlyEqual(Area, 2 * Cells * Wall::CellWidth * Wall::CellHeight, .5);
    }

    bool StaticWall(const AGHGalaxyGameState& State, bool bGrid, int32 Rev)
    {
        const auto& Parts = State.GetHomePieces();
        if (Parts.Num() != (!bGrid && Rev == 5 ? 3 : 2)) return false;
        const auto& Base = Parts[0];
        const auto& P = Parts[1];
        if (Base.Id != 1 || Base.Kind != EPart::Foundation || !Base.Fixed() || !Base.Body.IsValid() ||
            P.Id != 2 || P.Kind != EPart::Wall || P.FloorId != 1 || P.Slot != 2 || !P.Fixed() ||
            !Base.Supports(P) || !P.Body.IsValid() || P.WallId != 2 || P.Cells.Num() != Wall::Count) return false;
        const FTransform Pose = P.Pose();
        const FVector Offset = Pose.GetUnitAxis(EAxis::X) * 30;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(WallNetwork), false);
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(State.GetWorld())) Query.AddIgnoredActor(Pawn);
        TArray<FHitResult> Hits;
        int32 Count = 0;
        for (int32 I = 0; I < Wall::Count; ++I)
        {
            const bool bSolid = Solid(bGrid, Rev, I);
            if (P.Cells[I] != uint8(bSolid)) return false;
            // 对每个格心查询实际场景。移交给物理刚体的上段不能还留有静态盒。
            const FVector C = Pose.TransformPosition(Wall::CellCenter(I));
            State.GetWorld()->LineTraceMultiByObjectType(Hits, C + Offset, C - Offset, FCollisionObjectQueryParams(ECC_WorldDynamic), Query);
            const int32 Row = I / Wall::Columns, Col = I % Wall::Columns;
            const bool bSeal = (Row == 13 || Row == 14) && Solid(bGrid, Rev, 12 * Wall::Columns + Col);
            if (Hits.Num() != int32(bSolid || bSeal)) return false;
            if (!bSolid && !bSeal) continue;
            const auto* Box = Cast<UGHBuildingBox>(Hits[0].GetComponent());
            if (!Box || Box->PieceIndex != 1 || Box->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
                !FMath::IsNearlyEqual(double(Hits[0].Distance), 20., .2)) return false;
            ++Count;
        }
        return HasModel(*P.Body.Get(), TEXT("HomeBuildingVisual"), Pose, Count);
    }

    bool Fragment(const AGHBuildingDebris& Group, const FPiece& Part)
    {
        const auto* Body = Cast<UDynamicMeshComponent>(Group.GetRootComponent());
        if (Part.Id != 3 || Part.WallId != 2 || Part.FloorId != 1 || Part.Slot != 2 ||
            Part.Kind != EPart::Wall || Part.GroupId != 3 || Part.Fixed() || Part.Body.IsValid() ||
            Part.bRemoved || Part.Cells.Num() != Wall::Count || Group.GetGroupId() != 3 ||
            Group.GetMembers().Num() != 1 || !Body || !Body->IsSimulatingPhysics() || !Body->IsCollisionEnabled() ||
            Body->GetSimpleCollisionShapes().BoxElems.Num() != 2) return false;
        for (int32 I = 0; I < Wall::Count; ++I)
            if (Part.Cells[I] != uint8(Wall::Original(I) && I / Wall::Columns >= 9)) return false;
        const auto& Member = Group.GetMembers()[0];
        const auto& Box = Body->GetSimpleCollisionShapes().BoxElems[0];
        return Member.Id == Part.Id && Member.WallId == 2 && Member.Cells == Part.Cells &&
            Member.Kind == uint8(Part.Kind) && Member.Slot == Part.Slot &&
            Box.Center.Equals(Member.Relative.TransformPosition(FVector(0, 0, 90)), .01) &&
            Box.Rotation.Quaternion().Equals(Member.Relative.GetRotation(), .001) &&
            FVector(Box.X, Box.Y, Box.Z).Equals(FVector(20, 400, 80), .01) &&
            HasModel(*Body, TEXT("HomeDebrisVisual"), Member.Relative * Group.GetActorTransform(), 120);
    }
}

static bool RunNetworkWall(FAutomationTestBase& Test, bool bGrid)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Stable = 0, Pressed = 0, Done = 0;
        int32 Pending = 0, ExpectedRevision = 0, Checked = 0;
        int32 Rejections = 0, Initial = INDEX_NONE;
        bool bOutside = false, bInDoor = false, bRejected = false, bInside = false, bBlocked = false;
        FVector Position = FVector::ZeroVector;
        EPlacement Expected = EPlacement::Ready;
        FGHBuildRequest Request;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Run, bGrid]
    {
        const TCHAR* Log = bGrid ? TEXT("NetworkGridBuild") : TEXT("NetworkWall");
        const int32 Open = bGrid ? 6 : 3;
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        FVector& P = Run->Position;
        const auto Fail = [&](const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s %s 版本=%d 操作=%d 乙=%s 门外=%d 门内=%d 通过=%d 受阻=%d"),
                Log, Reason, Rev, Run->Pending, *P.ToString(), int32(Run->bOutside), int32(Run->bInDoor),
                int32(Run->bInside), int32(Run->bBlocked)));
            return true;
        };
        if (Run->Done)
        {
            if (Rev != (bGrid ? 7 : 5)) return Fail(TEXT("完成后出现额外脱落或版本变化"));
            return Now - Run->Done > 2;
        }
        if (Now - Run->Start > (bGrid ? 100 : 65)) return Fail(TEXT("联机切墙超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
            !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        const int32 Id = Local->GetPlayerState()->GetPlayerId();
        const bool bPair = Other && Other->GetPlayerState() && Id != Other->GetPlayerState()->GetPlayerId();
        if (!bGrid && !bPair) return false;
        if (Run->Initial == INDEX_NONE)
        {
            if (bGrid && ((Rev != 0 && Rev != Open) || (!Rev && bPair) || State->GetBuildRecoveryCount()))
                return Fail(TEXT("晚加入首批快照错误"));
            Run->Initial = Rev;
        }
        const bool bA = bGrid ? !Run->Initial : Id < Other->GetPlayerState()->GetPlayerId();
        const auto& Parts = State->GetHomePieces();
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            UE_LOG(LogTemp, Display, TEXT("%s player=%d op=%d action=%d result=%d id=%d rev=%d"),
                Log, Id, Reply.Operation, int32(Reply.Action), int32(Reply.Result), Reply.PieceId, Reply.Revision);
            if (Reply.Action != Run->Request.Action || Reply.Result != Run->Expected || Reply.bReplay ||
                Reply.Revision != Run->ExpectedRevision ||
                Reply.PieceId != (Reply.Result == EPlacement::Ready ? (Reply.Revision == 1 ? 1 : 2) : 0))
                return Fail(TEXT("服务端裁决、目标或版本不符"));
            if (Reply.Result != EPlacement::Ready && bA)
            {
                if (Rev != 2 || Parts.Num() != 2 || !Parts[1].Cells.IsEmpty() || !Parts[1].Body.IsValid())
                    return Fail(TEXT("非法请求改变了完整墙"));
                ++Run->Rejections;
            }
            if (Reply.Result == EPlacement::Occupied)
            {
                if (Rev != Open || !WallTest::StaticWall(*State, bGrid, Rev)) return Fail(TEXT("占位拒绝改变现场"));
                UE_LOG(LogTemp, Display, TEXT("%s occupied rev=%d unchanged"), Log, Rev);
                Run->bRejected = true;
            }
            Run->Pending = 0;
        }
        if (Rev < Run->ExpectedRevision || (!bA && Rev < Open)) return false;
        const auto Send = [&](EPlacement Expected = EPlacement::Ready)
        {
            Run->Expected = Expected;
            Run->ExpectedRevision = Rev + int32(Expected == EPlacement::Ready);
            Run->Pending = Local->SubmitBuild(Run->Request);
            return Run->Pending ? false : Fail(TEXT("未提交请求"));
        };
        FPiece Plan;
        if (!Rev)
        {
            if (!Local->GetCharacterMovement()->IsMovingOnGround() ||
                (!bGrid && !Other->GetCharacterMovement()->IsMovingOnGround())) return false;
            const bool bFound = bGrid ? WallTest::SoloSite(*Local, Run->Request) :
                NetworkTest::FindSite(*Local, *Other, Run->Request);
            if (!bFound) return Fail(TEXT("未找到可步行入口"));
            return Send();
        }
        if (Rev == 1)
        {
            if (Parts.Num() != 1) return Fail(TEXT("地基记录不符"));
            const auto& Floor = Parts[0].Floor;
            if (Local->PreviewBuild(Floor.TransformPosition(FVector(60, 30, 195)), -Floor.GetUnitAxis(EAxis::Z),
                EPart::Wall, 2, Plan, Run->Request) != EPlacement::Ready || Plan.Slot != 2)
                return Fail(TEXT("入口墙预览失败"));
            return Send();
        }
        if (Rev > (bGrid ? 7 : 5) || Parts.Num() < 2) return Fail(TEXT("意外版本或缺少墙体"));
        const auto Pose = Parts[1].Pose();
        const auto Edit = [&](EGHBuildAction Action, FVector From, FVector To, EPlacement Expected = EPlacement::Ready)
        {
            const FVector Eye = Pose.TransformPosition(FVector(bA ? 160 : -160, 0, 10));
            const auto Aim = [&](FVector Point) { return (Pose.TransformPosition(Point) - Eye).GetSafeNormal(); };
            if (!bGrid && Rev == 4)
            {
                FGHBuildRequest Replacement;
                if (Local->PreviewReplacement(Eye, Aim(FVector::ZeroVector), true, Plan, Replacement) != EPlacement::Ready ||
                    Replacement.TargetId != 2 || !Plan.bDoorFrame || Plan.WallId != Plan.Id || Plan.Id == 2)
                    return Fail(TEXT("补回整面木墙后不能预览改建门框"));
            }
            const auto Result = Local->PreviewWall(Eye, Aim(From), Aim(To), Action, Plan, Run->Request);
            if (Result != Expected || Run->Request.TargetId != 2 || Run->Request.Action != Action)
                return Fail(*FString::Printf(TEXT("墙体预览异常，结果=%d"), int32(Result)));
            if (Plan.Cells.Num() != Wall::Count) return Fail(TEXT("缺少预览变化格"));
            for (int32 I = 0; I < Wall::Count; ++I)
            {
                const int32 Row = I / Wall::Columns;
                // 横切时上段只是移交，不能被计入本次扫掠主动删除的格子。
                const bool bChanged = !bGrid && Rev == 4 ? Wall::Original(I) && FMath::Abs(Row - 6) <= 2 :
                    WallTest::Solid(bGrid, Rev, I) != WallTest::Solid(bGrid, Rev + 1, I);
                if (Plan.Cells[I] != uint8(bChanged)) return Fail(TEXT("预览与预期扫掠范围不符"));
            }
            // 逐次复用合法预览，只改一个字段。必须由服务端拒绝，随后原墙仍可正常切割。
            if (!bGrid && Rev == 2)
            {
                auto& Request = Run->Request;
                switch (Run->Rejections)
                {
                case 0: ++Request.TargetId; return Send(EPlacement::Stale);
                case 1: --Request.Revision; return Send(EPlacement::Stale);
                case 2: Request.EndAim = FVector::ZeroVector; return Send(EPlacement::Invalid);
                case 3: Request.EndAim *= -1; return Send(EPlacement::Miss);
                case 4: Request.Eye += Pose.GetUnitAxis(EAxis::Z) * 3000; return Send(EPlacement::TooFar);
                }
            }
            return Send(Expected);
        };
        if (Rev >= 3 && Rev != Run->Checked)
        {
            if (!WallTest::StaticWall(*State, bGrid, Rev)) return Fail(TEXT("墙体形状、模型或逐格碰撞不符"));
            int32 Solid = 0;
            for (uint8 Cell : Parts[1].Cells) Solid += Cell;
            UE_LOG(LogTemp, Display, TEXT("%s static rev=%d checked=%d solid=%d"), Log, Rev, Wall::Count, Solid);
            if (bGrid && Rev == Open)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkGridBuild %s rev=6 wall=2 extended=24 door=64"),
                    bA ? TEXT("ready") : TEXT("snapshot"));
            }
            Run->Checked = Rev;
        }
        const auto Cell = [](int32 Col, int32 Row) { return Wall::CellCenter(Row * Wall::Columns + Col); };
        if (bGrid && Rev == 2) return Edit(EGHBuildAction::Line, Cell(10, 13), Cell(22, 13));
        if (bGrid && Rev == 3) return Edit(EGHBuildAction::Fill, Cell(11, 14), Cell(21, 16));
        if (bGrid && Rev == 4) return Edit(EGHBuildAction::Erase, Cell(21, 16), Cell(11, 15));
        const FVector Bottom(0, 0, -110), Top(0, 0, 40);
        if (Rev == Open - 1) return Edit(EGHBuildAction::Cut, Bottom, Top);
        if (!bPair) return false;
        auto* Walker = bA ? Other : Local;
        P = Pose.InverseTransformPosition(Walker->GetActorLocation());
        // 墙局部 +X 朝外。只给乙施加移动输入，甲从远端角色重复观察穿门、碰墙和退出。
        const auto WalkTo = [&](double X)
        {
            const FVector Delta(X - P.X, -P.Y, 0);
            if (!bA && Delta.Size() > 6)
                Local->AddMovementInput(Pose.TransformVector(Delta.GetSafeNormal()), FMath::Min(1., Delta.Size() / 110.));
            if (Delta.Size() > 12 || Walker->GetVelocity().Size() > 25) { Run->Stable = 0; return false; }
            if (!Run->Stable) Run->Stable = Now;
            return Now - Run->Stable > (bA ? .08 : .5);
        };
        if (Rev == Open)
        {
            const auto Close = [&](EPlacement Expected)
            {
                return bGrid ? Edit(EGHBuildAction::Fill, Cell(15, 0), Cell(20, 10), Expected) :
                    Edit(EGHBuildAction::Patch, Bottom, Top, Expected);
            };
            if (!Run->bOutside)
            {
                if (WalkTo(110)) Run->bOutside = true;
                return false;
            }
            if (!Run->bInDoor)
            {
                if (!WalkTo(-12)) return false;
                Run->bInDoor = true;
                UE_LOG(LogTemp, Display, TEXT("%s in door player=%d pos=%s"), Log, Id, *P.ToString());
                if (!bA) return Close(EPlacement::Occupied);
            }
            if (!WalkTo(-155) || !NetworkTest::OnFloor(*Walker, Parts[0])) return false;
            if (!Run->bInside)
                UE_LOG(LogTemp, Display, TEXT("%s crossed player=%d pos=%s"), Log, Id, *P.ToString());
            Run->bInside = true;
            return bA ? false : Close(EPlacement::Ready);
        }
        if (!Run->bInside || (!bA && !Run->bRejected)) return Fail(TEXT("未确认穿门和占位拒绝"));
        if (Rev == Open + 1)
        {
            if (P.X > -32 || FMath::Abs(P.Y) > 25) return Fail(TEXT("补墙后仍能穿过或偏离门洞"));
            if (!Run->bBlocked)
            {
                if (!bA) Local->AddMovementInput(Pose.GetUnitAxis(EAxis::X));
                if (P.X < -55) { Run->Pressed = 0; return false; }
                if (!Run->Pressed) Run->Pressed = Now;
                if (Now - Run->Pressed < (bA ? .4 : 1.3)) return false;
                Run->bBlocked = true;
                UE_LOG(LogTemp, Display, TEXT("%s blocked player=%d pos=%s"), Log, Id, *P.ToString());
            }
            if (!WalkTo(-155)) return false;
            if (bGrid)
            {
                if (State->GetBuildRecoveryCount()) return Fail(TEXT("正常增量发生额外快照恢复"));
                UE_LOG(LogTemp, Display, TEXT("NetworkGridBuild OK player=%d initial=%d rev=7 solid=245 recoveries=0"),
                    Id, Run->Initial);
                Run->Done = Now;
                return false;
            }
            return bA ? Edit(EGHBuildAction::Cut, FVector(0, -185, 0), FVector(0, 185, 0)) : false;
        }
        if (!Run->bBlocked) return Fail(TEXT("未验证封闭门洞"));
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(World))
        {
            if (!Actor->IsActiveGroup()) continue;
            if (Group) return Fail(TEXT("上段生成重复残片"));
            Group = Actor;
        }
        if (!Group) return false;
        if (!WallTest::Fragment(*Group, Parts[2])) return Fail(TEXT("上段模型、动态形状或归属不符"));
        const double Drop = FVector::Dist((Group->GetMembers()[0].Relative * Group->GetActorTransform()).GetLocation(),
            Pose.GetLocation());
        if (!Group->GetReplicatedMovement().bRepPhysics || Drop < 8) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkWall OK player=%d rev=5 retained=80 cut=100 detached=80 group=3 boxes=2 movement=%.1f"),
            Id, Drop);
        Run->Done = Now;
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallNetworkTest, "GalaxyHaven.Network.Wall",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWallNetworkTest::RunTest(const FString&)
{
    return RunNetworkWall(*this, false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGridBuildNetworkTest, "GalaxyHaven.Network.GridBuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHGridBuildNetworkTest::RunTest(const FString&)
{
    return RunNetworkWall(*this, true);
}
#endif
