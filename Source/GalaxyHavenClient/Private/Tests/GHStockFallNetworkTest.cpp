#include "Building/GHBlueprintComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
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

namespace GH::Building::FallTest
{
    // 低、高支撑上各有两个侧面相连的方块。只提交玩家组合，拆除和后续碰撞都走实际专服。
    static FBlueprintDesign Design()
    {
        FBlueprintDesign Result;
        for (int32 Height : {20,400})
        for (int32 K = 0; K < 3; ++K)
        {
            auto& P = Result.Parts.AddDefaulted_GetRef();
            P.Kind = EPart::Module;
            P.Id = Result.Parts.Num();
            P.Spec.Shape = !K && Height == 400 ? EGHShape::Rod4 : EGHShape::Cube;
            P.Spec.Material = 1;
            P.LocalCm = FIntVector(Height == 20 ? 0 : 80,K == 2 ? 20 : 0,K ? Height+10 : Height/2);
        }
        return Result;
    }

    // 实际拆除瞄准支撑中心。预选时排除被另一根支撑或台面挡住的方向。
    static bool Visible(const FVector& Eye, TConstArrayView<FPiece> Parts, int32 Index)
    {
        const FVector Target = Parts[Index].Pose().GetLocation();
        for (int32 I=0; I<Parts.Num(); ++I)
        {
            if (I==Index) continue;
            const auto Pose = Parts[I].Pose();
            const auto A = Pose.InverseTransformPosition(Eye);
            const auto B = Pose.InverseTransformPosition(Target);
            const auto Bounds = FBox::BuildAABB(FVector::ZeroVector,Parts[I].Extent()+FVector(1.));
            if (FMath::LineBoxIntersection(Bounds,A,B,B-A)) return false;
        }
        return true;
    }

