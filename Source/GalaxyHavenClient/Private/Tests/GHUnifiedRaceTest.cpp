#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlueprintComponent.h"
#include "Building/GHConstruction.h"
#include "Building/GHPartShape.h"
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHUnifiedRaceTest,"GalaxyHaven.Network.UnifiedRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHUnifiedRaceTest::RunTest(const FString&)
{
    using namespace GH::Building;
    enum class EStage { Start, Base, Category, Layout, Preview, Armed, Race, Stale, Repeat, Tamper, Query, InventoryMismatch, HitMismatch, Range,
        Window, Boundary, Expired, Verify };
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Stable = 0.;
        EStage Stage = EStage::Start;
        FGHBuildRequest Race, NextPlacement;
        FGHInventorySnapshot Before, Settled;
        int32 Operation = 0, FirstOperation = 0, Baseline = 0, Wood = 0;
        bool bWon = false;
        TWeakObjectPtr<UGHBuildingBox> BaseBody, CubeBody;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->Planet().Structures().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason, int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkUnifiedRace %s 阶段=%d 操作=%d 版本=%d 代号=%d"),
                Reason,int32(Run->Stage),Run->Operation,Rev,Code));
            return true;
        };
        if (Now-Run->Start > 80.) return Fail(TEXT("超时"));
        if (Rev > 2) return Fail(TEXT("发生第三笔施工"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Library = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
        if (!State || !State->Planet().Structures().IsReady() || !State->Planet().Scene() || !State->Planet().Scene()->IsReady() ||
            !Pawn || !Pawn->GetPlayerState() || World->GetNetMode() != NM_Client || !Library ||
            !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        const auto& Stock = Bag->GetSnapshot();
        const auto& Parts = State->Planet().Structures().Pieces();
        const auto& Reply = Pawn->Construction().GetBuildReply();
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Peer = P;
        if (!Peer || !Peer->GetPlayerState() || Peer->GetPlayerState()->GetPlayerId() == Player) return false;
        const bool bFirst = Player < Peer->GetPlayerState()->GetPlayerId();
        FConstructionPlan Plan;
        const auto PreviewCube = [&](FVector Eye, FVector Aim, FGHBuildRequest& Request)
        {
            FGHBuildRequest Intent;
            Intent.Eye = Eye;
            Intent.Aim = Aim;
            Intent.Spec.Shape = EGHShape::Cube;
            Intent.Spec.Material = 1;
            return Pawn->Construction().PreviewStock(Intent,Plan,Request);
        };
        if (Run->Stage == EStage::Start)
        {
            if (Rev || !Parts.IsEmpty()) return Fail(TEXT("测试需要空场景"));
            const double Radius = Pawn->Construction().GetBuildArea().RadiusCm;
            if (Radius != 1200.) return Fail(TEXT("未收到争建用例的专服施工半径"),int32(Radius));
            Run->Wood = Stock.StockCount(1,EGHShape::Cube);
            Run->Baseline = Stock.Revision;
            Run->Stage = EStage::Base;
        }
        if (Run->Stage == EStage::Category || Run->Stage == EStage::Layout)
        {
            if (Reply.Operation != Run->Operation) return false;
            if (Reply.Result != EPlacement::Invalid || Reply.bReplay || Reply.PieceId || Reply.Revision || Rev ||
                !Parts.IsEmpty() || Reply.InventoryRevision != Stock.Revision ||
                !FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Run->Before,&Stock,0))
                return Fail(TEXT("专服未拒绝带有效报价的退役入口或改变了库存"));
            if (Run->Stage == EStage::Category)
            {
                auto Forged = Run->NextPlacement;
                Forged.Pattern = EGHBuildPattern(255);
                Run->Operation = Pawn->Construction().SubmitBuild(Forged);
                Run->Stage = EStage::Layout;
                return false;
            }
            UE_LOG(LogTemp,Display,TEXT("NetworkUnifiedRace rejected category=1 layout=1 rev=0 unchanged=1"));
            Run->Operation = Pawn->Construction().SubmitBuild(Run->NextPlacement);
            Run->Stage = EStage::Base;
            return Run->Operation ? false : Fail(TEXT("基准方材未发送"));
        }
        if (Run->Stage == EStage::Base)
        {
            if (!bFirst && !Rev)
            {
                if (Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Hands().EquipEntry(GH::Pack::EEntry::Tunnel);
                return false;
            }
            if (bFirst && !Run->Operation)
            {
                if (Peer->HeldItem() != EGHHeldItem::Drill) return false;
                const FVector Mid = (Pawn->GetActorLocation()+Peer->GetActorLocation())*.5;
                const FVector Up = State->Planet().Frame().UpAt(Mid);
                const FVector Across = Up.Cross(Peer->GetActorLocation()-Pawn->GetActorLocation()).GetSafeNormal();
                for (double Angle : {0.,180.,-30.,30.,-60.,60.})
                for (double Range : {300.,400.,500.,560.,600.})
                {
                    FGHBuildRequest Request;
                    const auto Eye = Mid+Across.RotateAngleAxis(Angle,Up)*Range+Up*200.;
                    if (PreviewCube(Eye,-Up,Request) != EPlacement::Ready || Plan.Added.Num() != 1 || !Plan.Added[0].GroundModule()) continue;
                    if (Plan.Added[0].Floor.InverseTransformPosition(Peer->GetActorLocation()+Up*50.).Z < 90.) continue;
                    Run->NextPlacement = Request;
                    Run->Before = Stock;
                    Request.Kind = uint8(EPart::None);
                    Run->Operation = Pawn->Construction().SubmitBuild(Request);
                    Run->Stage = EStage::Category;
                    return Run->Operation ? false : Fail(TEXT("类别反例未发送"));
                }
                return Fail(TEXT("无可用落地点"));
            }
            if (!Rev || (bFirst && Reply.Operation != Run->Operation)) return false;
            if (bFirst && (Reply.Result != EPlacement::Ready || Reply.PieceId != 1 || Reply.Revision != 1 || Reply.bReplay))
                return Fail(TEXT("基准方材回执异常"),int32(Reply.Result));
            if (Stock.Revision < Run->Baseline + int32(bFirst)) return false;
            if (Rev != 1 || Parts.Num() != 1 || Parts[0].Id != 1 || !Parts[0].GroundModule() ||
                Parts[0].Spec.Shape != EGHShape::Cube || !NetworkChecks::StaticScene(*State,1) ||
                Stock.Revision != Run->Baseline + int32(bFirst) ||
                Stock.StockCount(1,EGHShape::Cube) != Run->Wood-int32(bFirst)) return Fail(TEXT("基准方材或扣料不符"));
            Run->BaseBody = Parts[0].Body;
            Run->Before = Stock;
            Run->Stage = EStage::Preview;
        }
        // 双方都须先拿到同版真实预览。装备动作只用来相互通知已锁定，之后不再刷新请求。
        const auto Signal = bFirst ? GH::Pack::EEntry::Tunnel : GH::Pack::EEntry::Empty;
        const auto Finished = bFirst ? GH::Pack::EEntry::Empty : GH::Pack::EEntry::Tunnel;
        if (Run->Stage == EStage::Preview)
        {
            const auto& Floor = Parts[0].Floor;
            const auto Status = PreviewCube(Floor.TransformPosition(FVector(0,0,220)),
                -Floor.GetUnitAxis(EAxis::Z),Run->Race);
            if (Status != EPlacement::Ready || Run->Race.Revision != 1 || Run->Race.InventoryRevision != Stock.Revision ||
                Plan.Added.Num() != 1 || Plan.Added[0].HostId != 1 || Plan.Added[0].LocalCm != FIntVector(0,0,30))
                return Fail(TEXT("未锁定基准方材正中"),int32(Status));
            if (!bFirst) State->Planet().Structures().SkipNextBuildDeltaForTest();
            Run->Stage = EStage::Armed;
        }
        if (Run->Stage == EStage::Armed)
        {
            if (Pawn->Hands().HeldEntry() != uint8(Signal)) Pawn->Hands().EquipEntry(Signal);
            if (Pawn->Hands().HeldEntry() != uint8(Signal) || Peer->Hands().HeldEntry() != uint8(Finished))
                return false;
            Run->Operation = Pawn->Construction().SubmitBuild(Run->Race);
            if (!Run->Operation) return Fail(TEXT("竞建请求未发送"));
            Run->Stage = EStage::Race;
            return false;
        }
        if (Reply.Operation != Run->Operation) return false;
        if (Run->Stage == EStage::Race)
        {
            if (Reply.bReplay || (Reply.Result != EPlacement::Ready && Reply.Result != EPlacement::Stale))
                return Fail(TEXT("竞建回执异常"),int32(Reply.Result));
            Run->bWon = Reply.Result == EPlacement::Ready;
        }
        if (Rev < 2 || Stock.Revision < Run->Before.Revision + int32(Run->bWon)) return false;
        const int32 Id = Run->bWon ? 2 : 0;
        const EPlacement Result = Run->bWon ? EPlacement::Ready : EPlacement::Stale;
        // 已淘汰号与查不到历史回执一样，不声称掌握原操作的库存版本。
        const bool bExpired = Run->bWon && (Run->Stage == EStage::Expired || Run->Stage == EStage::Verify);
        if (Reply.Revision != 2 || Reply.Action != EGHBuildAction::Place ||
            Reply.InventoryRevision != (bExpired ? 0 : Stock.Revision)) return Fail(TEXT("服务端版本或库存回执不一致"));
        if (Parts.Num() != 2 || Parts[0].Body != Run->BaseBody || Parts[1].Id != 2 ||
            Parts[1].Kind != EPart::Module || Parts[1].Spec != Run->Race.Spec || Parts[1].LocalCm != Run->Race.LocalCm ||
            Parts[1].HostId != 1 || Parts[1].SupportCount() != 1 || !Parts[0].Supports(Parts[1]) ||
            !NetworkChecks::StaticScene(*State,2)) return Fail(TEXT("双方应只看见一件新增实体和一条接面"));
        for (const auto& P : Parts)
            if (!P.Fixed() || P.ModuleDamage || P.Drill.Edited() || !P.BrokenSupports.IsEmpty() || !P.BrokenFaces.IsEmpty() ||
                !P.AssemblyPath.IsEmpty() || P.Rotation || P.FloorId != 1 || !P.Floor.Equals(Parts[0].Floor,.01))
                return Fail(TEXT("拒绝或重放改变已有件的姿态、归属或战损"),P.Id);
        for (auto* Group : TActorRange<AGHBuildingDebris>(World))
            if (Group->IsActiveGroup()) return Fail(TEXT("拒绝或重放产生了残件"));
        if (Stock.Revision != Run->Before.Revision + int32(Run->bWon) || Stock.Chest != Run->Before.Chest ||
            !FGHBagLayout::StaticStruct()->CompareScriptStruct(&Stock.Layout,&Run->Before.Layout,0) ||
            Stock.Stock.Num()!=Run->Before.Stock.Num()) return Fail(TEXT("拒绝或重放改变库存版本"));
        for (int32 I = 0; I < Stock.Stock.Num(); ++I)
        {
            const int32 Cost = int32(Run->bWon && I == GH::Stock::Index(1,EGHShape::Cube));
            if (Stock.Stock[I] != Run->Before.Stock[I]-Cost) return Fail(TEXT("扣料不精确"),I);
        }
        if (Run->Stage == EStage::Race)
        {
            if (Reply.PieceId != Id || State->Planet().Structures().GetBuildRecoveryCount() != int32(!bFirst))
                return Fail(TEXT("竞建编号或快照恢复次数不符"));
            Run->CubeBody = Parts[1].Body;
            if (!bFirst && !State->Planet().Structures().ReplaySkippedBuildDeltaForTest()) return Fail(TEXT("恢复后迟到增量未被忽略"));
            // 先发旧版本的新请求，再重放原操作号。此时旧号与最新操作号确实不同。
            Run->Settled = Stock;
            Run->FirstOperation = Run->Operation;
            Run->Operation = Pawn->Construction().SubmitBuild(Run->Race);
            if (Run->Operation != Run->FirstOperation+1) return Fail(TEXT("旧版请求未使用新操作号"));
            Run->Stage = EStage::Stale;
            return false;
        }
        if (Parts[1].Body != Run->CubeBody || State->Planet().Structures().GetBuildRecoveryCount() != int32(!bFirst) ||
            !FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Run->Settled,&Stock,0))
            return Fail(TEXT("拒绝或重放改变碰撞体、同步次数或背包明细"));
        if (Run->Stage == EStage::Stale)
        {
            if (Reply.bReplay || Reply.Result != EPlacement::Stale || Reply.PieceId)
                return Fail(TEXT("新号旧版未明确拒绝"));
            Run->Operation = Run->FirstOperation;
            Pawn->Construction().ServerBuild(FGHActionEpoch(*Pawn), Run->Race,Run->Operation);
            Run->Stage = EStage::Repeat;
            return false;
        }
        if (Run->Stage == EStage::Repeat)
        {
            if (!Reply.bReplay) return false;
            if (Reply.Result != Result || Reply.PieceId != Id) return Fail(TEXT("原号重放丢失首次裁决"));
            auto Forged = Run->Race;
            Forged.Grip.bManual = true;
            Pawn->Construction().ServerBuild(FGHActionEpoch(*Pawn), Forged,Run->Operation);
            Run->Stage = EStage::Tamper;
            return false;
        }
        if (Run->Stage == EStage::Tamper)
        {
            if (Reply.Result == Result) return false;
            if (!Reply.bReplay || Reply.Result != EPlacement::Invalid || Reply.PieceId)
                return Fail(TEXT("同号改内容未明确拒绝"));
            Pawn->Construction().ServerQueryBuild(FGHActionEpoch(*Pawn), Run->Operation);
            Run->Stage = EStage::Query;
            return false;
        }
        if (Run->Stage == EStage::Query)
        {
            if (Reply.Result == EPlacement::Invalid) return false;
            if (!Reply.bReplay || Reply.Result != Result || Reply.PieceId != Id)
                return Fail(TEXT("篡改污染原回执"));
            // 完全合法的预览只篡改库存版本。不得按专服当前库存静默成交。
            const auto& Floor = Parts[0].Floor;
            FGHBuildRequest Request;
            const auto Status = PreviewCube(Floor.TransformPosition(FVector(0,0,220)),
                -Floor.GetUnitAxis(EAxis::Z),Request);
            if (Status!=EPlacement::Ready || Request.Revision!=2 || Request.TargetId!=2)
                return Fail(TEXT("无法准备库存版本反例"),int32(Status));
            ++Request.InventoryRevision;
            Run->Operation = Pawn->Construction().SubmitBuild(Request);
            if (!Run->Operation) return Fail(TEXT("库存版本不符意图未发送"));
            Run->Stage = EStage::InventoryMismatch;
            return false;
        }
        if (Run->Stage == EStage::InventoryMismatch || Run->Stage == EStage::HitMismatch)
        {
            if (Reply.bReplay || Reply.Result != EPlacement::Stale || Reply.PieceId)
                return Fail(TEXT("专服未拒绝库存版本或命中点不符的意图"),int32(Reply.Result));
            const auto Up = Pawn->GetActorUpVector();
            FGHBuildRequest Request;
            if (Run->Stage == EStage::InventoryMismatch)
            {
                const auto& Floor = Parts[0].Floor;
                const auto Side = Floor.InverseTransformPosition(Pawn->GetActorLocation()).GetSafeNormal2D();
                const auto Status = PreviewCube(Floor.TransformPosition(FVector(0,0,30)-Side*60.),
                    Floor.TransformVectorNoScale(Side),Request);
                if (Status != EPlacement::Ready || Request.TargetId != 2)
                    return Fail(TEXT("鼠标命中方块背面时应允许施工"),int32(Status));
                Request.Hit += Up * 10.;
                Run->Stage = EStage::HitMismatch;
            }
            else
            {
                // 施工范围按实际落点判断。用同一机位先垂直命中界内地面，再斜射到界外。
                const auto Area = Pawn->Construction().GetBuildArea();
                bool bFound = false;
                for (double Angle : {0.,90.,180.,270.})
                {
                    const auto Forward = Pawn->GetActorForwardVector().RotateAngleAxis(Angle,Up);
                    const auto Eye = Area.Center+(Forward+Up)*(.6*Area.RadiusCm);
                    if (!Area.Contains(Eye) || PreviewCube(Eye,-Up,Request) != EPlacement::Ready ||
                        Plan.Added.Num() != 1 || !Plan.Added[0].GroundModule() || !Area.Contains(Request.Hit)) continue;
                    if (PreviewCube(Eye,(Forward-Up).GetSafeNormal(),Request) != EPlacement::TooFar ||
                        Request.TargetId || Area.Contains(Request.Hit)) continue;
                    bFound = true;
                    break;
                }
                if (!bFound) return Fail(TEXT("未取得同一机位的界内外地面预览"));
                Run->Stage = EStage::Range;
            }
            Run->Operation = Pawn->Construction().SubmitBuild(Request);
            if (!Run->Operation) return Fail(TEXT("异常施工意图未送达服务端"));
            return false;
        }
        const auto SubmitOldVersion = [&]()
        {
            auto Old = Run->NextPlacement;
            Old.Revision = Run->Race.Revision;
            return Pawn->Construction().SubmitBuild(Old);
        };
        if (Run->Stage == EStage::Range)
        {
            if (Reply.bReplay || Reply.Result != EPlacement::TooFar || Reply.PieceId)
                return Fail(TEXT("服务端未拒绝越距施工"),int32(Reply.Result));
            if (Run->bWon)
            {
                // 赢家取得当前确实可成交的第三件，再只改版本号，锁定一笔必拒的请求。
                const auto& Floor = Parts[0].Floor;
                const auto Status = PreviewCube(Floor.TransformPosition(FVector(0,0,220)),
                    -Floor.GetUnitAxis(EAxis::Z),Run->NextPlacement);
                if (Status != EPlacement::Ready || Plan.Added.Num() != 1 || Plan.Added[0].HostId != 2 || Plan.Added[0].LocalCm != FIntVector(0,0,50) ||
                    Run->NextPlacement.TargetId != 2 || Run->NextPlacement.Revision != Rev ||
                    Run->NextPlacement.InventoryRevision != Stock.Revision)
                    return Fail(TEXT("未取得可成交的第三件预览"),int32(Status));
                Run->Operation = SubmitOldVersion();
                if (!Run->Operation) return Fail(TEXT("旧版请求未发送"));
                Run->Stage = EStage::Window;
                return false;
            }
            Run->Stage = EStage::Verify;
        }
        if (Run->Stage == EStage::Window)
        {
            if (Reply.bReplay || Reply.Result != EPlacement::Stale || Reply.PieceId)
                return Fail(TEXT("推进回执窗口时旧版本未被拒绝"),int32(Reply.Result));
            const int32 Distance = Run->Operation-Run->FirstOperation;
            if (Distance < 63)
            {
                // 分小批发送，等待每批最后一号。竞建后已裁决的请求也占用窗口。
                for (int32 I = 0; I < FMath::Min(8,63-Distance); ++I)
                {
                    const int32 Next = SubmitOldVersion();
                    if (Next != Run->Operation+1) return Fail(TEXT("操作号不连续"),Next);
                    Run->Operation = Next;
                }
                return false;
            }
            Run->Operation = Run->FirstOperation;
            if (Distance == 63)
            {
                Pawn->Construction().ServerQueryBuild(FGHActionEpoch(*Pawn), Run->Operation);
                Run->Stage = EStage::Boundary;
            }
            else
            {
                if (Distance != 64) return Fail(TEXT("未命中回执过期边界"),Distance);
                Pawn->Construction().ServerBuild(FGHActionEpoch(*Pawn), Run->NextPlacement,Run->Operation);
                Run->Stage = EStage::Expired;
            }
            return false;
        }
        if (Run->Stage == EStage::Boundary)
        {
            if (!Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.PieceId != 2)
                return Fail(TEXT("第 64 条回执仍应保留赢家原结果"));
            Run->Operation = SubmitOldVersion();
            if (Run->Operation != Run->FirstOperation+64) return Fail(TEXT("查回执误耗操作号"));
            Run->Stage = EStage::Window;
            return false;
        }
        if (Run->Stage == EStage::Expired)
        {
            if (!Reply.bReplay || Reply.Result != EPlacement::Stale || Reply.PieceId)
                return Fail(TEXT("淘汰的赢家号不应执行有效新请求"),int32(Reply.Result));
            UE_LOG(LogTemp,Display,TEXT("NetworkUnifiedRace expired player=%d op=%d retained=63 evicted=64 revision=%d"),
                Player,Run->Operation,Rev);
            Run->Stage = EStage::Verify;
        }
        // 败方保持在线，直到对端也实际完成回执淘汰和有效意图重发。双方沿用起步的装备信号。
        if (!Run->Stable)
        {
            if (Pawn->Hands().HeldEntry() != uint8(Finished)) Pawn->Hands().EquipEntry(Finished);
            if (Pawn->Hands().HeldEntry() != uint8(Finished) || Peer->Hands().HeldEntry() != uint8(Signal)) return false;
            Run->Stable = Now;
        }
        if (Now-Run->Stable < 2.) return false;
        UE_LOG(LogTemp,Display,TEXT("NetworkUnifiedRace OK player=%d first=%d won=%d revision=2 parts=2 cubes=%d replay=1 tamper=1 stale=1 recovered=%d inventory_stale=1 hit_stale=1 range=1"),
            Player,int32(bFirst),int32(Run->bWon),Run->Before.StockCount(1,EGHShape::Cube)-Stock.StockCount(1,EGHShape::Cube),
            State->Planet().Structures().GetBuildRecoveryCount());
        return true;
    }));
    return true;
}
#endif
