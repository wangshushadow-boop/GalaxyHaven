#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Algo/Count.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::WallTest
{
    bool HasModel(const USceneComponent& Root, FName Tag, const FTransform& Pose, int32 Cells);
}

// 两条相邻的地基边。乙沿 3 号边竖一列短墙，甲沿 2 号边建挑出的上段。
// 打掉支柱中段后，上段只靠实际爆破推力、重力和物理碰撞砸向短墙。两组测试只改服务端阈值。
static bool RunImpact(FAutomationTestBase& Test, bool bBreak)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Released = 0, Done = 0;
        int32 Pending = 0, Expected = 0;
        bool bFirst = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Run, bBreak]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : -1;
        const auto Fail = [&](const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("NetworkImpact %s 版本=%d 操作=%d 强撞=%d"), Reason, Rev, Run->Pending, int32(bBreak)));
            return true;
        };
        if (Now - Run->Start > 60 || (Run->Released && Now - Run->Released > 8)) return Fail(TEXT("等待砸落超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        if (!Local || !Local->GetPlayerState() || !State || !State->IsBuildingReady() ||
            !State->GetHomeScene() || World->GetNetMode() != NM_Client) return false;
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
            if (Reply.Result != EPlacement::Ready || Reply.bReplay || Reply.Revision != Run->Expected ||
                Reply.PieceId != FMath::Min(Run->Expected, 3)) return Fail(TEXT("裁决或版本不符"));
            Run->Pending = 0;
        }
        if (Rev < Run->Expected) return false;
        const auto& Parts = State->GetHomePieces();
        const auto Count = [](const FPiece& Part) { return Algo::Count(Part.Cells, uint8(1)); };
        if (Rev >= 5)
        {
            if (Rev > (bBreak ? 6 : 5) || State->GetBuildRecoveryCount() || Parts.Num() != 3 ||
                !Parts[0].Fixed() || Parts[2].WallId != 3 || Parts[2].GroupId != 3 || Count(Parts[2]) != 95 ||
                Count(Parts[1]) != 8 || Parts[1].WallId != 2) return Fail(TEXT("爆破后墙体归属不符"));
            const auto Active = [&](const FPiece& Piece)
            {
                const auto* Group = State->GetHomeScene()->FindDebris(Piece.Id);
                if (!Group || !Group->IsActiveGroup() || Piece.Body.IsValid() || Group->GetMembers().Num() != 1) return false;
                const auto* Body = Cast<UDynamicMeshComponent>(Group->GetRootComponent());
                const auto& Member = Group->GetMembers()[0];
                return Body && Body->IsSimulatingPhysics() && Body->IsCollisionEnabled() &&
                    Member.Id == Piece.Id && Member.Cells == Piece.Cells &&
                    WallTest::HasModel(*Body, TEXT("HomeDebrisVisual"), Member.Relative * Group->GetActorTransform(), Count(Piece));
            };
            if (!Run->Released) Run->Released = Now;
            if (Rev == 5)
            {
                if (!Parts[1].Fixed() || !Parts[1].Body.IsValid() || !Parts[1].BrokenSupports.IsEmpty() ||
                    !Parts[0].Supports(Parts[1])) return Fail(TEXT("第一次移交误伤邻墙"));
                if (!Active(Parts[2])) return false;
                Run->bFirst = true;
                if (bBreak || Now - Run->Released < 2.5) return false;
            }
            else
            {
                if (!Run->bFirst || Parts[1].GroupId != 2 || Parts[1].BrokenSupports != TArray<int32>{1})
                    return Fail(TEXT("二次脱落未只断开短墙的地基接头"));
                if (!Active(Parts[1]) || !Active(Parts[2])) return false;
            }
            int32 Groups = 0;
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                if (Group->IsActiveGroup()) ++Groups;
            if (Groups != (bBreak ? 2 : 1)) return Fail(TEXT("活动残件重复或缺失"));
            if (!Run->Done) Run->Done = Now;
            if (Now - Run->Done < 2.) return false;
            // 等两条复制通道都稳定后再核对。未发生撞击时，短墙保持固定不能证明弱撞判定正确。
            const auto* Source = State->GetHomeScene()->FindDebris(Parts[2].GroupId);
            const auto* Trace = Source ? Source->FindImpactForTest(Parts[1].Id) : nullptr;
            if (!Trace)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkImpact MissingAuthorityContact player=%d rev=%d groups=%d"),
                    Player, Rev, Groups);
                return Fail(TEXT("没有收到权威接触记录，请检查服务端 -GHTraceBuildSync 和撞击目标"));
            }
            const double Threshold = Parts[1].MassKg() * (bBreak ? 900. : 100000.);
            if (Source->GetGroupId() != 3 || Trace->TargetId != 2 || Trace->Revision != 5 ||
                !FMath::IsFinite(Trace->Impulse) || Trace->Impulse <= 1000. ||
                !FMath::IsNearlyEqual(Trace->Threshold, Threshold) ||
                (Trace->Impulse >= Trace->Threshold) != bBreak || Trace->bQueued != bBreak)
                return Fail(TEXT("权威撞击的来源、目标、版本、冲量阈值或入队结果不符"));
            UE_LOG(LogTemp, Display, TEXT("NetworkImpact OK player=%d rev=%d groups=%d source=%d target=%d broken=%d impulse=%.1f threshold=%.1f queued=%d"),
                Player, Rev, Groups, Source->GetGroupId(), Trace->TargetId, int32(!Parts[1].Fixed()),
                Trace->Impulse, Trace->Threshold, Trace->bQueued);
            return true;
        }

        if (bA == (Rev == 1)) return false;
        FGHBuildRequest Request;
        FPiece Plan;
        const auto Send = [&](EPlacement Status)
        {
            if (Status != EPlacement::Ready)
                return Fail(*FString::Printf(TEXT("预览结果=%d"), int32(Status)));
            Run->Expected = Rev + 1;
            Run->Pending = Local->SubmitBuild(Request);
            return Run->Pending ? false : Fail(TEXT("请求未发出"));
        };
        if (!Rev)
        {
            if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            if (!NetworkChecks::FindSite(*Local,Other,false,Request)) return Fail(TEXT("选址失败"));
            return Send(EPlacement::Ready);
        }
        FPiece Panel;
        Panel.Kind = EPart::Wall;
        Panel.Floor = Parts[0].Floor;
        Panel.Slot = Rev == 1 ? 3 : 2;
        const FTransform Pose = Panel.Pose();
        const auto Cell = [](int32 Col, int32 Row) { return Wall::CellCenter(Row * Wall::Columns + Col); };
        constexpr int32 Middle = Wall::Columns / 2;
        // 短墙占据西南角一格。起笔向内偏 5 cm，避开两条边的等距线，整笔仍在首格内。
        constexpr int32 Corner = Wall::ChunkSize;
        if (Rev == 4)
        {
            if (Parts.Num() != 3 || Count(Parts[2]) != 106 || Count(Parts[1]) != 8) return Fail(TEXT("挑墙形状不符"));
            // 在第 5 行略偏下引爆，正好清掉底部 11 格，避免残余墙脚成为第三个撞击目标。
            const FVector Eye = Pose.TransformPosition(FVector(140,Cell(Middle,0).Y,-25));
            return Send(Local->PreviewBlast(Eye,-Pose.GetUnitAxis(EAxis::X),Plan,Request));
        }
        const int32 Col = Rev == 1 ? Corner : Middle;
        const FVector A = Rev == 3 ? Cell(Middle-1,16) : Cell(Col,0) + FVector(0,Rev == 1 ? 5 : 0,-10);
        const FVector B = Rev == 3 ? Cell(Middle+16,20) : Cell(Col,Rev == 1 ? 7 : 15);
        const auto Eye = Pose.TransformPosition(A + FVector(130,0,Rev == 3 ? 0 : 90));
        const auto Aim = [&](FVector P) { return (Pose.TransformPosition(P) - Eye).GetSafeNormal(); };
        return Send(Local->PreviewWall(Eye,Aim(A),Aim(B),Rev == 3 ? EGHBuildAction::Fill : EGHBuildAction::Line,Plan,Request));
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHImpactNetworkTest, "GalaxyHaven.Network.Impact",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHImpactNetworkTest::RunTest(const FString&)
{
    return RunImpact(*this, true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWeakHitNetworkTest, "GalaxyHaven.Network.WeakHit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHWeakHitNetworkTest::RunTest(const FString&)
{
    return RunImpact(*this, false);
}
#endif
