#include "Building/GHBlueprintComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Building/GHBlockTypes.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyRecoveryTest,"GalaxyHaven.Network.AssemblyRecovery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyRecoveryTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0., Done = 0.;
        double Sent = 0., PreviewUs = 0., UploadStart = 0.;
        int32 Pending = 0, Expected = 0, Checked = INDEX_NONE, Registration = 0;
        int32 Wood = 0, Stone = 0, InventoryVersion = 0, Bytes = 0;
        FBlueprintDesign Design;
        FGuid Site;
        TWeakObjectPtr<UGHBuildingBox> OldBody;
    };
    const auto Run = MakeShared<FRun>();
    // 每层 4 × 16 根横杆，第三层的第一根必须在玩家第二次确认后才出现。
    for (int32 I = 0; I < 129; ++I)
    {
        auto& P = Run->Design.Parts.AddDefaulted_GetRef();
        P.Id = I + 1;
        P.Kind = EPart::Module;
        P.Spec.Shape = EGHShape::Bar1;
        P.Spec.Material = Block::Stone;
        P.HostId = I < 64 ? 0 : P.Id - 64;
        P.LocalCm = FIntVector((I%4)*100 - 150, ((I/4)%16)*20 - 150, (I/64)*20 + 10);
    }
    TArray<uint8> Encoded;
    if (!TestTrue(TEXT("设计跨页"),EncodeBlueprint(Run->Design,Encoded) && Encoded.Num() == 5295)) return false;
    Run->Bytes = Encoded.Num();

    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason, int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkAssemblyRecovery %s 版本=%d 已查=%d 操作=%d 代号=%d"),
                Reason,Rev,Run->Checked,Run->Pending,Code));
            return true;
        };
        if (Run->Done) return Rev == 4 ? Now-Run->Done > 2. : Fail(TEXT("重复提交"));
        if (Now-Run->Start > 70.) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Book = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || World->GetNetMode() != NM_Client ||
            !State || !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            !Book || !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround())
            return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Candidate : TActorRange<AGHPlanetCharacter>(World))
            if (Candidate->GetLocalRole() == ROLE_SimulatedProxy) Other = Candidate;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        const int32 OtherId = Other->GetPlayerState()->GetPlayerId();
        if (Player == OtherId) return false;
        const bool bBuilder = Player < OtherId;
        if (!bBuilder && (!Book->Sites().IsEmpty() || Book->Handle().IsValid())) return Fail(TEXT("他人收到原址"));
        if (Run->Pending)
        {
            const auto& Reply = Pawn->GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.Revision != Run->Expected)
                return Fail(TEXT("提交被拒绝"),int32(Reply.Result));
            if (Rev < Run->Expected) return false;
            Run->Pending = 0;
        }
        const auto& Stock = Bag->GetSnapshot();
        const auto& Parts = State->GetHomePieces();
        const int32 SiteRev = Book->Sites().IsEmpty() ? 0 : Book->Sites()[0].Revision;
        if (Run->Checked != Rev)
        {
            if (Rev > 4 || Rev != Run->Checked+1) return Fail(TEXT("遗漏建筑版本"));
            if (Rev == 0)
            {
                Run->InventoryVersion = Stock.Revision;
                Run->Wood = Stock.Quantity(GH::Inventory::Wood);
                Run->Stone = Stock.Quantity(GH::Inventory::Stone);
            }
            const int32 Payments = bBuilder ? FMath::Max(0,Rev-1) : 0;
            if (Stock.Revision < Run->InventoryVersion + Payments || SiteRev < Payments) return false;
            const int32 Count = Rev < 2 ? Rev : Rev == 2 ? 129 : 130;
            if (Stock.Revision != Run->InventoryVersion + Payments || SiteRev != Payments ||
                Stock.Quantity(GH::Inventory::Stone) != Run->Stone-(Payments == 0 ? 0 : Payments == 1 ? 128 : 129) ||
                Stock.Quantity(GH::Inventory::Wood) != Run->Wood-int32(Payments == 3))
                return Fail(TEXT("独立分笔扣料或原址版本错误"));
            if (Parts.Num() != Count || !NetworkChecks::StaticScene(*State,Count))
                return Fail(TEXT("数量、模型或碰撞不一致"));
            if (Payments)
            {
                const auto& Site = Book->Sites()[0];
                if (Rev == 2) Run->Site = Site.Id;
                if (Book->Sites().Num() != 1 || !Run->Site.IsValid() || Run->Site != Site.Id ||
                    Site.Built.Num() != 129 || Site.Built.Last().Id != (Rev == 2 ? -129 : 130) ||
                    Site.Built.Last().Spec.Material != (Rev == 4 ? Block::Wood : Block::Stone))
                    return Fail(TEXT("私有原址未保留待建编号或换料结果"));
            }
            for (int32 I = 1; I < Count; ++I)
            {
                const auto& P = Parts[I];
                const auto& Saved = Run->Design.Parts[I-1];
                if (P.Id != I+1 || P.FloorId != 1 || P.HostId != Saved.HostId+1 || P.Kind != EPart::Module ||
                    P.Spec.Shape != Saved.Spec.Shape || P.LocalCm != Saved.LocalCm ||
                    P.Spec.Material != (Rev == 4 && I == 129 ? Block::Wood : Block::Stone))
                    return Fail(TEXT("成员、承载或材料错位"),I);
            }
            if (bBuilder && Rev)
                UE_LOG(LogTemp,Display,TEXT("AssemblyRoundTrip revision=%d parts=%d preview_us=%.3f applied_ms=%.3f"),
                    Rev,Count,Run->PreviewUs,(Now-Run->Sent)*1000.);
            if (Rev == 3) Run->OldBody = Parts.Last().Body;
            if (Rev == 4)
            {
                if (Run->OldBody.IsValid() || State->GetBuildRecoveryCount() != int32(bBuilder) ||
                    (bBuilder && (!State->ReplaySkippedBuildDeltaForTest() || State->GetBuildRevision() != Rev ||
                        !NetworkChecks::StaticScene(*State,Count)))) return Fail(TEXT("恢复、旧增量或同编号刷新失败"));
                UE_LOG(LogTemp,Display,TEXT("NetworkAssemblyRecovery OK player=%d builder=%d revision=4 parts=130 upload=%d pages=2 siteRev=%d recoveries=%d"),
                    Player,int32(bBuilder),Run->Bytes,SiteRev,State->GetBuildRecoveryCount());
                Run->Done = Now;
                return false;
            }
            Run->Checked = Rev;
            Run->Next = Now+.8;
        }
        // 慢端进入可行走状态前，快端不能抢先提交地基。用可见装备作就绪信号。
        if (!Rev)
        {
            if (!bBuilder && Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Equip(EGHHeldItem::Drill);
            if (bBuilder && Other->HeldItem() != EGHHeldItem::Drill) return false;
        }
        if (!bBuilder || Now < Run->Next) return false;
        double PreviewStart = FPlatformTime::Seconds();
        FGHBuildRequest Request;
        if (Rev == 0)
        {
            if (!NetworkChecks::FindSite(*Pawn,Other,false,Request)) return Fail(TEXT("找不到地基"));
        }
        else
        {
            const auto& Floor = Parts[0].Floor;
            const FVector Up = Floor.GetUnitAxis(EAxis::Z);
            if (Rev == 1 || Rev == 2)
            {
                if (!Run->Registration)
                {
                    Run->UploadStart = FPlatformTime::Seconds();
                    Run->Registration = Book->Register(Run->Design);
                    return Run->Registration ? false : Fail(TEXT("跨页登记未提交"));
                }
                if (Book->Completed() != Run->Registration) return false;
                if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid() || SiteRev != Rev-1 ||
                    Stock.Revision != Run->InventoryVersion+Rev-1) return Fail(TEXT("登记产生副作用"),int32(Book->Result()));
                if (Rev == 1)
                    UE_LOG(LogTemp,Display,TEXT("AssemblyRoundTrip registration_ms=%.3f"),(Now-Run->UploadStart)*1000.);
                FConstructionPlan Plan;
                PreviewStart = FPlatformTime::Seconds();
                const auto Preview = Book->Preview(Floor.GetLocation()+Up*220.,-Up,0,false,false,0,Run->Site,Plan,Request);
                if (Preview != EPlacement::Ready) return Fail(TEXT("分区预览失败"),int32(Preview));
                if (Plan.Added.Num() != (Rev == 1 ? 128 : 1) || Plan.Deferred != 2-Rev ||
                    Plan.Cost.Required(GH::Inventory::Stone) != Plan.Added.Num() || !Request.PartitionDigest)
                    return Fail(TEXT("分区数量或报价错误"),Plan.Added.Num());
            }
            else
            {
                FPiece Updated;
                const auto Preview = Pawn->PreviewMaterialSwap(Parts.Last().Pose().GetLocation()+Up*220.,-Up,
                    Block::Wood,Updated,Request);
                if (Preview != EPlacement::Ready || Request.TargetId != 130)
                    return Fail(TEXT("末区换料预览失败"),int32(Preview));
                State->SkipNextBuildDeltaForTest();
            }
        }
        Run->Sent = FPlatformTime::Seconds();
        Run->PreviewUs = (Run->Sent-PreviewStart)*1.e6;
        Run->Pending = Pawn->SubmitBuild(Request);
        Run->Expected = Rev+1;
        return Run->Pending ? false : Fail(TEXT("未提交"));
    }));
    return true;
}
#endif
