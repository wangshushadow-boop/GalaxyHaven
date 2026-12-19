#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Building/GHWinch.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::WinchAnchorTest
{
    constexpr int32 Anchor = 7 * Wall::Columns + 21;
    // 齐边整墙覆盖了地基外沿的顶面，第一挂点选在可见的地基外立面。
    const FVector Foot(-200, 100, -5);
    const FVector Face = Wall::CellCenter(Anchor) + FVector(10, 0, 0);

    enum class EStep { Base, Wall, Spoof, First, Replay, Second, Split, Erase, Repair, OldRelease, Release };
    struct FStep
    {
        EStep Step;
        bool bBuilder;
        int32 Revision, Serial, Points, ReplyId;
    };

    // 甲只施工，乙只操作绞盘。每项记录提交后两端应当看到的建筑版本、绞盘序号和端点数。
    constexpr FStep Steps[] = {
        {EStep::Base,       true,  1, 0, 0, 1},
        {EStep::Wall,       true,  2, 0, 0, 2},
        {EStep::Spoof,      false, 2, 0, 0, 0},
        {EStep::First,      false, 2, 1, 1, 1},
        {EStep::Replay,     false, 2, 1, 1, 1},
        {EStep::Second,     false, 2, 2, 2, 2},
        {EStep::Split,      true,  3, 3, 2, 2},
        {EStep::Erase,      true,  4, 4, 0, 2},
        {EStep::Repair,     true,  5, 4, 0, 2},
        {EStep::First,      false, 5, 5, 1, 1},
        {EStep::Second,     false, 5, 6, 2, 3},
        {EStep::OldRelease, false, 5, 6, 2, 0},
        {EStep::Release,    false, 5, 7, 0, 0},
    };

    bool CheckScene(const AGHGalaxyGameState& State, int32 Rev)
    {
        const auto& Parts = State.GetHomePieces();
        if (Rev < 3) return Parts.Num() == Rev && NetworkChecks::StaticScene(State, Rev);
        if (Parts.Num() != 3 || Parts[0].Id != 1 || !Parts[0].Fixed() || !Parts[0].Body.IsValid()) return false;
        // 中列完全切开，左右两片都还有墙脚。单格擦除只影响右片，修补不合并左右片。
        for (int32 Side : {1, 2})
        {
            const auto& P = Parts[Side];
            if (!P.Fixed() || P.Id != Side + 1 || P.WallId != 2 || P.FloorId != 1 || P.Slot != 2 ||
                !P.Body.IsValid() || !Parts[0].Supports(P) || P.Cells.Num() != Wall::Count) return false;
            for (int32 I = 0; I < Wall::Count; ++I)
            {
                const int32 Col = I % Wall::Columns;
                const bool bSolid = Wall::Original(I) && (Side == 1 ? Col < 16 : Col > 16) &&
                    !(Rev == 4 && I == Anchor);
                if (P.Cells[I] != uint8(bSolid)) return false;
            }
        }
        const auto Pose = Parts[2].Pose();
        const FVector Hit = Pose.TransformPosition(Face), Offset = Pose.GetUnitAxis(EAxis::X) * 30;
        FHitResult Result;
        const bool bHit = State.GetWorld()->LineTraceSingleByObjectType(Result, Hit + Offset, Hit - Offset,
            FCollisionObjectQueryParams(ECC_WorldDynamic));
        return Rev == 4 ? !bHit : bHit && Parts[2].Owns(Cast<UGHBuildingBox>(Result.GetComponent()));
    }

    bool CheckPoints(const AGHPlanetCharacter& Owner, const TArray<FPiece>& Pieces, const FStep& Step)
    {
        const auto& Cable = Owner.GetWinch();
        FVector A, B;
        if (Cable.bReeling || Owner.GetWinchPoints(A, B) != Step.Points) return false;
        if (!Step.Points) return !Cable.A.Id && !Cable.B.Id;
        const FVector Ground = Pieces[0].Floor.TransformPosition(Foot);
        if (Cable.A.Id != 1 || Cable.A.GroupId || Cable.A.WallId || Cable.A.Cell != INDEX_NONE ||
            !Cable.A.Local.Equals(Pieces[0].Pose().InverseTransformPosition(Ground), .2) ||
            !A.Equals(Ground, .2)) return false;
        if (Step.Points == 1) return !Cable.B.Id;
        // 右片接管同一材料格。局部位置和世界位置都不应随碰撞盒中心变化而漂移。
        return Cable.B.Id == (Step.Revision == 2 ? 2 : 3) && !Cable.B.GroupId &&
            Cable.B.WallId == 2 && Cable.B.Cell == Anchor && Cable.B.Local.Equals(Face, .2) &&
            B.Equals(Pieces[1].Pose().TransformPosition(Face), .2);
    }

    bool CheckVisuals(APlayerController& PC, int32 Points)
    {
        // 视图每帧更新，已解绑的模型还可留在池中，但不得显示或阻挡角色。
        const auto* Camera = PC.GetViewTarget();
        if (!Camera || Camera == PC.GetPawn()) return false;
        TInlineComponentArray<UDynamicMeshComponent*> Models;
        Camera->GetComponents(Models);
        int32 Anchors = 0, Ropes = 0;
        for (const auto* Model : Models)
        {
            if (!Model->IsRegistered()) continue;
            const bool bAnchor = Model->ComponentHasTag(TEXT("HomeWinchAnchor"));
            const bool bRope = Model->ComponentHasTag(TEXT("HomeWinchRope"));
            if ((bAnchor || bRope) && Model->IsCollisionEnabled()) return false;
            if (!Model->IsVisible()) continue;
            if (bAnchor) ++Anchors;
            if (bRope) ++Ropes;
        }
        return Anchors == Points && Ropes == int32(Points == 2);
    }
}

