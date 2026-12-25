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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHAssemblyRefitNetworkTest,"GalaxyHaven.Network.AssemblyRefit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHAssemblyRefitNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Next = 0., Done = 0.;
        int32 Pending = 0, Expected = 0, Checked = INDEX_NONE, Registration = 0;
        int32 Wood = 0, Stone = 0, InventoryVersion = 0;
    };
    const auto Run = MakeShared<FRun>();

    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Reason, int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkAssemblyRefit %s 版本=%d 已查=%d 操作=%d 代号=%d"),
                Reason,Rev,Run->Checked,Run->Pending,Code));
            return true;
        };
        if (Run->Done) return Rev == 3 ? Now-Run->Done > 2. : Fail(TEXT("重复提交"));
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
        if (Run->Checked != Rev)
        {
            if (Rev > 3 || Rev != Run->Checked+1) return Fail(TEXT("遗漏建筑版本"));
            if (Rev == 0)
            {
                Run->InventoryVersion = Stock.Revision;
                Run->Wood = Stock.Quantity(GH::Inventory::Wood);
                Run->Stone = Stock.Quantity(GH::Inventory::Stone);
            }
            const int32 Payments = bBuilder ? Rev : 0;
            if (Stock.Revision < Run->InventoryVersion + Payments) return false;
            const int32 Wood = Run->Wood-Stock.Quantity(GH::Inventory::Wood);
            const int32 Stone = Run->Stone-Stock.Quantity(GH::Inventory::Stone);
            if (Stock.Revision != Run->InventoryVersion + Payments ||
                Wood != FMath::Min(Payments,2) || Stone != int32(Payments == 3))
                return Fail(TEXT("落地、贴面或改造扣料错误"));
            if (Parts.Num() != Rev || !NetworkChecks::StaticScene(*State,FMath::Min(Rev,2)))
                return Fail(TEXT("数量、模型或碰撞不一致"));
            if (Rev && (Parts[0].Id != 1 || !Parts[0].GroundModule() || Parts[0].Spec.Shape != EGHShape::Tile1 ||
                Parts[0].Spec.Material != Block::Wood))
                return Fail(TEXT("地面件丢失"));
            if (Rev >= 2 && (Parts.Last().Id != Rev || Parts.Last().HostId != 1 || Parts.Last().FloorId != 1 ||
                Parts.Last().Spec.Shape != EGHShape::Tile1 || Parts.Last().Spec.Material !=
                    (Rev == 2 ? Block::Wood : Block::Stone)))
                return Fail(TEXT("贴面件或材料错误"));
            if (Rev == 3)
            {
                FBlueprintDesign Back;
                TArray<FPiece> Source;
                if (!Parts[1].bRemoved || Parts[1].LocalCm != Parts[2].LocalCm ||
                    Parts[0].AssemblyPath != TArray<int32>{-3,1} || Parts[2].AssemblyPath != TArray<int32>{-3,1,2} ||
                    CaptureBlueprint(Parts,{3,1},1,Back,Source) != EPlacement::Ready ||
                    Back.Groups.Num() != 2 || Back.Groups[0].Members != TArray<int32>{1} ||
                    Back.Groups[1].Parent != 1 || Back.Groups[1].Members != TArray<int32>{2} ||
                    Back.Parts[1].Spec.Material != Block::Stone)
                    return Fail(TEXT("退役、层级或重新采集错误"));
                UE_LOG(LogTemp,Display,TEXT("NetworkAssemblyRefit OK player=%d builder=%d revision=3 active=2 retired=1 wood=%d stone=%d layers=2"),
                    Player,int32(bBuilder),Wood,Stone);
                Run->Done = Now;
                return false;
            }
            Run->Checked = Rev;
            Run->Next = Now+.8;
        }
        // 观察端确认就绪后才允许放下第一块板。
        if (!Rev)
        {
            if (!bBuilder && Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Equip(EGHHeldItem::Drill);
            if (bBuilder && Other->HeldItem() != EGHHeldItem::Drill) return false;
        }
        if (!bBuilder || Now < Run->Next) return false;
        FGHBuildRequest Request;
        if (Rev < 2)
        {
            FGHPartSpec Spec;
            Spec.Shape = EGHShape::Tile1;
            Spec.Material = Block::Wood;
            EPlacement Status = EPlacement::Invalid;
            const auto Try = [&](FVector Eye, FVector Aim)
            {
                FPiece Plan;
                Status = Pawn->PreviewBuild(Eye,Aim,EPart::Module,0,Plan,Request,false,0,0,INDEX_NONE,0,
                    nullptr,AutoLevel,Spec);
                if (Status == EPlacement::Ready) return Rev ? Plan.HostId == 1 : Plan.GroundModule();
                UE_LOG(LogTemp,Display,TEXT("AssemblyRefit probe eye=%s hit=%s status=%d ground=%d contacts=%d wood=%d"),
                    *Eye.ToString(),*Plan.Floor.GetLocation().ToString(),int32(Status),int32(Plan.GroundModule()),
                    int32(Plan.Contacts),Run->Wood);
                return false;
            };
            if (!Rev)
            {
                const FVector Mid = (Pawn->GetActorLocation()+Other->GetActorLocation()) * .5;
                const FVector Up = (Mid-GH::Planet::HomeCenter).GetSafeNormal();
                const FVector Across = Up.Cross(Other->GetActorLocation()-Pawn->GetActorLocation()).GetSafeNormal();
                bool bFound = false;
                for (double Angle : {0.,180.,-30.,30.,-60.,60.})
                for (double Range : {300.,400.,500.,560.,600.,650.})
                    if (!bFound) bFound = Try(Mid+Across.RotateAngleAxis(Angle,Up)*Range+Up*200.,-Up);
                if (!bFound) return Fail(TEXT("没有地面模块落点"),int32(Status));
            }
            else
            {
                const auto& Floor = Parts[0].Floor;
                if (!Try(Floor.TransformPosition(FVector(0,0,240)),-Floor.GetUnitAxis(EAxis::Z)))
                    return Fail(TEXT("无法贴面放置第二块板"),int32(Status));
            }
        }
        else
        {
            if (!Run->Registration)
            {
                FBlueprintDesign Design;
                TArray<FPiece> Source;
                if (CaptureBlueprint(Parts,{1,2},1,Design,Source) != EPlacement::Ready)
                    return Fail(TEXT("原址采集失败"));
                Design.Groups = {{0,{1}},{1,{2}}};
                Design.Parts[1].Spec.Material = Block::Stone;
                Run->Registration = Book->RegisterRefit(Design,{1,2},1);
                return Run->Registration ? false : Fail(TEXT("改造登记未提交"));
            }
            if (Book->Completed() != Run->Registration) return false;
            if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid() ||
                Stock.Revision != Run->InventoryVersion+2) return Fail(TEXT("改造登记失败"),int32(Book->Result()));
            const auto& Floor = Parts[0].Floor;
            FConstructionPlan Plan;
            const auto Preview = Book->Preview(Floor.TransformPosition(FVector(0,0,240)),
                -Floor.GetUnitAxis(EAxis::Z),0,false,false,0,FGuid(),Plan,Request);
            if (Preview != EPlacement::Ready) return Fail(TEXT("改造预览失败"),int32(Preview));
            if (Plan.Kept.Num() != 1 || Plan.Kept[0].Id != 1 || Plan.Retired != TArray<int32>{1} ||
                Plan.Added.Num() != 1 || Plan.Added[0].Id != 3 || Plan.Cost.Required(GH::Inventory::Wood) ||
                Plan.Cost.Required(GH::Inventory::Stone) != 1) return Fail(TEXT("身份、退役或报价错误"));
        }
        Run->Pending = Pawn->SubmitBuild(Request);
        Run->Expected = Rev+1;
        return Run->Pending ? false : Fail(TEXT("未提交"));
    }));
    return true;
}
#endif
