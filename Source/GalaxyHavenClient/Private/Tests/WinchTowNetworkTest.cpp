#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWinchTowNetworkTest, "GalaxyHaven.Network.Tow",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWinchTowNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0, Cleared = 0, Rebuilt = 0;
        double Travel = 0, Distance = 0, VisibleSince = 0;
        int32 Pending = 0, ExpectedId = 0, ExpectedRevision = 0, ExpectedSerial = 0;
        bool bPulled = false, bRebuilt = false, bReattached = false;
        const bool bSwap = FParse::Param(FCommandLine::Get(), TEXT("GHTowSwap"));
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now < Run->Next) return false;
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* Scene = State ? State->GetHomeScene() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        int32 Serial = -1;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("NetworkTow %s rev=%d serial=%d op=%d travel=%.1f distance=%.1f"),
                Reason, Rev, Serial, Run->Pending, Run->Travel, Run->Distance));
            return true;
        };
        if (Now - Run->Start > 55) return Fail(TEXT("等待牵引或重建超时"));
        if (!Local || !Local->GetPlayerState() || !Scene || !Scene->IsReady() || !State->IsBuildingReady() ||
            World->GetNetMode() != NM_Client || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Id = Local->GetPlayerState()->GetPlayerId();
        const bool bBuilder = (Id < Other->GetPlayerState()->GetPlayerId()) != Run->bSwap;
        const auto* Owner = bBuilder ? Other : Local;
        const auto& Winch = Owner->GetWinch();
        Serial = Winch.Serial;
        const auto& Parts = State->GetHomePieces();
        if (State->GetBuildRecoveryCount() || Rev > 5 || Serial > 10 || (bBuilder && Local->GetWinch().A.Id))
            return Fail(TEXT("发生了意外变更"));
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.bReplay || Reply.PieceId != Run->ExpectedId || Reply.Revision != Run->ExpectedRevision ||
                Reply.Result != EPlacement::Ready)
                return Fail(*FString::Printf(TEXT("错误回执 result=%d id=%d revision=%d"),
                    int32(Reply.Result), Reply.PieceId, Reply.Revision));
            if (Rev < Run->ExpectedRevision || Serial < Run->ExpectedSerial) return false;
            Run->Pending = 0;
            Run->Next = Now + .25;
            return false;
        }
        if (Rev < Run->ExpectedRevision) return false;

        FGHBuildRequest Request;
        FPiece Plan;
        const auto Send = [&](int32 Target, int32 Revision, int32 AfterSerial,
            EGHBuildAction Control = EGHBuildAction::Place)
        {
            Run->ExpectedId = Target;
            Run->ExpectedRevision = Revision;
            Run->ExpectedSerial = AfterSerial;
            Run->Pending = Control == EGHBuildAction::Place ? Local->SubmitBuild(Request) : Local->SubmitWinchControl(Control);
            return Run->Pending ? false : Fail(TEXT("发送失败"));
        };
        if (Rev == 0)
        {
            if (!bBuilder) return false;
            if (!NetworkChecks::FindSite(*Local, Other, false, Request)) return Fail(TEXT("选址失败"));
            return Send(1, 1, 0);
        }
        if (Parts.IsEmpty() || !Parts[0].Fixed() || !Parts[0].Body.IsValid()) return false;
        const auto& Floor = Parts[0].Floor;
        const auto X = Floor.GetUnitAxis(EAxis::X), Z = Floor.GetUnitAxis(EAxis::Z);
        // 两个出生位置可能交换。各自选择同侧外角，避免斜穿横躺在地板上的残墙。
        const double NearY = Floor.InverseTransformPosition(Local->GetActorLocation()).Y < 0 ? -196. : 196.;
        // 翻倒的残墙可能遮住近侧地基角，重建和重挂均须在当前可见的地基上预览。
        const auto OnFloor = [&](auto Preview)
        {
            for (double Y : {NearY, -NearY, 0.})
            for (double Offset : {-198., -120., 0., 120., 190.})
            {
                const FVector Eye = Floor.TransformPosition(FVector(Offset, Y, 100.));
                if (Preview(Eye) && Request.TargetId == 1 && !Request.GroupId) return true;
            }
            return false;
        };
        const auto WallSite = [&]
        {
            if (Rev == 3)
                return OnFloor([&](FVector Eye)
                {
                    return Local->PreviewBuild(Eye, -Z, EPart::Wall, 0, Plan, Request, false, 0, 0, Parts[1].Slot)
                        == EPlacement::Ready && Plan.Slot == 0;
                });
            for (double Y : {0., -55., 55.})
            for (double Offset : {130., 85., 40.})
                if (Local->PreviewBuild(Floor.TransformPosition(FVector(Offset, Y, 160)), -Z, EPart::Wall, 0,
                    Plan, Request) == EPlacement::Ready && Plan.Slot == 0 && Request.TargetId == 1) return true;
            return false;
        };
        if (Rev == 1)
        {
            if (!bBuilder) return false;
            if (!WallSite()) return Fail(TEXT("建墙预览失败"));
            return Send(2, 2, 0);
        }
        if (Parts.Num() < 2) return false;
        const auto Pose = Parts[1].Pose();
        // 甲搭建，乙从靠近角色的一侧把远端整墙向自己拖来。
        if (Rev == 2)
        {
            if (bBuilder || Serial >= 3 || !NetworkChecks::StaticScene(*State, 2)) return false;
            if (Serial == 0)
            {
                if (Local->PreviewWinch(Floor.TransformPosition(FVector(-160, 0, 100)), -Z, Request) != EPlacement::Ready ||
                    Request.TargetId != 1) return Fail(TEXT("挂地基失败"));
                return Send(1, 2, 1);
            }
            if (Serial == 1)
            {
                if (Local->PreviewWinch(Floor.TransformPosition(FVector(0, 0, 100)), -Z, Request) != EPlacement::Occupied)
                    return Fail(TEXT("同一刚体应被拒绝"));
                if (Local->PreviewWinch(Pose.GetLocation() - X * 145, X, Request) != EPlacement::Ready ||
                    Request.TargetId != 2) return Fail(TEXT("挂墙失败"));
                return Send(2, 2, 2);
            }
            return Send(0, 2, 3, EGHBuildAction::Reel);
        }

        FVector A, B;
        auto* Group = Scene->FindDebris(2);
        if (Rev == 5)
        {
            if (Group || Serial != 10 || Owner->GetWinchPoints(A, B) || !NetworkChecks::StaticScene(*State, 2)) return false;
            if (!Parts[1].bRemoved || Parts[1].GroupId || !Parts[2].Fixed() || Parts[2].Id != 3 ||
                !Parts[2].BrokenSupports.IsEmpty() || Winch.A.Id || Winch.B.Id || Winch.bReeling ||
                !Run->bPulled || !Run->bRebuilt || !Run->bReattached) return Fail(TEXT("清理后原址或绞盘状态错误"));
            if (!Run->Cleared) Run->Cleared = Now;
            if (Now - Run->Cleared < 1.) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkTow OK player=%d rev=5 serial=10 travel=%.1f new=3 old=removed"),
                Id, Run->Travel);
            return true;
        }
        if (!Group || !Group->IsActiveGroup() || Serial < 4 ||
            !NetworkChecks::Shape(*Group, Parts, 1, Run->Travel)) return false;
        if (Parts[1].GroupId != 2 || Parts[1].BrokenSupports != TArray<int32>{1})
            return Fail(TEXT("断边记录错误"));
        if (Serial == 4)
        {
            if (Owner->GetWinchPoints(A, B) != 2 || Winch.A.Id != 1 || Winch.B.Id != 2 || Winch.B.GroupId != 2 ||
                !Winch.bReeling) return Fail(TEXT("脱落后未跟随原墙"));
            Run->Distance = FVector::Dist(A, B);
            if (Run->Distance > 145. || Run->Travel < 170.) return false;
            if (!Run->bPulled)
            {
                Run->bPulled = true;
                UE_LOG(LogTemp, Display, TEXT("NetworkTow player=%d builder=%d cornerY=%.0f"), Id, bBuilder, NearY);
                UE_LOG(LogTemp, Display, TEXT("NetworkTow pulled player=%d travel=%.1f distance=%.1f"), Id, Run->Travel, Run->Distance);
            }
            if (Rev == 3)
            {
                if (!bBuilder) return false;
                if (!WallSite())
                {
                    Run->VisibleSince = 0;
                    return false;
                }
                // 残件翻倒过程可能短暂露出槽位，持续可见后再提交，服务端照常复核占位和视线。
                if (!Run->VisibleSince) Run->VisibleSince = Now;
                if (Now - Run->VisibleSince < .5) return false;
                return Send(3, 4, 4);
            }
        }
        if (Rev != 4 || Parts.Num() != 3 || !NetworkChecks::StaticScene(*State, 2)) return false;
        if (!Parts[2].Fixed() || Parts[2].Id != 3 || !Parts[2].Pose().Equals(Pose, .1) ||
            !Parts[0].Supports(Parts[2])) return Fail(TEXT("原槽重建错误"));
        if (!Run->bRebuilt)
        {
            Run->bRebuilt = true;
            Run->Rebuilt = Now;
        }
        // 乙确认重挂后再收绳，甲看到新的收绳状态才能清理。两端无需依赖固定帧数等待对方。
        if (Serial == (bBuilder ? 9 : 8) && Owner->GetWinchPoints(A, B) == 2 && Winch.A.Id == 2 &&
            Winch.A.GroupId == 2 && Winch.B.Id == 1 && Winch.bReeling == bBuilder) Run->bReattached = true;
        if (bBuilder)
        {
            if (!Run->bReattached || !NetworkChecks::AimRoof(*Local, *Group, Request)) return false;
            if (Request.TargetId != 2) return Fail(TEXT("未选中牵引中的残墙"));
            if (!NetworkChecks::SignalLoss(Request)) return Fail(TEXT("无法触发残墙损失"));
            Run->ExpectedRevision = Rev + 1;
            return false;
        }
        if (Serial == 8 && Run->bReattached) return Send(0, 4, 9, EGHBuildAction::Reel);
        if (Now - Run->Rebuilt < 1.5) return false;
        if (Serial == 4) return Send(0, 4, 5, EGHBuildAction::Reel);
        if (Serial == 5)
        {
            if (Winch.bReeling || Winch.B.Id != 2) return Fail(TEXT("暂停后误拉新墙"));
            return Send(0, 4, 6, EGHBuildAction::Release);
        }
        if (Serial == 6)
        {
            if (!NetworkChecks::AimRoof(*Local, *Group, Request)) return false;
            if (Local->PreviewWinch(Request.Eye, Request.Aim, Request) != EPlacement::Ready ||
                Request.GroupId != 2 || Request.TargetId != 2) return Fail(TEXT("动态残件重挂失败"));
            return Send(2, 4, 7);
        }
        if (Serial == 7)
        {
            if (OnFloor([&](FVector Eye) { return Local->PreviewWinch(Eye, -Z, Request) == EPlacement::Ready; }))
                return Send(1, 4, 8);
        }
        return false;
    }));
    return true;
}
#endif