static bool RunWinchAnchor(FAutomationTestBase& Test, bool bLogout)
{
    using namespace GH::Building;
    using namespace GH::Building::WinchAnchorTest;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0, Done = 0;
        int32 Index = 0, Pending = 0, FirstOperation = 0, OldSerial = 0;
        bool bObserved = false;
        TWeakObjectPtr<AGHPlanetCharacter> Departing;
        FGHBuildRequest Request;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Run, bLogout]
    {
        const double Now = FPlatformTime::Seconds();
        const TCHAR* Name = bLogout ? TEXT("NetworkWinchLogout") : TEXT("NetworkWinchAnchor");
        if (Run->Done) return Now - Run->Done > 2;
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        int32 Serial = INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s %s 步骤=%d 版本=%d 序号=%d 操作=%d"),
                Name, Reason, Run->Index, Rev, Serial, Run->Pending));
            return true;
        };
        if (Now - Run->Start > 65) return Fail(TEXT("等待挂点同步超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || !State || !State->IsBuildingReady() ||
            !State->GetHomeScene() || !State->GetHomeScene()->IsReady() || World->GetNetMode() != NM_Client ||
            !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        const int32 Id = Local->GetPlayerState()->GetPlayerId();
        if (Run->bObserved)
        {
            // 乙不发释放请求。外部直接关闭乙进程，甲等待原角色和玩家记录都消失。
            if (Rev != 2 || State->GetBuildRecoveryCount()) return Fail(TEXT("离线期间建筑发生变化"));
            if (Other || Run->Departing.IsValid() || State->PlayerArray.Num() != 1 || !CheckVisuals(*PC, 0)) return false;
            FVector A, B;
            if (Local->GetWinch().A.Id || Local->GetWinch().B.Id || Local->GetWinchPoints(A, B) ||
                Local->GetWinch().bReeling || !CheckScene(*State, Rev)) return Fail(TEXT("离线后约束或碰撞未恢复"));
            UE_LOG(LogTemp, Display, TEXT("NetworkWinchLogout OK player=%d rev=2 remote=0 anchors=0"), Id);
            return true;
        }
        if (!Other || !Other->GetPlayerState()) return false;
        if (Id == Other->GetPlayerState()->GetPlayerId()) return false;
        const bool bBuilder = Id < Other->GetPlayerState()->GetPlayerId();
        const auto* Owner = bBuilder ? Other : Local;
        const auto& Cable = Owner->GetWinch();
        Serial = Cable.Serial;
        const auto& Parts = State->GetHomePieces();
        // 乙启动自动化时甲可能已建好墙。首次挂点必须由乙发起，之后双方逐步核对。
        if (!bBuilder && !Run->Index && Rev == 2) ++Run->Index;
        const auto& Step = Steps[Run->Index];
        const bool bSend = bBuilder == Step.bBuilder;
        const bool bReplay = Step.Step == EStep::Replay;
        const bool bReject = Step.Step == EStep::Spoof || Step.Step == EStep::OldRelease;
        if (!bSend && (bReplay || bReject)) { ++Run->Index; return false; }
        auto& Request = Run->Request;
        if (bSend && !Run->Pending)
        {
            FPiece Plan;
            using Action = EGHBuildAction;
            switch (Step.Step)
            {
            case EStep::Base:
                if (Rev || !NetworkChecks::FindSite(*Local, Other, false, Request)) return Fail(TEXT("空服选址失败"));
                break;
            case EStep::Wall:
            {
                const auto& Floor = Parts[0].Floor;
                if (Local->PreviewBuild(Floor.TransformPosition(FVector(60, 30, 195)), -Floor.GetUnitAxis(EAxis::Z),
                    EPart::Wall, 2, Plan, Request) != EPlacement::Ready || Plan.Slot != 2) return Fail(TEXT("建墙失败"));
                break;
            }
            case EStep::Spoof:
            case EStep::First:
            case EStep::Second:
            {
                const bool bGround = Step.Step == EStep::First;
                const auto& Floor = Parts[0].Floor;
                const auto Pose = Parts[1].Pose();
                const FVector Hit = bGround ? Floor.TransformPosition(Foot) : Pose.TransformPosition(Face);
                const auto Aim = bGround ? Floor.GetUnitAxis(EAxis::X) : -Pose.GetUnitAxis(EAxis::X);
                if (Local->PreviewWinch(Hit - Aim * 140, Aim, Request) != EPlacement::Ready ||
                    Request.Action != Action::Winch || Request.WinchSerial != Serial || !Request.Hit.Equals(Hit, .2) ||
                    Request.TargetId != (bGround ? 1 : Rev == 2 ? 2 : 3)) return Fail(TEXT("挂点预览错误"));
                if (Step.Step == EStep::Spoof) Request.Hit += Pose.GetUnitAxis(EAxis::Y) * 50;
                break;
            }
            case EStep::Replay:
                Run->Pending = Run->FirstOperation;
                Local->ServerBuild(Request, Run->Pending);
                break;
            case EStep::Split:
            case EStep::Erase:
            case EStep::Repair:
            {
                const auto Pose = Parts[1].Pose();
                const auto Eye = Pose.TransformPosition(FVector(180, 0, 0));
                const auto Aim = [&](int32 I) { return (Pose.TransformPosition(Wall::CellCenter(I)) - Eye).GetSafeNormal(); };
                const bool bSplit = Step.Step == EStep::Split;
                if (Local->PreviewWall(Eye, Aim(bSplit ? 16 : Anchor), Aim(bSplit ? 12 * Wall::Columns + 16 : Anchor),
                    Step.Step == EStep::Repair ? Action::Fill : Action::Erase, Plan, Request) != EPlacement::Ready ||
                    Request.TargetId != 2) return Fail(TEXT("原墙切割或修补预览失败"));
                break;
            }
            case EStep::OldRelease:
            case EStep::Release:
                Request = {};
                Request.Action = Action::Release;
                Request.Aim = FVector::ForwardVector;
                Request.Revision = Rev;
                Request.TerrainRevision = State->GetTerrainRevision();
                Request.WinchSerial = Run->OldSerial;
                if (!bReject) Run->Pending = Local->SubmitWinchControl(Action::Release);
                break;
            }
            if (!bReplay && Step.Step != EStep::Release) Run->Pending = Local->SubmitBuild(Request);
            if (Step.Step == EStep::First) Run->FirstOperation = Run->Pending;
            return Run->Pending ? false : Fail(TEXT("发送操作失败"));
        }
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending || (bReplay && !Reply.bReplay)) return false;
            if (Reply.Action != Request.Action || Reply.bReplay != bReplay || Reply.Revision != Step.Revision ||
                Reply.PieceId != Step.ReplyId || Reply.Result != (bReject ? EPlacement::Stale : EPlacement::Ready))
                return Fail(*FString::Printf(TEXT("回执错误 result=%d id=%d rev=%d"), int32(Reply.Result), Reply.PieceId, Reply.Revision));
        }
        // 角色属性、建造增量与操作回执经不同通道到达，需在三者一致后才推进。
        if (Rev < Step.Revision || Serial < Step.Serial) return false;
        if (Rev != Step.Revision || Serial != Step.Serial || State->GetBuildRecoveryCount() ||
            !CheckScene(*State, Rev) || !CheckPoints(*Owner, Parts, Step)) return Fail(TEXT("挂点、材料或碰撞不同步"));
        if (!CheckVisuals(*PC, Step.Points)) return false;
        UE_LOG(LogTemp, Display, TEXT("%s player=%d step=%d rev=%d serial=%d A=%d B=%d cell=%d replay=%d rejected=%d"),
            Name, Id, Run->Index, Rev, Serial, Cable.A.Id, Cable.B.Id, Cable.B.Cell, int32(bReplay), int32(bReject));
        if (bLogout && Step.Step == EStep::Second)
        {
            if (!bBuilder)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkWinchLogout bound player=%d rev=2 points=2"), Id);
                return true;
            }
            Run->Departing = Other;
            Run->bObserved = true;
            UE_LOG(LogTemp, Display, TEXT("NetworkWinchLogout observed player=%d rev=2 points=2"), Id);
            return false;
        }
        if (Step.Step == EStep::Second && Rev == 2) Run->OldSerial = Serial;
        Run->Pending = 0;
        ++Run->Index;
        if (Run->Index == UE_ARRAY_COUNT(Steps))
        {
            UE_LOG(LogTemp, Display, TEXT("NetworkWinchAnchor OK player=%d rev=%d serial=%d remapped=2->3 cell=%d"),
                Id, Rev, Serial, Anchor);
            Run->Done = Now;
        }
        // 只让即将发起下一次变化的一端停顿，留出远端观察中间状态的时间。
        else if (Steps[Run->Index].bBuilder == bBuilder) Run->Next = Now + .45;
        return false;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWinchAnchorNetworkTest, "GalaxyHaven.Network.WinchAnchor",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWinchAnchorNetworkTest::RunTest(const FString&)
{
    return RunWinchAnchor(*this, false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWinchLogoutNetworkTest, "GalaxyHaven.Network.WinchLogout",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWinchLogoutNetworkTest::RunTest(const FString&)
{
    return RunWinchAnchor(*this, true);
}
#endif
