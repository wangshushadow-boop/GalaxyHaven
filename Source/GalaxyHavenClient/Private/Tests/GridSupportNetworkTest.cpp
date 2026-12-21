#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DrillNetworkChecks.h"
#include "Algo/Count.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGridSupportNetworkTest, "GalaxyHaven.Network.GridSupport",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHGridSupportNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Pending = 0, ExpectedRevision = 0, Checked = -1;
        EPlacement Expected = EPlacement::Ready;
        bool bRejected = false;
        TArray<uint8> Dragged;
        NetworkChecks::FDrillCheck Drill;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Revision = State ? State->GetBuildRevision() : -1;
        const int32 Phase = Run->Drill.Step(Revision);
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("双端支撑验证 %s 版本=%d 已查=%d 操作=%d"),
                Reason, Revision, Run->Checked, Run->Pending));
            return true;
        };
        if (Run->Done)
        {
            if (Phase != 45) return Fail(TEXT("上段落下后墙脚不应再次脱落"));
            return Now - Run->Done > 2;
        }
        if (Now - Run->Start > 70) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
            !State->IsBuildingReady() || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Local->GetPlayerState()->GetPlayerId();
        const bool bA = Player < Other->GetPlayerState()->GetPlayerId();
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.bReplay || Reply.Result != Run->Expected || Reply.Revision != Run->ExpectedRevision)
                return Fail(TEXT("裁决或版本错误"));
            if (Reply.Result == EPlacement::Occupied) Run->bRejected = true;
            Run->Pending = 0;
        }
        if (Revision < Run->ExpectedRevision) return false;
        if (Run->Drill.Active())
        {
            const auto* Error = Run->Drill.Tick(*Local, *State, Player, Now);
            return Error ? Fail(Error) : false;
        }
        const auto& Parts = State->GetHomePieces();
        const auto Count = [](const FPiece& Piece) { return Algo::Count(Piece.Cells, uint8(1)); };
        // 自动化队列启动时间不同。甲先放地基，乙负责第一笔，两端都进测试后才继续。
        if (!bA && Run->Checked == -1 && Phase == 1) Run->Checked = 0;
        if (Phase != Run->Checked)
        {
            if (Phase != Run->Checked + 1 || State->GetBuildRecoveryCount()) return Fail(TEXT("遗漏版本"));
            if (Phase >= 2 && (Parts.Num() < 2 || !Parts[1].Fixed() || !Parts[1].Body.IsValid() ||
                Parts[1].Id != 2 || Parts[1].WallId != 2 || Parts[1].Cells.Num() != Wall::Count))
                return Fail(TEXT("原墙编号或碰撞错误"));
            if (Phase == 3 && Count(Parts[1]) == 33) Run->Dragged = Parts[1].Cells;
            if (Phase >= 4 && Phase <= 36 && Count(Parts[1]) != Phase - 3) return Fail(TEXT("点建格数错误"));
            if ((Phase == 36 || Phase == 37 || Phase == 38 || Phase == 40 || Phase == 44) &&
                Parts[1].Cells != Run->Dragged) return Fail(TEXT("逐格形状与拖建不符"));
            if (Phase == 39 && Count(Parts[1]) != 36) return Fail(TEXT("移柱后重试未增加三格"));
            if (Phase == 42 && (Parts.Num() != 4 || !Parts[3].Fixed() || !Parts[3].Body.IsValid() ||
                Parts[3].WallId != 2 || Count(Parts[1]) != 7 || Count(Parts[3]) != 41))
                return Fail(TEXT("加固后未留住上段"));
            if (Phase == 43 && (!Parts[3].bRemoved || Count(Parts[1]) != 49))
                return Fail(TEXT("修复后未合并静态片"));
            Run->Checked = Phase;
        }
        if (Phase == 45)
        {
            if (Parts.Num() != 5 || Count(Parts[1]) != 7 || Count(Parts[4]) != 25 ||
                Parts[4].GroupId != 5 || Parts[4].WallId != 2 || Parts[4].Body.IsValid())
                return Fail(TEXT("无右柱时脱落归属不符"));
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
            {
                if (!Group->IsActiveGroup()) continue;
                if (Group->GetGroupId() != 5 || Group->GetMembers().Num() != 1 ||
                    Group->GetMembers()[0].Cells != Parts[4].Cells) return Fail(TEXT("残件材料不符"));
                UE_LOG(LogTemp, Display, TEXT("NetworkGridSupport OK player=%d rev=%d same=33 braced=7+41 detached=25 group=5"), Player, Revision);
                Run->Done = Now;
                break;
            }
            return false;
        }

        if (Phase == 37 && (bA || Run->bRejected))
        {
            if (Parts.Num() != 3 || Parts[2].Slot != 6 || !Parts[2].Fixed() || Parts[1].Cells != Run->Dragged)
                return Fail(TEXT("边中柱占位或拒绝后墙体不符"));
            Run->Drill.Begin(*State, 3, false, !bA);
            return false;
        }
        // 甲横铺并擦回一格，乙从墙脚逐格重建，随后双方轮流施工。
        if (bA != (Phase == 0 || Phase == 2 || Phase == 3 || Phase == 36 || Phase == 41 || Phase == 44)) return false;
        FGHBuildRequest Request;
        FPiece Plan;
        const auto Submit = [&](EPlacement Result, EPlacement Expected = EPlacement::Ready)
        {
            if (Result != Expected)
                return Fail(*FString::Printf(TEXT("预览结果=%d 预期=%d"), int32(Result), int32(Expected)));
            Run->Expected = Expected;
            Run->ExpectedRevision = Revision + int32(Expected == EPlacement::Ready);
            Run->Pending = Local->SubmitBuild(Request);
            return Run->Pending ? false : Fail(TEXT("未提交"));
        };
        if (!Phase)
        {
            if (!NetworkChecks::FindSite(*Local,Other,false,Request)) return Fail(TEXT("没有地基选址"));
            return Submit(EPlacement::Ready);
        }
        const auto& Floor = Parts[0].Floor;
        FPiece WallPiece;
        WallPiece.Kind = EPart::Wall;
        WallPiece.Slot = 2;
        WallPiece.Floor = Floor;
        const FTransform Pose = WallPiece.Pose();
        const auto Cell = [](int32 Col, int32 Row) { return Wall::CellCenter(Row * Wall::Columns + Col); };
        const auto Edit = [&](EGHBuildAction Action, FVector A, FVector B, EPlacement Expected = EPlacement::Ready)
        {
            const auto Eye = Pose.TransformPosition(A + FVector(130,0,Phase == 1 ? 120 : 0));
            const auto Aim = [&](FVector P) { return (Pose.TransformPosition(P) - Eye).GetSafeNormal(); };
            const auto Result = Local->PreviewWall(Eye,Aim(A),Aim(B),Action,Plan,Request);
            if (Request.Slot != 2 || Request.TargetId != (Phase == 1 ? 1 : 2)) return Fail(TEXT("选错墙面"));
            return Submit(Result,Expected);
        };
        using Action = EGHBuildAction;
        if (Phase == 1) return Edit(Action::Line,Cell(8,0) + FVector(0,4,-10),Cell(8,16));
        if (Phase == 2) return Edit(Action::Line,Cell(8,16),Cell(24,16));
        if (Phase == 3) return Edit(Action::Erase,Cell(8,1),Cell(24,16));
        if (Phase < 36)
        {
            const int32 Step = Phase - 3;
            const FVector Next = Step <= 16 ? Cell(8,Step) : Cell(8 + Step - 16,16);
            return Edit(Action::Line,Next,Next);
        }
        // 边中柱横向占据 [-20,20] 厘米，高 300 厘米。斜线先跨列再跨行，
        // 两个端点格均空，只有中间的 (17,14) 格与柱顶重叠。
        if (Phase == 36)
            return Submit(Local->PreviewBuild(Floor.TransformPosition(FVector(60,30,195)),
                -Floor.GetUnitAxis(EAxis::Z),EPart::Post,0,Plan,Request,false,0,0,6));
        if (Phase == 37) return Edit(Action::Line,Cell(16,14),Cell(17,15),EPlacement::Occupied);
        if (Phase == 38) return Edit(Action::Line,Cell(16,14),Cell(17,15));
        if (Phase == 39) return Edit(Action::Erase,Cell(16,14),Cell(17,15));
        if (Phase == 40) return Edit(Action::Line,Cell(24,16),Cell(24,0));
        if (Phase == 42) return Edit(Action::Line,Cell(8,7),Cell(8,7));
        if (Phase == 43) return Edit(Action::Erase,Cell(24,15),Cell(24,0));
        return Edit(Action::Erase,Cell(8,7),Cell(8,7));
    }));
    return true;
}
#endif
