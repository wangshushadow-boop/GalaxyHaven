#include "Debug/GHDebug.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHConstruction.h"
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
        FGHPartSpec Cube;
        bool bCampRequested = false, bCrafted = false;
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
        if (!Pawn || !Pawn->CanSendInput() || !Pawn->GetPlayerState() || !Service || !Service->SessionId() ||
            !Bag || !Bag->GetSnapshot().Revision) return false;
        const bool bWriter = Service->CanWrite();
        FString Instance;
        FParse::Value(FCommandLine::Get(),TEXT("GHDebugInstance="),Instance);
        if (bWriter != (Instance==TEXT("Client1"))) return Fail(TEXT("授权身份不符"));
        const auto& Stock = Bag->GetSnapshot();
        const auto& Last = Service->Last();
        auto& Batch = Run->Batch;
        if (!Run->Step)
        {
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy && Other->GetPlayerState())
                {
                    Peer = Other;
                    break;
                }
            if (!Peer) return false;
            if (Peer->ControlId()) return Fail(TEXT("控制代次不应复制给旁观者"));
            const auto& Selection = Service->Inspected();
            if (Selection.Source.Get()!=Peer) Service->Inspect(*Peer);
            if (bWriter && !Selection.Control) return false;
            if (bWriter != (Selection.Control!=0) || Selection.Life!=Peer->Actions().Life())
                return Fail(TEXT("远端调试目标快照授权错误"));
            Run->Initial = Stock.Quantity(Wood);
            Run->Revision = Stock.Revision;
            Batch.Session = Service->SessionId();
            Batch.Target = Pawn->GetPlayerState()->GetPlayerId();
            Batch.Actor.Capture(*Pawn);
            Batch.Command = TEXT("GiveWood");
            Batch.Argument = 1.;
            Batch.Request = Service->Command(Batch.Command,Batch.Target,Batch.Actor,Batch.Argument);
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
            if (!State || !State->Planet().Structures().IsReady() || !Journal) return false;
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
            const auto Next = [&](const TCHAR* Name, double Argument)
            {
                Batch.Command = Name;
                Batch.Argument = Argument;
                Batch.Request = Service->Command(Name,Batch.Target,Batch.Actor,Argument);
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
                ++Batch.Actor.Life;
                return Next(TEXT("GiveWood"),1.);
            case 4:
                if (Last.Status != TEXT("TargetGone")) return Fail(TEXT("错误代次未拒绝"));
                --Batch.Actor.Life;
                return Next(TEXT("Unknown"),0.);
            case 5:
                if (Last.Status != TEXT("Invalid")) return Fail(TEXT("未知命令未拒绝"));
                return Next(TEXT("Invincible"),1.);
            case 6:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("未开启临时效果"));
                return Next(TEXT("Invincible"),0.);
            case 7:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("未恢复临时效果"));
                return Next(TEXT("Invincible"),0.);
            case 8:
                if (Last.Status != TEXT("Unchanged") || Stock.Quantity(Wood) != Run->Initial+1 ||
                    Stock.Revision != Run->Revision+1) return Fail(TEXT("重复结算或恢复不完整"));
                return Next(TEXT("GiveWood"),-1.);
            case 9:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("回收材料失败"));
                if (Stock.Revision == Run->Revision+1) return false;
                if (Stock.Revision != Run->Revision+2 || Stock.Quantity(Wood) != Run->Initial)
                    return Fail(TEXT("回收后库存未恢复"));
                if (Pawn->DebugSprint() != 0.f) return Fail(TEXT("起始快跑应继承公共速度"));
                return Next(TEXT("SprintSpeed"),825.5);
            case 10:
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("快跑覆盖未提交"));
                if (Pawn->DebugSprint() != 825.5f) return false;
                if (SprintLimit() != 825.5f) return Fail(TEXT("预测限速未采用个人覆盖"));
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                    if (Other != Pawn && Other->DebugSprint() != 0.f) return Fail(TEXT("快跑覆盖污染其他角色"));
                return Next(TEXT("SprintSpeed"),4001.);
            case 11:
                if (Last.Status != TEXT("Invalid") || Pawn->DebugSprint() != 825.5f)
                    return Fail(TEXT("越界快跑未拒绝或污染原值"));
                return Next(TEXT("SprintSpeed"),0.);
            case 12:
            {
                if (Last.Status != TEXT("Applied")) return Fail(TEXT("快跑覆盖未清除"));
                if (Pawn->DebugSprint() != 0.f) return false;
                if (SprintLimit() != 700.f) return Fail(TEXT("预测限速未恢复公共规则"));
                if (!Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (!Run->bCampRequested)
                {
                    Run->Journey = Journal->Send(EGHAction::Open);
                    Run->bCampRequested = true;
                    return Run->Journey ? false : Fail(TEXT("无法打开营地"));
                }
                if (!IsValid(Camp)) return false;
                if (!Run->bCrafted)
                {
                    Run->Journey = Journal->SendStockCraft(1,EGHShape::Cube,1);
                    Run->bCrafted = true;
                    return Run->Journey ? false : Fail(TEXT("无法加工木方"));
                }
                if (Stock.Revision < Run->Revision+3) return false;
                if (Stock.Quantity(Wood) != Run->Initial-1 || Stock.StockCount(1,EGHShape::Cube) != 1)
                    return Fail(TEXT("加工未扣除一份木材或方材未入库"));
                Run->Cube.Shape = EGHShape::Cube;
                Run->Cube.Material = 1;
                Run->Start = Pawn->GetActorLocation();
                const auto Up = Pawn->GetActorUpVector();
                for (const double Distance : {440.,500.,380.,560.})
                for (int I = 0; I < 12; ++I)
                {
                    const auto Side = Pawn->GetActorForwardVector().RotateAngleAxis(I*30.,Up);
                    const auto Eye = Run->Start + Side*Distance + Up*200.;
                    FGHBuildRequest Intent, Request;
                    Intent.Eye = Eye;
                    Intent.Aim = -Up;
                    Intent.Spec = Run->Cube;
                    FConstructionPlan Plan;
                    if (Pawn->Construction()->PreviewStock(Intent,Plan,Request) != EPlacement::Ready || Plan.Added.Num() != 1) continue;
                    const auto& Cube = Plan.Added[0];
                    if (!Cube.GroundModule() || Cube.Spec.Shape != Run->Cube.Shape || Cube.Spec.Material != 1 ||
                        Module::SpanCm(Cube.Spec) != 20. || !Cube.Contacts)
                        continue;
                    Run->Build = Pawn->Construction()->SubmitBuild(Request);
                    if (!Run->Build) return Fail(TEXT("木方请求未提交"));
                    ++Run->Step;
                    return false;
                }
                return Fail(TEXT("找不到木方可独立接地的位置"));
            }
            case 13:
            {
                const auto& Reply = Pawn->Construction()->GetBuildReply();
                if (Reply.Operation != Run->Build) return false;
                if (Reply.Result != EPlacement::Ready || !Reply.PieceId || Reply.Action != EGHBuildAction::Place ||
                    Reply.bReplay || Reply.InventoryRevision != Run->Revision+4) return Fail(TEXT("木方施工回执错误"));
                if (State->Planet().Structures().Revision() < Reply.Revision || Stock.Revision < Reply.InventoryRevision) return false;
                Run->Piece = Reply.PieceId;
                const auto* Placed = State->Planet().Structures().Pieces().FindByPredicate([&](const FPiece& P){ return P.Id == Run->Piece; });
                if (!Placed || !Placed->Fixed() || !Placed->GroundModule() || Placed->Spec.Shape != Run->Cube.Shape || Placed->Spec.Material != 1 || Module::SpanCm(Placed->Spec) != 20. ||
                    !Placed->Body.IsValid() || Stock.Revision != Reply.InventoryRevision ||
                    Stock.StockCount(1,EGHShape::Cube) || Stock.Quantity(Wood) != Run->Initial-1)
                    return Fail(TEXT("普通件落地、碰撞或木材扣费错误"));
                const auto Eye = Pawn->GetActorLocation() + Pawn->GetActorUpVector()*50.;
                FPiece Hit;
                FGHBuildRequest Probe;
                if (Pawn->Construction()->PreviewDismantle(Eye,(Placed->Pose().GetLocation()-Eye).GetSafeNormal(),Hit,Probe) != EPlacement::Ready ||
                    Hit.Id != Run->Piece || Hit.GroupId) return Fail(TEXT("未从角色视线命中待拆单件"));
                return Next(TEXT("Dismantle"),Run->Piece);
            }
            case 14:
                if (Last.Status != TEXT("Applied") || Last.bReplay) return Fail(*Last.Detail);
                if (State->Planet().Structures().Revision() <= Pawn->Construction()->GetBuildReply().Revision) return false;
                Service->ServerApply(Batch);
                ++Run->Step;
                return false;
            case 15:
                if (!Last.bReplay || Stock.Revision < Run->Revision+5) return false;
                if (Last.Status != TEXT("Applied") || State->Planet().Structures().Revision()!=Pawn->Construction()->GetBuildReply().Revision+1 ||
                    Stock.Revision != Run->Revision+5 || Stock.Quantity(Wood) != Run->Initial ||
                    Stock.StockCount(1,EGHShape::Cube) ||
                    !State->Planet().Structures().Pieces().ContainsByPredicate([&](const FPiece& Piece){
                        return Piece.Id == Run->Piece && Piece.bRemoved && !Piece.Body.IsValid() && !Piece.GroupId;
                    })) return Fail(TEXT("拆除未生效、重复执行或返还原料不符"));
                return Act(EGHAction::Open);
            case 16:
                if (!IsValid(Camp)) return false;
                return Next(TEXT("SpawnBeast"),0.);
            case 17:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (!IsValid(Beast) || !Beast->Encounter()) return false;
                Run->Encounter = Beast->Encounter();
                return Next(TEXT("RefreshBeast"),0.);
            case 18:
                if (Last.Status != TEXT("Invalid")) return Fail(TEXT("存活训练兽不应允许刷新"));
                return Act(EGHAction::MultiHit);
            case 19:
                if (!IsValid(Beast) || Beast->Health()!=80 || !Beast->Counterattacks() || Pawn->Health()>=100)
                    return false;
                return Next(TEXT("Heal"),0.);
            case 20:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (Pawn->Health()!=100 || Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                return Act(EGHAction::MultiHit);
            case 21:
                if (!IsValid(Beast) || Beast->Health()!=40 || Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                return Act(EGHAction::MultiHit);
            case 22:
                if (!IsValid(Beast) || Beast->Phase()!=EGHBeastPhase::Down || Beast->Health()) return false;
                return Next(TEXT("RefreshBeast"),0.);
            case 23:
                if (Last.Status != TEXT("Applied")) return Fail(*Last.Detail);
                if (!IsValid(Beast) || Beast->Health()!=120 || Beast->Phase()==EGHBeastPhase::Down ||
                    Pawn->Actions().Current()!=EGHMotion::Idle) return false;
                if (Beast->Encounter()!=Run->Encounter+1) return Fail(TEXT("未恰好刷新一次训练兽"));
                return Next(TEXT("Teleport"),0.);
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
