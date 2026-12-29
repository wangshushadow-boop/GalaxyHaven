#include "Building/GHBlueprintComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Inventory/GHStock.h"
#include "BuildingNetworkChecks.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "HAL/PlatformMemory.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGHStockGroupTest,"GalaxyHaven.Network",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

void FGHStockGroupTest::GetTests(TArray<FString>& Names,TArray<FString>& Commands) const
{
    Names = {TEXT("StockGroup"),TEXT("StockGroup128"),TEXT("StockGroup129")};
    Commands = Names;
}

bool FGHStockGroupTest::RunTest(const FString& Scenario)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0., Done = 0.;
        int32 Pending = 0, Expected = 0, Checked = INDEX_NONE, Upload = 0;
        int32 Cubes = 0, Wood = 0, InventoryVersion = 0;
        FGuid Design;
        TArray<double> FrameMs;
    };
    const auto Run = MakeShared<FRun>();
    const int32 Count = Scenario == TEXT("StockGroup") ? 144 : FCString::Atoi(*Scenario.Right(3));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run,Count,Scenario]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->Planet().Structures().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason, int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkStockGroup %s 版本=%d 已查=%d 操作=%d 代号=%d"),
                Reason,Rev,Run->Checked,Run->Pending,Code));
            return true;
        };
        // 从双端准备完毕到第二次回执后两秒。进程峰值含引擎资源，和组合输出容量分开记录。
        if (Run->Checked >= 0) Run->FrameMs.Add(FApp::GetDeltaTime()*1000.);
        if (Run->Done)
        {
            if (Rev != 2) return Fail(TEXT("结算后重复提交"));
            if (Now-Run->Done <= 2.) return false;
            auto& Times = Run->FrameMs;
            Times.Sort();
            const int32 N = Times.Num();
            const auto Memory = FPlatformMemory::GetStats();
            UE_LOG(LogTemp,Display,TEXT("StockPerf client count=%d frames=%d median_ms=%.4f p95_ms=%.4f max_ms=%.4f process_peak_rss=%llu"),
                Count,N,Times[N/2],Times[FMath::CeilToInt(.95*N)-1],Times.Last(),Memory.PeakUsedPhysical);
            return true;
        }
        if (Now-Run->Start > 90.) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Book = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
        const auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Pawn || !Pawn->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
            !State->Planet().Structures().IsReady() || !State->Planet().Scene() || !State->Planet().Scene()->IsReady() ||
            !Book || !Bag || !Bag->GetSnapshot().Revision || !Pawn->GetCharacterMovement()->IsMovingOnGround())
            return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Other = P;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        const int32 Peer = Other->GetPlayerState()->GetPlayerId();
        if (Player == Peer) return false;
        const bool bBuilder = Player < Peer;
        if (!bBuilder && Book->Handle().IsValid()) return Fail(TEXT("观察端收到私人设计"));
        if (Run->Pending)
        {
            const auto& Reply = Pawn->Construction().GetBuildReply();
            if (Reply.Operation != Run->Pending) return false;
            if (Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.Revision != Run->Expected ||
                Reply.PieceId != 1) return Fail(TEXT("专服回执或实例身份不符"),int32(Reply.Result));
            if (Rev < Run->Expected) return false;
            Run->Pending = Run->Upload = 0;
        }
        const auto& BagData = Bag->GetSnapshot();
        const auto& Parts = State->Planet().Structures().Pieces();
        const int32 Cubes = BagData.StockCount(1,EGHShape::Cube);
        const int32 Wood = BagData.Quantity(GH::Inventory::Wood);
        if (Run->Checked < 0)
        {
            if (!Cubes) return false;
            Run->InventoryVersion = BagData.Revision;
            Run->Cubes = Cubes;
            Run->Wood = Wood;
        }
        if (Rev != Run->Checked)
        {
            if (Rev > 2 || !NetworkChecks::StaticScene(*State,Rev ? Count : 0))
                return Fail(TEXT("实例、碰撞或显示网格数量错误"));
            const int32 Paid = bBuilder && Rev ? 1 : 0;
            if (BagData.Revision < Run->InventoryVersion+Paid) return false;
            if (BagData.Revision != Run->InventoryVersion+Paid || Run->Cubes-Cubes != Count*Paid || Run->Wood != Wood)
                return Fail(TEXT("重复扣费、误扣背包或观察端收到账目"));
            if (Rev && Parts.Num() != Count) return Fail(TEXT("组合缺件"));
            for (int32 I = 0; I < Parts.Num(); ++I)
            {
                const auto& P = Parts[I];
                const int32 Group = Rev == 1 ? 1 : -2;
                const auto Path = I < Count/2 ? TArray<int32>{Group,1} : TArray<int32>{Group,1,2};
                if (P.Id != I+1 || P.Kind != EPart::Module || !P.Fixed() || P.Spec.Shape != EGHShape::Cube ||
                    P.Spec.Material != 1 || P.AssemblyPath != Path || P.GroundModule() != (I < 36))
                    return Fail(TEXT("分组路径、接地或方材错误"),P.Id);
            }
            Run->Checked = Rev;
            Run->Next = Now+.7;
            if (Rev == 2)
            {
                UE_LOG(LogTemp,Display,TEXT("Network%s OK player=%d builder=%d revision=2 parts=%d nested=2 cubes=%d"),
                    *Scenario,Player,int32(bBuilder),Count,Run->Cubes-Cubes);
                Run->Done = Now;
                return false;
            }
        }
        if (!Rev)
        {
            if (!bBuilder && Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Hands().EquipEntry(GH::Pack::EEntry::Tunnel);
            if (bBuilder && Other->HeldItem() != EGHHeldItem::Drill) return false;
        }
        if (!bBuilder || Now < Run->Next) return false;
        if (!Run->Upload)
        {
            FBlueprintDesign Design;
            if (!Rev)
            {
                // 每层最多 6×6，首个落点在中部。复测第 128 和 129 件的边界。
                for (int32 I = 0; I < Count; ++I)
                {
                    auto& P = Design.Parts.AddDefaulted_GetRef();
                    P.Id = I+1;
                    P.Kind = EPart::Module;
                    P.Spec.Shape = EGHShape::Cube;
                    P.Spec.Material = 1;
                    P.LocalCm = FIntVector(((I+3)%6-3)*20,((I/6+3)%6-3)*20,I/36*20+10);
                }
                Design.Groups = {{0,{}},{1,{}}};
                for (int32 I = 0; I < Count; ++I)
                    Design.Groups[int32(I >= Count/2)].Members.Add(I+1);
                const int32 Aborted = Book->Register(Design);
                if (!Aborted) return Fail(TEXT("初次组合上传未开始"));
                Book->CancelUpload(Aborted);
                if (Book->UploadActive(Aborted) || Book->Handle().IsValid()) return Fail(TEXT("取消后仍可施工"));
                Run->Upload = Book->Register(Design);
            }
            else
            {
                TArray<int32> Ids;
                for (const auto& P : Parts) Ids.Add(P.Id);
                if (CaptureBlueprint(Parts,Ids,1,Design) != EPlacement::Ready ||
                    Design.Groups.Num() != 2 || Design.Groups[1].Parent != 1)
                    return Fail(TEXT("重新采集时丢失嵌套组"));
                Run->Upload = Book->RegisterRefit(Design,Ids,1);
            }
            return Run->Upload ? false : Fail(TEXT("组合上传未发送"));
        }
        if (Book->Completed() != Run->Upload) return false;
        if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid() || Book->Handle() == Run->Design)
            return Fail(TEXT("组合登记失败"),int32(Book->Result()));
        Run->Design = Book->Handle();
        FGHBuildRequest Request;
        FConstructionPlan Plan;
        FString Ray;
        const bool bReplay = !Rev && FParse::Value(FCommandLine::Get(),TEXT("GHGroupRay="),Ray);
        if (bReplay)
        {
            // 只重放相机与射线。设计句柄、现场版本和库存仍由本轮联机流程生成。
            TArray<FString> Values;
            if (Ray.ParseIntoArray(Values,TEXT("_"),false) != 6) return Fail(TEXT("首放射线格式错误"));
            FVector Eye, Aim;
            for (int32 I = 0; I < 3; ++I)
            {
                Eye[I] = FCString::Atod(*Values[I]);
                Aim[I] = FCString::Atod(*Values[I+3]);
            }
            const auto Status = Book->Preview(Eye,Aim,0,false,Plan,Request);
            if (Status != EPlacement::Ready) return Fail(TEXT("固定射线无法放置"),int32(Status));
            // 同一平面落点只沿法线叠组。每次只作预览，最终仅提交原来的单组请求。
            for (int32 Layers : {2,4,8})
            {
                FConstructionPlan Stack;
                FGHBuildRequest Intent;
                const auto Result = Book->Preview(Eye,Aim,0,false,Stack,Intent,{Eye,Aim},{},
                    FQuat::Identity,EGHBuildPattern::Volume,Layers);
                UE_LOG(LogTemp,Display,TEXT("StockPerf stack layers=%d result=%d added=%d skipped=%d shortage=%d problem=%d partition=%u"),
                    Layers,int32(Result),Stack.Added.Num(),Stack.SkippedCount,Stack.Shortage,Stack.Problem,Intent.PartitionDigest);
            }
        }
        else if (!Rev)
        {
            const FVector Mid = (Pawn->GetActorLocation()+Other->GetActorLocation())*.5;
            const FVector Up = State->Planet().Frame().UpAt(Mid);
            const FVector Across = Up.Cross(Other->GetActorLocation()-Pawn->GetActorLocation()).GetSafeNormal();
            bool bFound = false;
            for (int32 Angle = 0; Angle < 360 && !bFound; Angle += 15)
            for (double Range : {350.,420.,490.})
            {
                const FVector Eye = Mid+Across.RotateAngleAxis(Angle,Up)*Range+Up*240.;
                if (Book->Preview(Eye,-Up,0,false,Plan,Request) != EPlacement::Ready) continue;
                bFound = true;
                break;
            }
            if (!bFound) return Fail(TEXT("没有可见平地"));
        }
        else
        {
            const auto Result = Book->Preview({},FVector::UpVector,0,false,Plan,Request);
            if (Result != EPlacement::Ready || !Plan.Added.IsEmpty() || Plan.Kept.Num() != Count ||
                !Plan.Retired.IsEmpty() || Plan.Cost.HasCharge())
                return Fail(TEXT("原位重新分组不能加件或扣费"),int32(Result));
        }
        if (!Rev)
        {
            if (Plan.Added.Num() != Count || Plan.Cost.Required(GH::Stock::Index(1,EGHShape::Cube)) != Count ||
                Plan.SkippedCount || Plan.Shortage) return Fail(TEXT("整组报价或预览缺件"));
            UE_LOG(LogTemp,Display,TEXT("StockPerf group_ray=%.17g_%.17g_%.17g_%.17g_%.17g_%.17g"),
                Request.Eye.X,Request.Eye.Y,Request.Eye.Z,Request.Aim.X,Request.Aim.Y,Request.Aim.Z);
        }
        Run->Pending = Pawn->Construction().SubmitBuild(Request);
        Run->Expected = Rev+1;
        return Run->Pending ? false : Fail(TEXT("未提交"));
    }));
    return true;
}
#endif