    static EPlacement Remove(AGHPlanetCharacter& Pawn,const FPiece& Target,FGHBuildRequest& Request)
    {
        FGHBuildRequest Intent;
        Intent.Action = EGHBuildAction::Dismantle;
        Intent.Eye = Pawn.GetActorLocation()+Pawn.GetActorUpVector()*50.;
        Intent.Aim = (Target.Pose().GetLocation()-Intent.Eye).GetSafeNormal();
        FConstructionPlan Plan;
        const auto Status = Pawn.Construction().PreviewStock(Intent,Plan,Request);
        if (Status != EPlacement::Ready) return Status;
        return Request.Action == Intent.Action && Request.TargetId == Target.Id && Plan.bRisk ?
            EPlacement::Ready : EPlacement::Invalid;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHStockFallNetworkTest,"GalaxyHaven.Network.StockFall",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHStockFallNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building;
    struct FRun
    {
        double Begin = FPlatformTime::Seconds(), Next = 0., Done = 0.;
        int32 Upload = 0, Checked = INDEX_NONE, Operation = 0, Expected = 0;
        int32 Cubes = 0, Rods = 0, Wood = 0;
        bool bFalling = false;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run]
    {
        const double Now = FPlatformTime::Seconds();
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->Structures().Revision() : INDEX_NONE;
        const auto Fail = [&](const TCHAR* Why,int32 Code = 0)
        {
            AddError(FString::Printf(TEXT("NetworkStockFall %s 版本=%d 已查=%d 操作=%d 代号=%d"),
                Why,Rev,Run->Checked,Run->Operation,Code));
            return true;
        };
        if (Now-Run->Begin > 85.) return Fail(TEXT("超时"));
        if (Run->Done) return Rev == 4 ? Now-Run->Done > 1.5 : Fail(TEXT("意外重复断裂"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        auto* Book = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
        const auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        const auto* Scene = State ? State->Home().Scene() : nullptr;
        if (!Scene || !Scene->IsReady() || !State->Structures().IsReady() || World->GetNetMode() != NM_Client ||
            !Pawn || !Pawn->GetPlayerState() || !Pawn->GetCharacterMovement()->IsMovingOnGround() ||
            !Book || !Inventory || !Inventory->GetSnapshot().Revision) return false;
        AGHPlanetCharacter* Peer = nullptr;
        for (auto* P : TActorRange<AGHPlanetCharacter>(World))
            if (P->GetLocalRole() == ROLE_SimulatedProxy) Peer = P;
        if (!Peer || !Peer->GetPlayerState()) return false;
        const int32 Player = Pawn->GetPlayerState()->GetPlayerId();
        const int32 Other = Peer->GetPlayerState()->GetPlayerId();
        if (Player == Other) return false;
        const bool bBuilder = Player < Other;
        if (Run->Operation)
        {
            const auto& Reply = Pawn->Construction().GetBuildReply();
            if (Reply.Operation != Run->Operation) return false;
            if (Reply.bReplay || Reply.Result != EPlacement::Ready || Reply.Revision != Run->Expected ||
                Reply.PieceId != (Run->Expected == 3 ? 4 : 1))
                return Fail(TEXT("专服回执不符"),int32(Reply.Result));
            if (Rev < Run->Expected) return false;
            Run->Operation = 0;
        }
        if (Rev > 4 || Rev < Run->Checked || Rev > Run->Checked+1) return Fail(TEXT("跳过了预期的脱落阶段"));
        const auto& Parts = State->Structures().Pieces();
        const auto& Bag = Inventory->GetSnapshot();
        const int32 Cubes = Bag.StockCount(1,EGHShape::Cube);
        const int32 Rods = Bag.StockCount(1,EGHShape::Rod4);
        const int32 Wood = Bag.Quantity(GH::Inventory::Wood);
        if (!Rev)
        {
            if (!Cubes || !Rods) return false;
            Run->Cubes = Cubes;
            Run->Rods = Rods;
            Run->Wood = Wood;
            if (!bBuilder && Pawn->HeldItem() != EGHHeldItem::Drill) Pawn->Hands().EquipEntry(GH::Pack::EEntry::Tunnel);
        }
        if (Run->Checked != Rev)
        {
            if (Rev && Parts.Num() != 6) return Fail(TEXT("结构成员缺失"));
            if (!NetworkChecks::StaticScene(*State,Rev == 1 ? 6 : Rev == 2 ? 3 : 0)) return false;
            const int32 Paid = bBuilder && Rev ? 1 : 0;
            const int32 Refund = bBuilder ? (Rev >= 3 ? 21 : Rev == 2 ? 1 : 0) : 0;
            if (Run->Cubes-Cubes != 5*Paid || Run->Rods-Rods != Paid || Wood-Run->Wood != Refund) return false;
            if (Rev == 1 && (!Parts[0].GroundModule() || !Parts[3].GroundModule() ||
                !Parts[1].ReferencesSupport(1) || !Parts[2].ReferencesSupport(2) ||
                !Parts[4].ReferencesSupport(4) || !Parts[5].ReferencesSupport(5)))
                return Fail(TEXT("初始支点或平台连接缺失"));
            const auto Moving = [&](int32 Id,int32 Count,double Minimum)
            {
                const auto* Group = Scene->FindDebris(Id);
                double Movement = 0.;
                return Group && Group->IsActiveGroup() && NetworkChecks::Shape(*Group,Parts,Count,Movement) &&
                    Movement >= Minimum;
            };
            if (Rev >= 2)
            {
                if (!Parts[0].bRemoved || Parts[1].GroupId != 2 || Parts[2].GroupId != 2 ||
                    Parts[2].BrokenSupports.Contains(2)) return Fail(TEXT("弱冲击破坏了低平台"));
                if (!Moving(2,2,5.)) return false;
            }
            if (Rev == 3)
            {
                if (!Parts[3].bRemoved || Parts[4].GroupId != 5 || Parts[5].GroupId != 5 ||
                    Parts[5].BrokenSupports.Contains(5)) return Fail(TEXT("高平台没有先整体脱落"));
                if (!Moving(5,2,5.)) return false;
                Run->bFalling = true;
            }
            if (Rev == 4)
            {
                if (!Run->bFalling || Parts[4].GroupId != 5 || Parts[5].GroupId != 6 ||
                    !Parts[5].BrokenSupports.Contains(5)) return Fail(TEXT("重击后断口或成员归属错误"));
                if (!Moving(5,1,300.) || !Moving(6,1,300.)) return false;
                int32 Active = 0;
                for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                    if (Group->IsActiveGroup()) ++Active;
                if (Active != 3) return false;
                UE_LOG(LogTemp,Display,TEXT("NetworkStockFall OK player=%d builder=%d revision=4 parts=6 weak=2 strong=2 groups=3 broken=1"),
                    Player,int32(bBuilder));
                Run->Done = Now;
                return false;
            }
            Run->Checked = Rev;
            Run->Next = Now+(Rev == 2 ? 2. : .8);
        }
        if (!bBuilder || Now < Run->Next || Rev >= 3) return false;
        FGHBuildRequest Request;
        if (!Rev)
        {
            if (Peer->HeldItem() != EGHHeldItem::Drill) return false;
            if (!Run->Upload)
            {
                Run->Upload = Book->Register(FallTest::Design());
                return Run->Upload ? false : Fail(TEXT("未发送组合登记"));
            }
            if (Book->Completed() != Run->Upload) return false;
            if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid())
                return Fail(TEXT("专服拒绝组合"),int32(Book->Result()));
            const auto Up = Pawn->GetActorUpVector();
            const auto Eye = Pawn->GetActorLocation()+Up*50.;
            const auto Forward = FVector::VectorPlaneProject(Pawn->GetActorForwardVector(),Up).GetSafeNormal();
            bool bFound = false;
            TMap<int32,int32> Rejected;
            int32 Risk = 0, Hidden = 0;
            // 星球地表有坡度和局部起伏。围绕同一站位寻找两个独立支点都能落地的朝向。
            for (int32 Angle = 0; Angle < 360 && !bFound; Angle += 15)
            for (int32 Turns = 0; Turns < 4 && !bFound; ++Turns)
            for (double Range : {280.,340.,220.,400.,460.,530.,590.})
            {
                const auto Aim = (Forward.RotateAngleAxis(Angle,Up)*Range-Up*140.).GetSafeNormal();
                FConstructionPlan Plan;
                const auto Result = Book->Preview(Eye,Aim,Turns,false,Plan,Request,
                    FVector::ZeroVector,FIntPoint::ZeroValue,FQuat::Identity,false,EGHBuildPattern::One);
                if (Result != EPlacement::Ready) { ++Rejected.FindOrAdd(int32(Result)); continue; }
                if (Plan.bRisk) { ++Risk; continue; }
                if (Plan.Added.Num() != 6) return Fail(TEXT("预览有缺件"));
                if (!FallTest::Visible(Eye,Plan.Added,0) || !FallTest::Visible(Eye,Plan.Added,3))
                {
                    ++Hidden;
                    continue;
                }
                UE_LOG(LogTemp,Display,TEXT("StockFall site angle=%d turns=%d distance=%.0f"),Angle,Turns,Range);
                bFound = true;
                break;
            }
            if (!bFound)
            {
                FString Detail = FString::Printf(TEXT("未找到两柱可见且完整接地的位置 风险=%d 遮挡=%d"),Risk,Hidden);
                for (const auto& Pair : Rejected)
                    Detail += FString::Printf(TEXT(" 状态%d=%d"),Pair.Key,Pair.Value);
                return Fail(*Detail);
            }
        }
        else
        {
            const auto Result = FallTest::Remove(*Pawn,Parts[Rev == 1 ? 0 : 3],Request);
            if (Result != EPlacement::Ready) return Fail(TEXT("撤去支撑预览失败或未预警"),int32(Result));
        }
        Run->Operation = Pawn->Construction().SubmitBuild(Request);
        Run->Expected = Rev+1;
        return Run->Operation ? false : Fail(TEXT("操作未发出"));
    }));
    return true;
}
#endif
