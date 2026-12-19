#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugCommandsNetworkTest,"GalaxyHaven.Network.DebugCommands",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHDebugCommandsNetworkTest::RunTest(const FString&)
{
    struct FRun
    {
        FGHDebugBatch Batch;
        int32 Initial = 0, Revision = 0, Step = 0;
        int32 Build = 0, Piece = 0, Journey = 0, Encounter = 0;
        FVector Start = FVector::ZeroVector;
        double Started = FPlatformTime::Seconds();
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        using namespace GH::Inventory;
        const auto Fail = [&](const TCHAR* Reason)
        {
            AddError(FString::Printf(TEXT("调试指令阶段 %d 失败 %s"),Run->Step,Reason));
            return true;
        };
        if (FPlatformTime::Seconds() - Run->Started > 70.) return Fail(TEXT("等待权限、库存或指令回执超时"));
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Service = PC ? PC->FindComponentByClass<UGHDebugComponent>() : nullptr;
        auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || !Service || !Service->SessionId() || !Bag || !Bag->GetSnapshot().Revision)
            return false;
        bool bPeer = false;
        for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
            if (Other->GetLocalRole() == ROLE_SimulatedProxy) bPeer = true;
        if (!bPeer && !Run->Step) return false;
        const bool bWriter = Service->CanWrite();
        FString Instance;
        FParse::Value(FCommandLine::Get(),TEXT("GHDebugInstance="),Instance);
        if (bWriter != (Instance==TEXT("Client1"))) return Fail(TEXT("授权身份不符"));
        const auto& Stock = Bag->GetSnapshot();
        const auto& Last = Service->Last();
        auto& Batch = Run->Batch;
        if (!Run->Step)
        {
            Run->Initial = Stock.Quantity(Wood);
            Run->Revision = Stock.Revision;
            Batch.Session = Service->SessionId();
            Batch.Target = Pawn->GetPlayerState()->GetPlayerId();
            Batch.Life = Pawn->Actions().Life();
            Batch.Command = TEXT("GiveWood");
            Batch.Argument = 1.;
            Batch.Request = Service->Command(Batch.Command,Batch.Target,Batch.Life,Batch.Argument);
            if (bWriter != (Batch.Request > 0)) return Fail(TEXT("本地写入门禁错误"));
            if (!bWriter)
            {
                Batch.Request = 1;
                Service->ServerApply(Batch);
            }
            ++Run->Step;
            return false;
        }
        if (Last.Request != Batch.Request) return false;
        if (!bWriter)
        {
            if (Last.Status != TEXT("Denied") || Stock.Quantity(Wood) != Run->Initial || Stock.Revision != Run->Revision)
                return Fail(TEXT("观察者写入未拒绝"));
        }
        else
        {
            using namespace GH::Building;
            auto* State = World->GetGameState<AGHGalaxyGameState>();
            auto* Journal = PC->FindComponentByClass<UGHJourney>();
            if (!State || !State->IsBuildingReady() || !Journal) return false;
            const auto* Camp = Journal->State().Camp.Get();
            const auto* Beast = IsValid(Camp) ? Camp->Beast.Get() : nullptr;
            if (Run->Journey)
            {
                const auto& Reply = Journal->Last();
                if (Reply.Id != Run->Journey) return false;
                if (Reply.Result != EGHResult::Success) return Fail(TEXT("营地或战斗操作被拒绝"));
                if (Journal->State().Revision < Reply.Revision) return false;
                Run->Journey = 0;
            }
            const auto Act = [&](EGHAction Action)
            {
                Run->Journey = Journal->Send(Action);
                if (!Run->Journey) return Fail(TEXT("无法发起营地请求"));
                ++Run->Step;
                return false;
            };
            const auto Next = [&](const TCHAR* Name, double Argument, int32 Life)
            {
                Batch.Command = Name;
                Batch.Argument = Argument;
                Batch.Life = Life;
                Batch.Request = Service->Command(Name,Batch.Target,Life,Argument);
                ++Run->Step;
                return false;
            };
            const auto SprintLimit = [Pawn]
            {
                Pawn->SetSprinting(true);
                const float Speed = Pawn->GetCharacterMovement()->GetMaxSpeed();
                Pawn->SetSprinting(false);
                return Speed;
            };
            switch (Run->Step)
            {
            case 1:
                if (Last.Status != TEXT("Applied") || Last.bReplay) return Fail(TEXT("发放回执错误"));
                if (Stock.Revision == Run->Revision) return false;
                if (Stock.Quantity(Wood) != Run->Initial+1 || Stock.Revision != Run->Revision+1)
                    return Fail(TEXT("发放数量错误"));
                Service->ServerApply(Batch);
                ++Run->Step;
                return false;
            case 2:
                if (!Last.bReplay) return false;
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("未返回原回执"));
                Batch.Argument = 2.;
                Service->ServerApply(Batch);
                ++Run->Step;
                return false;
            case 3:
                if (Last.bReplay) return false;
                if (Last.Status != TEXT("Invalid")) return Fail(TEXT("同号改参应被拒绝"));
                return Next(TEXT("GiveWood"),1.,Batch.Life+1);
            case 4:
                if (Last.Status != TEXT("TargetGone")) return Fail(TEXT("错误代次未拒绝"));
                return Next(TEXT("Unknown"),0.,Pawn->Actions().Life());
            case 5:
                if (Last.Status != TEXT("Invalid")) return Fail(TEXT("未知命令未拒绝"));
                return Next(TEXT("Invincible"),1.,Batch.Life);
            case 6:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("未开启临时效果"));
                return Next(TEXT("Invincible"),0.,Batch.Life);
            case 7:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("未恢复临时效果"));
                return Next(TEXT("Invincible"),0.,Batch.Life);
            case 8:
                if (Last.Status != TEXT("Unchanged") || Stock.Quantity(Wood) != Run->Initial+1 ||
                    Stock.Revision != Run->Revision+1) return Fail(TEXT("重复结算或恢复不完整"));
                return Next(TEXT("GiveWood"),-1.,Batch.Life);
            case 9:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("回收材料失败"));
                if (Stock.Revision == Run->Revision+1) return false;
                if (Stock.Revision != Run->Revision+2 || Stock.Quantity(Wood) != Run->Initial)
                    return Fail(TEXT("回收后库存未恢复"));
                if (Pawn->DebugSprint() != 0.f) return Fail(TEXT("起始快跑应继承公共速度"));
                return Next(TEXT("SprintSpeed"),825.5,Batch.Life);
            case 10:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("快跑覆盖未提交"));
                if (Pawn->DebugSprint() != 825.5f) return false;
                if (SprintLimit() != 825.5f) return Fail(TEXT("预测限速未采用个人覆盖"));
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                    if (Other != Pawn && Other->DebugSprint() != 0.f) return Fail(TEXT("快跑覆盖污染其他角色"));
                return Next(TEXT("SprintSpeed"),4001.,Batch.Life);
            case 11:
                if (Last.Status != TEXT("Invalid") || Pawn->DebugSprint() != 825.5f)
                    return Fail(TEXT("越界快跑未拒绝或污染原值"));
                return Next(TEXT("SprintSpeed"),0.,Batch.Life);
            case 12:
            {
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("快跑覆盖未清除"));
                if (Pawn->DebugSprint() != 0.f) return false;
                if (SprintLimit() != 700.f) return Fail(TEXT("预测限速未恢复公共规则"));
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                // 从真实地表预览提交一块独立地基，用它验证限定目标的拆除和重放。
                Run->Start = Pawn->GetActorLocation();
                const auto Up = Pawn->GetActorUpVector();
                for (const double Distance : {440.,500.,380.,560.})
                for (int I = 0; I < 12; ++I)
                {
                    const auto Side = Pawn->GetActorForwardVector().RotateAngleAxis(I*30.,Up);
                    const auto Eye = Run->Start + Side*Distance + Up*200.;
                    FGHBuildRequest Request;
                    FPiece Plan;
                    if (Pawn->PreviewBuild(Eye,-Up,EPart::Foundation,0,Plan,Request,false,2) != EPlacement::Ready)
                        continue;
                    Run->Build = Pawn->SubmitBuild(Request);
                    if (!Run->Build) return Fail(TEXT("地基请求未提交"));
                    ++Run->Step;
                    return false;
                }
                return Fail(TEXT("找不到独立地基位置"));
            }
            case 13:
            {
                const auto& Reply = Pawn->GetBuildReply();
                if (Reply.Operation != Run->Build) return false;
                if (Reply.Result != EPlacement::Ready || !Reply.PieceId) return Fail(TEXT("地基未建成"));
                if (State->GetBuildRevision() < Reply.Revision) return false;
                Run->Piece = Reply.PieceId;
                return Next(TEXT("Dismantle"),Run->Piece,Batch.Life);
            }
            case 14:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (State->GetBuildRevision() <= Pawn->GetBuildReply().Revision) return false;
                Service->ServerApply(Batch);
                ++Run->Step;
                return false;
            case 15:
                if (!Last.bReplay) return false;
                if (Last.Status != TEXT("Applied") || State->GetBuildRevision()!=Pawn->GetBuildReply().Revision+1 ||
                    State->GetHomePieces().ContainsByPredicate([&](const FPiece& Piece){
                        return Piece.Id == Run->Piece && Piece.Fixed();
                    })) return Fail(TEXT("拆除未生效或被重复执行"));
                return Act(EGHAction::Open);
            case 16:
                if (!IsValid(Camp)) return false;
                return Next(TEXT("SpawnBeast"),0.,Batch.Life);
            case 17:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (!IsValid(Beast) || !Beast->Encounter()) return false;
                Run->Encounter = Beast->Encounter();
                return Next(TEXT("RefreshBeast"),0.,Batch.Life);
            case 18:
                if (Last.Status != TEXT("Invalid")) return Fail(TEXT("存活训练兽不应允许刷新"));
                return Act(EGHAction::MultiHit);
            case 19:
                if (!IsValid(Beast) || Beast->Health()!=80 || !Beast->Counterattacks() || Pawn->Health()>=100)
                    return false;
                return Next(TEXT("Heal"),0.,Batch.Life);
            case 20:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (Pawn->Health()!=100 || Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                return Act(EGHAction::MultiHit);
            case 21:
                if (!IsValid(Beast) || Beast->Health()!=40 || Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                return Act(EGHAction::MultiHit);
            case 22:
                if (!IsValid(Beast) || Beast->Phase()!=EGHBeastPhase::Down || Beast->Health()) return false;
                return Next(TEXT("RefreshBeast"),0.,Batch.Life);
            case 23:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (!IsValid(Beast) || Beast->Health()!=120 || Beast->Phase()==EGHBeastPhase::Down ||
                    Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                if (Beast->Encounter()!=Run->Encounter+1) return Fail(TEXT("未恰好刷新一次训练兽"));
                return Next(TEXT("Teleport"),0.,Batch.Life);
            case 24:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (FVector::Dist(Pawn->GetActorLocation(),Run->Start)>600.)
                    return Fail(TEXT("本人未回到安全落点附近"));
                break;
            default: return Fail(TEXT("未知阶段"));
            }
        }
        UE_LOG(LogTemp,Display,TEXT("NetworkDebugCommands OK writer=%d revision=%d wood=%d"),
            bWriter,Stock.Revision,Stock.Quantity(Wood));
        return true;
    }));
    return true;
}
#endif
