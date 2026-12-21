#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHWallCatalog.h"
#include "Building/GHBlueprintLibrary.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::BlueprintNetwork
{
    enum class EScene { Capture, Reload, Place, Race, Rebuild, Recovery, Collapse, Impact, Mill, MillReady, Roots, RootImpact };

    // 从两名角色落点挑选一处斜向地基。入口的实测高差须允许角色直接走上去。
    static bool FindEntrance(AGHPlanetCharacter& Player, AGHPlanetCharacter* Peer, FGHBuildRequest& Request,
        bool bRace = false, bool bWriter = true)
    {
        FVector Start = Player.GetActorLocation();
        FVector Other = Peer ? Peer->GetActorLocation() : Start;
        if (bRace)
        {
            // 抢建前按相同玩家次序、同一网格处理两端位置的网络量化误差。
            if (!bWriter) Swap(Start, Other);
            Start = Start.GridSnap(10.);
            Other = Other.GridSnap(10.);
        }
        const FVector Mid = (Start + Other) * .5;
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Side = Peer ? Other - Start : Player.GetActorRightVector();
        const FVector Across = Up.Cross(Side).GetSafeNormal();
        for (double Angle : {0., 15., -15., 30., -30., 60., -60., 90.})
        for (double Range : {480., 440., 540., 580., 390., 620.})
        for (double Sign : {1., -1.})
        {
            const FVector Front = Across.RotateAngleAxis(Angle, Up) * Sign;
            const FVector Eye = Mid + Front * Range + Up * 200;
            FPiece Base;
            if (Player.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Base, Request, true) != EPlacement::Ready) continue;
            const FVector Dir = Base.Floor.InverseTransformVector(Front);
            const int32 Facing = FMath::RoundToInt(FMath::Atan2(Dir.Y, Dir.X) * 12 / UE_PI);
            for (int32 Skew : {0, 1, -1})
            {
                const int32 Turns = (24 + Facing + Skew) % 24;
                if (Turns % 6 == 0 ||
                    Player.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Base, Request, true) != EPlacement::Ready)
                    continue;
                if (Base.Floor.InverseTransformPosition(Start).X > -320 ||
                    Base.Floor.InverseTransformPosition(Other).X > -320) continue;
                bool bWalkable = true;
                for (double Y : {-100., -54., 0., 70., 100.})
                {
                    const FVector P = Base.Floor.TransformPosition(FVector(-214, Y, 0));
                    FHitResult Hit;
                    bWalkable &= Player.GetWorld()->LineTraceSingleByObjectType(Hit, P + Up * 100, P - Up * 100,
                        FCollisionObjectQueryParams(ECC_WorldStatic)) && (P - Hit.ImpactPoint).Dot(Up) < 37;
                }
                if (bWalkable) return true;
            }
        }
        return false;
    }

    // 包含移动和两端互相观察的用例均通过正常移动输入执行，不传送角色。
    static bool Approach(AGHPlanetCharacter& Pawn, const FTransform& Floor, double X, double Y)
    {
        const FVector P = Floor.InverseTransformPosition(Pawn.GetActorLocation());
        const FVector Delta(X - P.X, Y - P.Y, 0.);
        const double Distance = Delta.Size();
        if (Distance > 7.)
            Pawn.AddMovementInput(Floor.TransformVector(Delta / Distance), FMath::Clamp(Distance / 150., .15, .45));
        return Distance <= 7. && Pawn.GetVelocity().Size() < 20. && Pawn.GetCharacterMovement()->IsMovingOnGround();
    }

    static bool Standing(const AGHPlanetCharacter& Pawn, const FPiece& Support)
    {
        FHitResult Hit;
        const FVector P = Pawn.GetActorLocation();
        const double Half = Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        return Pawn.GetCharacterMovement()->IsMovingOnGround() &&
            Pawn.GetWorld()->LineTraceSingleByChannel(Hit, P, P - Support.Floor.GetUnitAxis(EAxis::Z) * (Half + 15.),
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(VerifyStanding), false, &Pawn)) &&
            Support.Owns(Cast<UGHBuildingBox>(Hit.GetComponent())) && FMath::Abs(Hit.Distance - Half) < 7.;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        const EScene Scene;
        const TCHAR* Name;
        const bool bWriter = FParse::Param(FCommandLine::Get(), TEXT("GHBlueprintWriter"));
        const double Start = FPlatformTime::Seconds();
        double Done = 0.;
        int32 Player = 0, Rev = 0, Step = 0, Walk = 0;
        int32 InitialStone = INDEX_NONE, HarvestStone = 0, Registration = 0, Operation = 0, Job = 0;
        bool bRace = false, bWon = false, bCheckedPrice = false, bDrillRejected = false;
        FGHBuildRequest Saved;
        FGHBuildReply Expected;
        FBlueprintEntry Entry;
        FGuid Site, Handle;
        TWeakObjectPtr<UGHBuildingBox> Original;
        TArray<TArray<int32>> Prediction;
        AGHGalaxyGameState* State = nullptr;
        AGHPlanetCharacter* Local = nullptr;
        AGHPlanetCharacter* Peer = nullptr;
        UGHBlueprintComponent* Book = nullptr;
        const FGHInventorySnapshot* Bag = nullptr;

        FRun(FAutomationTestBase& InTest, EScene InScene, const TCHAR* InName)
            : Test(InTest), Scene(InScene), Name(InName) {}

        FVector Eye() const { return Local->GetActorLocation() + Local->GetActorUpVector() * 50; }
        int32 Spent() const { return InitialStone + HarvestStone - Bag->Quantity(Inventory::Stone); }

        bool Fail(const TCHAR* Reason) const
        {
            FVector P = FVector::ZeroVector;
            if (Local && State && !State->GetHomePieces().IsEmpty())
                P = State->GetHomePieces()[0].Floor.InverseTransformPosition(Local->GetActorLocation());
            Test.AddError(FString::Printf(TEXT("Network%s %s 玩家=%d 版本=%d 阶段=%d 路点=%d 操作=%d 位置=%s"),
                Name, Reason, Player, Rev, Step, Walk, Expected.Operation, *P.ToString()));
            return true;
        }

        bool Finish()
        {
            UE_LOG(LogTemp, Display, TEXT("Network%s OK player=%d revision=%d writer=%d won=%d sites=%d spent=%d walk=%d"),
                Name, Player, Rev, int32(bWriter), int32(bWon), Book->Sites().Num(), Spent(), Walk);
            Done = FPlatformTime::Seconds();
            return false;
        }

        bool Send(const FGHBuildRequest& Request, int32 Version, int32 Id, EPlacement Result = EPlacement::Ready,
            int32 Replay = 0)
        {
            Expected = {Replay ? Replay : Local->SubmitBuild(Request), Id, Version, Result, Replay != 0, Request.Action};
            if (Replay) Local->ServerBuild(Request, Replay);
            return Expected.Operation ? false : Fail(TEXT("无法提交请求"));
        }

        bool Tick()
        {
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            Book = PC ? PC->FindComponentByClass<UGHBlueprintComponent>() : nullptr;
            const double Now = FPlatformTime::Seconds();
            if (Done)
            {
                if (!State || State->GetBuildRevision() != Rev) return Fail(TEXT("结束后发生额外提交"));
                return Now - Done > 2.;
            }
            if (Now - Start > 115.) return Fail(TEXT("等待超时"));
            const auto* Items = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State || !Book ||
                !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
                !Items || !Items->GetSnapshot().Revision) return false;
            Bag = &Items->GetSnapshot();
            Peer = nullptr;
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy && Pawn->GetPlayerState()) Peer = Pawn;
            if (!Peer && (Scene != EScene::Recovery || !bWriter)) return false;
            Player = Local->GetPlayerState()->GetPlayerId();
            if (Peer && Player == Peer->GetPlayerState()->GetPlayerId()) return false;
            Rev = State->GetBuildRevision();
            if (InitialStone == INDEX_NONE)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                InitialStone = Bag->Quantity(Inventory::Stone);
                const bool bMill = Scene == EScene::Mill || Scene == EScene::MillReady;
                if (InitialStone != (bMill ? 0 : Scene == EScene::Race ? 2 : Bag->MaterialLimit) || !Book->Sites().IsEmpty())
                    return Fail(TEXT("新服库存或原址不为空"));
                if (Scene == EScene::Capture || Scene == EScene::Reload)
                {
                    FString Profile;
                    FGuid Id;
                    if (!FParse::Value(FCommandLine::Get(), TEXT("GHBlueprintProfile="), Profile) ||
                        !FGuid::ParseExact(Profile, EGuidFormats::Digits, Id) || !Id.IsValid())
                        return Fail(TEXT("未指定隔离测试档位"));
                    auto Entries = FBlueprintLibrary().List();
                    if (Scene == EScene::Reload && bWriter)
                    {
                        FString Digest;
                        if (!FParse::Value(FCommandLine::Get(), TEXT("GHPreviousDigest="), Digest) ||
                            Entries.Num() != 1 || !Entries[0].Error.IsEmpty() || Entries[0].Name != TEXT("双层岗楼") ||
                            FString::Printf(TEXT("%u"), Entries[0].Digest) != Digest || Entries[0].Design.Parts.Num() != 8)
                            return Fail(TEXT("重开后未读到原非对称设计"));
                        Entry = MoveTemp(Entries[0]);
                    }
                    else if (!Entries.IsEmpty()) return Fail(TEXT("档位串用"));
                }
            }
            if (Registration)
            {
                if (Book->Completed() != Registration) return false;
                if (Scene == EScene::Capture && Step == 3)
                {
                    if (Book->Result() != EPlacement::Conflict || Book->Sites().Num() != 1)
                        return Fail(TEXT("乙拆除后仍能用旧选区登记原址"));
                }
                else if (Book->Result() != EPlacement::Ready || !Book->Handle().IsValid())
                    return Fail(*FString::Printf(TEXT("登记失败，结果=%d"), int32(Book->Result())));
                else Handle = Book->Handle();
                Registration = 0;
            }
            if (Expected.Operation)
            {
                const auto& Reply = Local->GetBuildReply();
                if (Reply.Operation != Expected.Operation || (Expected.bReplay && !Reply.bReplay)) return false;
                if (bRace)
                {
                    bWon = Reply.Result == EPlacement::Ready;
                    Expected.Result = bWon ? EPlacement::Ready : EPlacement::Stale;
                    Expected.PieceId = bWon ? 1 : 0;
                    bRace = false;
                }
                if (Reply.Action != Expected.Action || Reply.Result != Expected.Result || Reply.Revision != Expected.Revision ||
                    Reply.PieceId != Expected.PieceId || Reply.bReplay != Expected.bReplay)
                    return Fail(*FString::Printf(TEXT("回执结果/版本/编号/重放=%d/%d/%d/%d，预期=%d/%d/%d/%d"),
                        int32(Reply.Result), Reply.Revision, Reply.PieceId, int32(Reply.bReplay),
                        int32(Expected.Result), Expected.Revision, Expected.PieceId, int32(Expected.bReplay)));
                if (Reply.Action == EGHBuildAction::Blueprint || Reply.Action == EGHBuildAction::Rebuild)
                {
                    const bool bApplied = Reply.Result == EPlacement::Ready;
                    if (Reply.SiteId.IsValid() != bApplied || Reply.InventoryRevision <= 0)
                        return Fail(TEXT("整批回执携带了错误的原址或库存版本"));
                    if (Bag->Revision < Reply.InventoryRevision || (bApplied && Book->Sites().IsEmpty())) return false;
                    if (Bag->Revision != Reply.InventoryRevision || (bApplied && Book->Sites()[0].Id != Reply.SiteId))
                        return Fail(TEXT("回执与所属客户端库存或原址不符"));
                }
                Expected.Operation = 0;
            }
            if (Rev < Expected.Revision) return false;
            if (Scene != EScene::Race && !bWriter && (!Book->Sites().IsEmpty() || Book->Handle().IsValid()))
                return Fail(TEXT("旁观端收到了私人蓝图或原址"));
            const auto& Parts = State->GetHomePieces();
            switch (Scene)
            {
            case EScene::Capture: return Capture(Parts);
            case EScene::Reload: return Reload(Parts);
            case EScene::Race: return Race(Parts);
            case EScene::Place: return Place(Parts);
            case EScene::Recovery: return Recovery(Parts);
            case EScene::Rebuild: return Rebuild(Parts);
            case EScene::Collapse: return Collapse(Parts);
            case EScene::RootImpact:
            case EScene::Roots: return Roots(Parts);
            case EScene::Impact: return Impact(Parts);
            case EScene::Mill:
            case EScene::MillReady: return Mill(Parts);
            }
            return Fail(TEXT("未知测试"));
        }

        bool Register(const FBlueprintDesign& Design, const TArray<int32>& Ids = {})
        {
            Registration = Book->Register(Design, Ids, Ids.IsEmpty() ? 0 : 1);
            return Registration ? false : Fail(TEXT("登记请求未发出"));
        }

        EPlacement Preview(FConstructionPlan& Plan, FGHBuildRequest& Request, bool bMirror = false)
        {
            FGHBuildRequest Anchor;
            if (!FindEntrance(*Local, Peer, Anchor, Scene == EScene::Race, bWriter)) return EPlacement::Miss;
            return Book->Preview(Anchor.Eye, Anchor.Aim, Anchor.Turns, bMirror, true, 0, {}, Plan, Request);
        }

        bool Build(int32 Count, int32 Cost, bool bMirror = false)
        {
            FConstructionPlan Plan;
            FGHBuildRequest Request;
            const auto Result = Preview(Plan, Request, bMirror);
            if (Result != EPlacement::Ready || Request.Action != EGHBuildAction::Blueprint ||
                Request.BlueprintId != Handle || Plan.Added.Num() != Count || Plan.Cost.Required(GH::Inventory::Stone) != Cost)
                return Fail(*FString::Printf(TEXT("整批预览失败，结果=%d 编号=%d 件数=%d 费用=%d"),
                    int32(Result), Plan.Problem, Plan.Added.Num(), Plan.Cost.Required(GH::Inventory::Stone)));
            return Send(Request, 1, 1);
        }

        // 只模拟原址损失。选取仍走玩家射线，后续等真实建筑增量，不等待玩家建造回执。
        bool RequestLoss(const FGHBuildRequest& Request, int32 TargetId, int32 GroupId)
        {
            if (Request.Revision != Rev || Request.TargetId != TargetId || Request.GroupId != GroupId)
                return Fail(TEXT("战损目标或版本不符"));
            if (!NetworkChecks::SignalLoss(Request)) return Fail(TEXT("未能通知专服模拟战损"));
            Expected.Revision = Rev + 1;
            return false;
        }

        bool Remove(const FPiece& Piece)
        {
            FGHBuildRequest Request;
            FPiece Hit;
            const FVector Aim = (Piece.Pose().GetLocation() - Eye()).GetSafeNormal();
            if (Local->PreviewDismantle(Eye(), Aim, Hit, Request) != EPlacement::Ready || Hit.Id != Piece.Id)
                return Fail(TEXT("拆除未命中目标"));
            return RequestLoss(Request, Piece.Id, Piece.GroupId);
        }

        bool Repair(int32 Count, int32 Cost, int32 Root)
        {
            FConstructionPlan Plan;
            if (Book->Sites().Num() != 1) return Fail(TEXT("没有唯一可用的原址"));
            if (!Site.IsValid()) Site = Book->Sites()[0].Id;
            const auto Result = Book->Preview(Eye(), Local->GetActorForwardVector(), 0, false, false, 0, Site, Plan, Saved);
            if (Result != EPlacement::Ready || Saved.Action != EGHBuildAction::Rebuild ||
                Saved.BlueprintId != Site || Plan.Added.Num() != Count || Plan.Cost.Required(GH::Inventory::Stone) != Cost)
                return Fail(*FString::Printf(TEXT("原址预览失败，结果=%d 编号=%d 件数=%d 费用=%d"),
                    int32(Result), Plan.Problem, Plan.Added.Num(), Plan.Cost.Required(GH::Inventory::Stone)));
            return Send(Saved, Rev + 1, Root);
        }

        bool Capture(const TArray<FPiece>& Parts);
        bool Reload(const TArray<FPiece>& Parts);
        bool Race(const TArray<FPiece>& Parts);
        bool Place(const TArray<FPiece>& Parts);
        bool Traverse(const TArray<FPiece>& Parts);
        bool Recovery(const TArray<FPiece>& Parts);
        bool Rebuild(const TArray<FPiece>& Parts);
        bool Collapse(const TArray<FPiece>& Parts);
        bool Roots(const TArray<FPiece>& Parts);
        bool Impact(const TArray<FPiece>& Parts);
        bool Mill(const TArray<FPiece>& Parts);
    };

    bool FRun::Capture(const TArray<FPiece>& Parts)
    {
        // 甲手搭楼梯和单侧上柱。乙等登记完成后拆上柱，甲按采集顺序补回。
        FGHBuildRequest Request;
        FPiece PreviewPiece;
        if (Rev < 8)
        {
            if (!bWriter) return false;
            if (!Rev)
            {
                if (!FindEntrance(*Local, Peer, Request)) return Fail(TEXT("没有合适入口"));
                return Send(Request, 1, 1);
            }
            const auto& Floor = Parts[0].Floor;
            if (Rev < 6)
            {
                constexpr int32 Slots[] = {0, 3, 1, 2, 0};
                const auto Kind = Rev == 5 ? EPart::StairDeck : EPart::Post;
                if (Local->PreviewBuild(Floor.TransformPosition(FVector(60,30,195)), -Floor.GetUnitAxis(EAxis::Z),
                    Kind, Slots[Rev-1], PreviewPiece, Request) != EPlacement::Ready || PreviewPiece.Slot != Slots[Rev-1])
                    return Fail(TEXT("下层柱或楼板预览失败"));
            }
            else
            {
                const FVector Aim = (Floor.TransformPosition(FVector(-200,0,303)) - Eye()).GetSafeNormal();
                if (Local->PreviewBuild(Eye(), Aim, Rev == 6 ? EPart::Stairs : EPart::Post, 0, PreviewPiece, Request,
                    false, 0, Rev == 6 ? 0 : 6, Rev == 6 ? INDEX_NONE : 2) != EPlacement::Ready ||
                    PreviewPiece.HostId != 6) return Fail(TEXT("楼梯或上柱预览失败"));
            }
            return Send(Request, Rev + 1, Rev + 1);
        }
        if (Rev == 8)
        {
            if (!bWriter)
            {
                if (Peer->HeldItem() != EGHHeldItem::Sword) return false;
                if (!FBlueprintLibrary().List().IsEmpty()) return Fail(TEXT("乙读到了甲的档位"));
                return Remove(Parts[7]);
            }
            if (!Step)
            {
                const TArray<int32> Ids{1,2,3,4,5,6,7,8};
                FBlueprintDesign Design;
                TArray<FPiece> Built;
                FString Error;
                if (CaptureBlueprint(Parts, Ids, 1, Design, Built) != EPlacement::Ready ||
                    Design.Parts.Num() != 8 || Built.Num() != 8 ||
                    !FBlueprintLibrary().Save(Entry, TEXT("双层岗楼"), Design, Error))
                    return Fail(*FString::Printf(TEXT("手搭采集或保存失败 %s"), *Error));
                Step = 1;
                return Register(Design, Ids);
            }
            if (Step == 1)
            {
                if (Book->Sites().Num() != 1) return Fail(TEXT("首次采集缺少原址"));
                Site = Book->Sites()[0].Id;
                FBlueprintDesign Subset;
                TArray<FPiece> Built;
                // 保留下层和楼梯，避免未选楼梯遮挡采集射线。只排除上柱。
                const TArray<int32> Lower{1,2,3,4,5,6,7};
                if (CaptureBlueprint(Parts, Lower, 1, Subset, Built) != EPlacement::Ready)
                    return Fail(TEXT("下层子集采集失败"));
                Step = 4;
                return Register(Subset, Lower);
            }
            if (Step == 4)
            {
                if (Book->Sites().Num() != 2 || Book->Sites().Last().Id == Site)
                    return Fail(TEXT("重叠原址登记顺序错误"));
                Step = 5;
                return Register(Entry.Design, {1,2,3,4,5,6,7,8});
            }
            if (Step == 5)
            {
                if (Book->Sites().Num() != 2 || Book->Sites().Last().Id != Site)
                    return Fail(TEXT("重复采集未复用并优先选择原址"));
                Step = 6;
                Book->Forget(Book->Sites()[0].Id);
                return false;
            }
            if (Step == 6 && Book->Sites().Num() == 1)
            {
                Local->Equip(EGHHeldItem::Sword);
                Step = 2;
            }
            return false;
        }
        if (Rev == 9)
        {
            if (!bWriter) return false;
            if (Step == 2)
            {
                ++Step;
                return Register(Entry.Design, {1,2,3,4,5,6,7,8});
            }
            return Repair(1, 0, 1);
        }
        if (Rev != 10 || Parts.Num() != 9 || !Parts[7].bRemoved || Parts[7].Body.IsValid() ||
            !Parts[8].Fixed() || Parts[8].Id != 9 || Parts[8].HostId != 6 || Parts[8].Rotation != 6 ||
            !Parts[8].Pose().Equals(Parts[7].Pose(), .1)) return Fail(TEXT("采集原址补建错位或沿用旧件"));
        if (bWriter)
        {
            if (Book->Sites()[0].Revision != 2) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkBlueprint private handle=%s site=%s digest=%u"),
                *Handle.ToString(EGuidFormats::Digits), *Site.ToString(EGuidFormats::Digits), Entry.Digest);
        }
        return Finish();
    }

    bool FRun::Reload(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid()) return Register(Entry.Design);
            FConstructionPlan Plan;
            if (!Step && Preview(Plan, Saved) != EPlacement::Ready) return Fail(TEXT("读档后的设计无法预览"));
            if (Step < 2)
            {
                // 仅在原玩家进程提交上一服的真实句柄与原址，旁观端不接触这些值。
                FString OldId;
                auto Request = Saved;
                if (!FParse::Value(FCommandLine::Get(), Step ? TEXT("GHPreviousSite=") : TEXT("GHPreviousBlueprint="), OldId) ||
                    !FGuid::ParseExact(OldId, EGuidFormats::Digits, Request.BlueprintId))
                    return Fail(TEXT("缺少上轮句柄"));
                if (Step)
                {
                    Request.Action = EGHBuildAction::Rebuild;
                    Request.SiteRevision = 2;
                }
                ++Step;
                return Send(Request, 0, 0, EPlacement::Stale);
            }
            if (!Book->Sites().IsEmpty()) return Fail(TEXT("上轮原址跨服生效"));
            return Send(Saved, 1, 1);
        }
        if (Parts.Num() != 8 || !Parts.ContainsByPredicate([](const FPiece& Piece)
            { return Piece.Kind == EPart::Post && Piece.Level == 1 && Piece.Slot == 2 && Piece.Rotation == 6 &&
                Piece.HostId && Piece.Fixed() && Piece.Body.IsValid(); })) return Fail(TEXT("读档后上柱或朝向丢失"));
        if (bWriter)
        {
            if (Book->Sites().Num() != 1) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkBlueprint private handle=%s site=%s digest=%u"),
                *Handle.ToString(EGuidFormats::Digits), *Book->Sites()[0].Id.ToString(EGuidFormats::Digits), Entry.Digest);
        }
        return Finish();
    }

    bool FRun::Race(const TArray<FPiece>& Parts)
    {
        if (Step == 0)
        {
            auto Expensive = BlueprintPreset(1);
            auto& Door = Expensive.Parts[7];
            Door.bDoorFrame = false;
            Door.bStone = true;
            Door.WallDefinitionId = DefaultStoneWall;
            Door.Cells.Reset();
            Door.WallId = 0;
            ++Step;
            return Register(Expensive);
        }
        if (Step == 1)
        {
            FConstructionPlan Plan;
            FGHBuildRequest Request;
            const auto Result = Preview(Plan, Request);
            if (Result != EPlacement::Shortage || Plan.Cost.Required(GH::Inventory::Stone) != 3 || Request.BlueprintId != Handle)
                return Fail(*FString::Printf(TEXT("缺一份石材未拒绝，结果=%d 费用=%d"), int32(Result), Plan.Cost.Required(GH::Inventory::Stone)));
            ++Step;
            return Send(Request, 0, 0, EPlacement::Shortage);
        }
        if (Step == 2)
        {
            if (Spent() || Rev || !Book->Sites().IsEmpty()) return Fail(TEXT("拒绝前发生扣料或发布"));
            ++Step;
            return Register(BlueprintPreset(1));
        }
        if (Step == 3)
        {
            FConstructionPlan Plan;
            if (Preview(Plan, Saved) != EPlacement::Ready || Plan.Cost.Required(GH::Inventory::Stone) != 2)
                return Fail(TEXT("两份石材不能建双墙前哨"));
            UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintRace target=%s turns=%d"), *Saved.ExpectedFloor.ToString(), int32(Saved.Turns));
            auto Fake = Saved;
            Fake.BlueprintId = FGuid::NewGuid();
            ++Step;
            return Send(Fake, 0, 0, EPlacement::Stale);
        }
        if (Step == 4)
        {
            Local->Equip(EGHHeldItem::Sword);
            ++Step;
        }
        if (Step == 5)
        {
            if (Peer->HeldItem() == EGHHeldItem::Empty) return false;
            bRace = true;
            ++Step;
            const bool Failed = Send(Saved, 1, 1);
            Operation = Expected.Operation;
            return Failed;
        }
        if (Rev != 1 || Parts.Num() != 13 || !Parts[5].bStone || !Parts[6].bStone)
            return Fail(TEXT("抢建结果缺件或重复"));
        if (Spent() != (bWon ? 2 : 0) || Book->Sites().Num() != int32(bWon)) return false;
        if (Step == 6)
        {
            ++Step;
            return Send(Saved, 1, bWon ? 1 : 0, bWon ? EPlacement::Ready : EPlacement::Stale, Operation);
        }
        if (Step == 7)
        {
            // 先发一笔新请求，避免把上一条同号回执误作改参后的结果。
            ++Step;
            return Send(Saved, 1, 0, EPlacement::Stale);
        }
        if (Step == 8)
        {
            auto Changed = Saved;
            Changed.bMirror = !Changed.bMirror;
            ++Step;
            return Send(Changed, 1, 0, EPlacement::Invalid, Operation);
        }
        return Finish();
    }

    bool FRun::Traverse(const TArray<FPiece>& Parts)
    {
        // 首先甲上楼，乙看到甲在洞口板站稳才回信。甲下楼让开后，乙走同一路线，甲检查乙的落脚面。
        const auto& Floor = Parts[0].Floor;
        const auto& Deck = Parts[8];
        if (bWriter && Walk == 12)
        {
            if (Peer->HeldItem() == EGHHeldItem::Drill && Standing(*Peer, Deck) &&
                Local->HeldItem() != EGHHeldItem::Drill) Local->Equip(EGHHeldItem::Drill);
            return Peer->HeldItem() == EGHHeldItem::Shovel && Local->HeldItem() == EGHHeldItem::Drill &&
                Floor.InverseTransformPosition(Peer->GetActorLocation()).X < -260;
        }
        if (!bWriter && Walk == 0)
        {
            if (Peer->HeldItem() == EGHHeldItem::Sword && Standing(*Peer, Deck) &&
                Local->HeldItem() != EGHHeldItem::Sword) Local->Equip(EGHHeldItem::Sword);
            if (Peer->HeldItem() != EGHHeldItem::Shovel) return false;
        }
        if (Walk == 12) return true;
        const FVector2D Route[] = {
            {-285,0}, {-136,0}, {-136,54}, {116,54}, {116,-54}, {-143,-54},
            {116,-54}, {116,54}, {-136,54}, {-136,0}, {-285,0}, {-335,bWriter ? 210. : -140.}
        };
        if (!Approach(*Local, Floor, Route[Walk].X, Route[Walk].Y)) return false;
        if ((Walk == 2 || Walk == 8) && !Standing(*Local, Parts[0])) return false;
        if ((Walk == 3 || Walk == 4 || Walk == 6 || Walk == 7) && !Standing(*Local, Parts[9])) return false;
        if (Walk == 5)
        {
            if (!Standing(*Local, Deck)) return false;
            const auto Ready = bWriter ? EGHHeldItem::Sword : EGHHeldItem::Drill;
            if (Local->HeldItem() != Ready) Local->Equip(Ready);
            if (Peer->HeldItem() != Ready) return false;
        }
        UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintPlace walk player=%d step=%d position=%s"), Player, Walk,
            *Floor.InverseTransformPosition(Local->GetActorLocation()).ToString());
        if (++Walk == UE_ARRAY_COUNT(Route)) Local->Equip(EGHHeldItem::Shovel);
        return false;
    }

    bool FRun::Place(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid())
            {
                auto Mixed = BlueprintPreset(1);
                Mixed.Parts[5].Surface = EGHWallSurface::Steel;
                Mixed.Parts[5].WallDefinitionId = 9009;
                Mixed.Parts[6].Surface = EGHWallSurface::Gabion;
                Mixed.Parts[6].WallDefinitionId = 9011;
                return Register(Mixed);
            }
            FConstructionPlan Plan;
            FGHBuildRequest Request;
            if (Preview(Plan, Request, true) != EPlacement::Ready || Plan.Added.Num() != 13 ||
                Request.BlueprintId != Handle || Request.Action != EGHBuildAction::Blueprint ||
                Request.WallCatalogVersion != State->GetWallCatalog().Version ||
                Plan.Cost.Required(Inventory::Stone) != 2 || Plan.Cost.Required(Inventory::Metal) != 3 ||
                Plan.Cost.Required(Inventory::IronOre) != 1) return Fail(TEXT("混合蓝图缺少完整报价"));
            if (!bCheckedPrice)
            {
                bCheckedPrice = true;
                Request.WallCatalogVersion ^= 1;
                return Send(Request, 0, 0, EPlacement::Stale);
            }
            return Send(Request, 1, 1);
        }
        if (Rev != 1 || Parts.Num() != 13 || !Parts[7].bDoorFrame || Parts[7].Slot != 2 || Parts[6].Slot != 3 ||
            Parts[8].Kind != EPart::StairDeck || Parts[9].Kind != EPart::Stairs || !Parts[9].bLeftStairs ||
            !Parts[8].Supports(Parts[9]) || Parts[12].Kind != EPart::Roof)
            return Fail(TEXT("镜像前哨布局或楼梯方向错误"));
        for (const auto& Part : Parts)
            if (!Part.Fixed() || !Part.Body.IsValid()) return Fail(TEXT("整批提交缺少静态构件"));
        if (bWriter && (Spent() != 2 || Book->Sites().Num() != 1)) return false;
        if (Parts[5].WallDefinitionId != 9009 || Parts[6].WallDefinitionId != 9011 ||
            Parts[5].Surface != EGHWallSurface::Steel || Parts[6].Surface != EGHWallSurface::Gabion ||
            Bag->MaterialLimit - Bag->Quantity(Inventory::Metal) != (bWriter ? 3 : 0) ||
            Bag->MaterialLimit - Bag->Quantity(Inventory::IronOre) != (bWriter ? 1 : 0))
            return Fail(TEXT("混合蓝图材质、方案或实际扣料错误"));
        if (bWriter && (Book->Sites()[0].Built.Num() != 13 ||
            Book->Sites()[0].Built[5].WallDefinitionId != 9009 || Book->Sites()[0].Built[6].WallDefinitionId != 9011))
            return Fail(TEXT("原址缺少加固配方"));
        if (!Step)
        {
            const auto& Floor = Parts[0].Floor;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(BlueprintDoor), false, Local);
            Query.AddIgnoredActor(Peer);
            FHitResult Hit;
            auto Trace = [&](FVector From, FVector To, const FPiece& Target)
            {
                return Local->GetWorld()->LineTraceSingleByChannel(Hit, Floor.TransformPosition(From),
                    Floor.TransformPosition(To), ECC_Visibility, Query) &&
                    Target.Owns(Cast<UGHBuildingBox>(Hit.GetComponent()));
            };
            if (Local->GetWorld()->LineTraceTestByChannel(Floor.TransformPosition(FVector(-255,0,120)),
                    Floor.TransformPosition(FVector(-130,0,120)), ECC_Visibility, Query) ||
                !Trace(FVector(-255,150,120), FVector(-130,150,120), Parts[7]) ||
                !Trace(FVector(5,54,350), FVector(5,54,0), Parts[9]))
                return Fail(TEXT("门洞、门框或镜像梯碰撞错误"));
            ++Step;
        }
        return Traverse(Parts) ? Finish() : false;
    }

    // 一面石墙便于精确核对每次账单，另留一根带伤柱用于核对补墙不修复原件。
    static FBlueprintDesign Outpost(bool bPost)
    {
        const auto Full = BlueprintPreset(1);
        FBlueprintDesign Result;
        Result.Parts.Add(Full.Parts[0]);
        if (bPost)
        {
            auto& Post = Result.Parts.Add_GetRef(Full.Parts[3]);
            Post.Id = 2;
        }
        auto& Wall = Result.Parts.Add_GetRef(Full.Parts[5]);
        Wall.Id = Result.Parts.Num();
        return Result;
    }

    bool FRun::Recovery(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid()) return Register(Outpost(false));
            return Build(2, 1);
        }
        if (bWriter)
        {
            if (Book->Sites().Num() != 1) return false;
            if (Rev == 1 && Spent() == 1) return Remove(Parts[1]);
            if (Rev == 2) return Repair(1, 1, 1);
            if (Rev == 3 && Spent() == 2 && Book->Sites()[0].Revision == 2)
            {
                if (!Step)
                {
                    UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintRecovery ready"));
                    ++Step;
                }
                if (Peer && Peer->HeldItem() == EGHHeldItem::Sword) return Remove(Parts[2]);
            }
            if (Rev == 4) return Repair(1, 1, 1);
            if (Rev != 5 || Spent() != 3 || Book->Sites()[0].Revision != 3) return false;
            if (!Peer || Peer->HeldItem() != EGHHeldItem::Drill) return false;
        }
        else if (!Step)
        {
            if (Rev != 3 || Parts.Num() != 3 || !Parts[1].bRemoved || !Parts[2].Fixed() || !Parts[2].bStone ||
                State->GetBuildRecoveryCount()) return Fail(TEXT("晚加入缺少首轮补建结果"));
            Original = Parts[0].Body;
            State->SkipNextBuildDeltaForTest(true);
            Local->Equip(EGHHeldItem::Sword);
            ++Step;
            return false;
        }
        else if (Rev < 5) return false;
        if (Parts.Num() != 4 || !Parts[2].bRemoved || !Parts[3].bStone || !Parts[3].Fixed() ||
            !Parts[3].Pose().Equals(Parts[1].Pose(), .1) || !NetworkChecks::StaticScene(*State, 2))
            return Fail(TEXT("恢复后石墙或静态碰撞不符"));
        if (!bWriter)
        {
            if (State->GetBuildRecoveryCount() != 1 || !State->ReplaySkippedBuildDeltaForTest() ||
                State->GetBuildRevision() != 5 || Original != Parts[0].Body || !Parts[3].Fixed())
                return Fail(TEXT("补快照或重发旧增量改变了现场"));
            UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintRecovery recovered=5 ignored=4"));
            Local->Equip(EGHHeldItem::Drill);
        }
        return Finish();
    }

    bool FRun::Rebuild(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid()) return Register(Outpost(true));
            return Build(3, 1);
        }
        if (Parts.Num() < 3 || Parts[1].Slot != 2 || !Parts[2].bStone) return Fail(TEXT("原始设计不符"));
        if (Rev < 8 && !bWriter) return false;
        if (bWriter && Book->Sites().Num() != 1) return false;
        if (Rev == 1)
        {
            if (Spent() != 1) return false;
            Original = Parts[1].Body;
            FPiece Post;
            FGHBuildRequest Request;
            if (Local->PreviewJoint(Eye(), (Parts[1].Pose().GetLocation() - Eye()).GetSafeNormal(),
                0, Post, Request) != EPlacement::Ready || Post.Id != 2) return Fail(TEXT("无法制造局部柱脚战损"));
            return Send(Request, 2, 2);
        }
        if (Rev == 2) return Remove(Parts[2]);
        if (Rev == 3) return Repair(1, 1, 1);
        if (Rev == 4)
        {
            const auto& Record = Book->Sites()[0];
            if (Spent() != 2 || Record.Revision != 2) return false;
            if (Parts.Num() != 4 || !Parts[2].bRemoved || !Parts[3].bStone || !Parts[3].Fixed() ||
                !Parts[3].Pose().Equals(Parts[2].Pose(), .1) || Parts[1].JointDamageA != 50 ||
                Original != Parts[1].Body || !NetworkChecks::StaticScene(*State, 3) || Record.Built[2].Id != 4)
                return Fail(TEXT("局部重建时改动原件或丢失战损"));
            if (!Step)
            {
                auto Stale = Saved;
                Stale.Revision = Rev;
                Stale.InventoryRevision = Bag->Revision;
                ++Step;
                return Send(Stale, Rev, 0, EPlacement::Stale);
            }
            if (Step == 1)
            {
                FConstructionPlan Plan;
                FGHBuildRequest Request;
                if (Book->Preview(Eye(), Local->GetActorForwardVector(), 0, false, false, 0, Site, Plan, Request) !=
                    EPlacement::NoChange || !Plan.Added.IsEmpty()) return Fail(TEXT("无差异重复施工"));
                ++Step;
                return Send(Request, Rev, 0, EPlacement::NoChange);
            }
            return Remove(Parts[3]);
        }
        // 从上到下清空，再补全部，防止旧件或旧伤势在同一位置复活。
        if (Rev == 5) return Remove(Parts[1]);
        if (Rev == 6) return Remove(Parts[0]);
        if (Rev == 7) return Repair(3, 1, 5);
        if (bWriter && (Spent() != 3 || Book->Sites()[0].Revision != 3)) return false;
        if (Rev != 8 || Parts.Num() != 7 || Parts[5].JointDamageA || !Parts[6].bStone ||
            !NetworkChecks::StaticScene(*State, 3)) return Fail(TEXT("整根重建残留旧碰撞或伤势"));
        for (int32 I = 0; I < 3; ++I)
            if (!Parts[I].bRemoved || Parts[4+I].Id != 5+I || Parts[4+I].FloorId != 5 ||
                !Parts[4+I].Pose().Equals(Parts[I].Pose(), .1)) return Fail(TEXT("整根重建编号复用或顶面漂移"));
        return Finish();
    }

    bool FRun::Collapse(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid()) return Register(BlueprintPreset(0));
            return Build(4, 0);
        }
        if (Parts.Num() != 4 || Parts[3].Kind != EPart::Deck || !Parts[0].Fixed() || !Parts[1].Fixed())
            return Fail(TEXT("双柱平台缺件"));
        const auto& Post = Parts[2];
        const int32 Hits = Rev - 1;
        if (Post.JointDamageA != FMath::Min(100, Hits*50) || Post.JointDamageB != FMath::Max(0, (Hits-2)*50))
            return Fail(TEXT("双孔损伤顺序异常"));
        if (Prediction.IsEmpty() && Rev < 5)
        {
            // 预告最后一孔断裂后的组，不能直接使用事后复制过来的分组。
            auto Broken = Parts;
            Broken[2].JointDamageA = Broken[2].JointDamageB = 100;
            Prediction = DetachedGroups(Broken, 1);
            if (Prediction.IsEmpty()) return Fail(TEXT("未预测到断柱连锁"));
            Local->Equip(EGHHeldItem::Sword);
        }
        if (Rev < 5)
        {
            if (!Post.Fixed() || !Parts[3].Fixed() || !NetworkChecks::StaticScene(*State, 4))
                return Fail(TEXT("一孔仍完好却提前脱落"));
            if (!bWriter || Peer->HeldItem() != EGHHeldItem::Sword) return false;
            FPiece Target;
            FGHBuildRequest Request;
            if (Local->PreviewJoint(Eye(), (Post.Pose().GetLocation()-Eye()).GetSafeNormal(), uint8(Hits/2),
                Target, Request) != EPlacement::Ready || Target.Id != Post.Id)
                return Fail(TEXT("没有命中目标柱脚"));
            return Send(Request, Rev+1, Post.Id);
        }
        if (Rev != 5 || !NetworkChecks::StaticScene(*State, 2) || Post.Fixed() || Parts[3].Fixed())
            return Fail(TEXT("最后一孔断裂没有正确移交楼板"));
        int32 Groups = 0, Members = 0;
        for (auto* Group : TActorRange<AGHBuildingDebris>(Local->GetWorld()))
        {
            if (!Group->IsActiveGroup()) continue;
            const auto* Predicted = Prediction.FindByPredicate([&](const auto& Ids)
                { return Ids.Contains(Group->GetGroupId()); });
            if (!Predicted) return Fail(TEXT("出现预测外的残件组"));
            double Movement = 0.;
            if (!NetworkChecks::Shape(*Group, Parts, Predicted->Num(), Movement)) return false;
            for (const auto& Member : Group->GetMembers())
                if (!Predicted->Contains(Member.Id)) return Fail(TEXT("脱落成员与预测不一致"));
            ++Groups;
            Members += Predicted->Num();
        }
        if (Groups != Prediction.Num() || Members != 2) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintCollapse groups=%d members=%d"), Groups, Members);
        return Finish();
    }

    bool FRun::Roots(const TArray<FPiece>& Parts)
    {
        using namespace GH::Planet;
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid())
            {
                FBlueprintDesign Design;
                const auto Platform = BlueprintPreset(0);
                for (int32 I = 0; I < 4; ++I)
                {
                    auto& Root = Design.Parts.Add_GetRef(Platform.Parts[0]);
                    Root.Id = Root.FloorId = I + 1;
                    Root.Floor = FTransform(FVector(400 * (I%2), 400 * (I/2), 0));
                }
                auto& Post = Design.Parts.Add_GetRef(Platform.Parts[2]);
                Post.Id = 5;
                auto& Wall = Design.Parts.AddDefaulted_GetRef();
                Wall.Kind = EPart::Wall;
                Wall.Id = 6;
                Wall.FloorId = 1;
                Wall.Slot = 2;
                return Register(Design);
            }

            // 等两名玩家落地，避免下落过程改变选址基准。
            if (!Local->GetCharacterMovement()->IsMovingOnGround() ||
                !Peer->GetCharacterMovement()->IsMovingOnGround() ||
                !Local->GetVelocity().IsNearlyZero(1.) || !Peer->GetVelocity().IsNearlyZero(1.)) return false;
            // 四块地基共用顶面。在实际地形上寻找四根均可见且前缘可挖的位置。
            const FVector Mid = (Local->GetActorLocation()+Peer->GetActorLocation())*.5;
            const FVector Up = (Mid-HomeCenter).GetSafeNormal();
            const auto Side = Peer->GetActorLocation()-Local->GetActorLocation();
            // 两个出生点分配顺序与玩家 ID 无关。固定从低 Y 一侧找测试坡面，
            // 避免换边后在另一片岩土上只挖掉个别支点。
            const FVector Axis = Up.Cross(Side).GetSafeNormal();
            const FVector Across = Axis.X < 0 ? Axis : -Axis;
            for (int32 Angle = 0; Angle < 360; Angle += 30)
            for (double Distance : {490., 420., 550.})
            {
                const FVector Front = Across.RotateAngleAxis(Angle, Up);
                const FVector From = Mid + Front * Distance + Up*200;
                FPiece Base;
                FGHBuildRequest Request;
                if (Local->PreviewBuild(From, -Up, EPart::Foundation, 0, Base, Request, true) != EPlacement::Ready) continue;
                const auto LocalFront = Base.Floor.InverseTransformVector(Front);
                const int32 Turns = (24+FMath::RoundToInt(FMath::Atan2(LocalFront.Y,LocalFront.X)*12/UE_PI)) % 24;
                for (int32 Lift : {0, 1, 3, 5})
                {
                    FConstructionPlan Plan;
                    if (Book->Preview(From,-Up,Turns,false,true,Lift,{},Plan,Request) != EPlacement::Ready) continue;
                    const auto& Floor = Plan.Added[0].Floor;
                    FHitResult Hit;
                    if (Local->TraceBrush(FTerrainBrush(ETool::Dig,5), Floor.TransformPosition(FVector(-235,0,130)),
                        -Floor.GetUnitAxis(EAxis::Z), Hit) != EBrushResult::Ready) continue;
                    return Send(Request, 1, 1);
                }
            }
            return Fail(TEXT("没有可同时承载四根的地点"));
        }
        if (Parts.Num() != 6) return Fail(TEXT("多根设计未一次提交"));
        const auto& Floor = Parts[0].Floor;
        for (int32 I=0; I<4; ++I)
        {
            const auto& Root = Parts[I];
            const FVector Offset(400 * (I%2), 400 * (I/2), 0);
            if (Root.Id != I+1 || Root.FloorId != Root.Id || Root.Kind != EPart::Foundation ||
                !Floor.InverseTransformPosition(Root.Floor.GetLocation()).Equals(Offset,.05) ||
                ((Rev == 1 || (I && Rev == 2)) && (!Root.Fixed() || !Root.Contacts)))
                return Fail(TEXT("相邻地基相对位置、编号或接地信息异常"));
        }
        if (Rev == 1)
        {
            if (!NetworkChecks::StaticScene(*State, 6)) return Fail(TEXT("多根初始碰撞缺失"));
            if (!bWriter)
            {
                if (!Step)
                {
                    Local->Equip(EGHHeldItem::Sword);
                    ++Step;
                }
                return false;
            }
            if (Step || Peer->HeldItem() != EGHHeldItem::Sword) return false;
            const FVector From = Floor.TransformPosition(FVector(-235,0,130));
            const FVector Aim = -Floor.GetUnitAxis(EAxis::Z);
            FHitResult Hit;
            if (Local->TraceBrush(FTerrainBrush(ETool::Dig,5), From, Aim, Hit) != EBrushResult::Ready)
                return Fail(TEXT("无法挖掘前缘"));
            Local->Equip(EGHHeldItem::Drill);
            // 施工和挖土是两笔不同的账。用相同地形独立计算本次挖掘的石材收入。
            FTerrainBrush Brush(ETool::Dig, 5);
            Brush.Tune(Local->GetWorld());
            const auto Harvest = State->GetHomeTerrain()->PlanBrush(Brush, (Hit.ImpactPoint-HomeCenter)/100., Aim, MAX_int32);
            HarvestStone = Harvest.Amounts[Inventory::Stone];
            UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintRoots harvest=%d before=%d"), HarvestStone, InitialStone);
            Local->ServerEditTerrain(uint8(ETool::Dig), From, Aim, Hit.ImpactPoint, Bag->Revision, 5);
            ++Step;
            return false;
        }
        if (State->GetTerrainRevision() != 1) return false;
        const bool bChain = Scene == EScene::RootImpact;
        if ((!bChain && Rev != 2) || Parts[0].GroupId != 1 || Parts[4].GroupId != 1 || Parts[5].GroupId != 1)
            return Fail(TEXT("单根失支影响相邻根或遗漏本根成员"));
        int32 Fixed = 0;
        for (int32 I=0; I<4; ++I)
        {
            const auto& Root = Parts[I];
            if (Root.Fixed())
            {
                ++Fixed;
                continue;
            }
            if (Root.GroupId != Root.Id) return Fail(TEXT("不同地基误合并刚体"));
            const auto* Group = State->GetHomeScene()->FindDebris(Root.Id);
            double Movement = 0.;
            if (!Group || !Group->IsActiveGroup() ||
                !NetworkChecks::Shape(*Group, Parts, I ? 1 : 3, Movement)) return false;
        }
        if (!NetworkChecks::StaticScene(*State, Fixed)) return Fail(TEXT("残件和静态地基重复碰撞"));
        if (Spent()) return false;
        // 第二轮使用正常撞击门槛，必须观察到真实的后续撞击。脚本按权威记录重算每一版。
        if (bChain && (Rev < 3 || Fixed >= 3)) return false;
        UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintRoots fixed=%d harvested=%d after=%d"),
            Fixed, HarvestStone, Bag->Quantity(Inventory::Stone));
        return Finish();
    }

    bool FRun::Impact(const TArray<FPiece>& Parts)
    {
        if (!Rev)
        {
            if (!bWriter) return false;
            if (!Handle.IsValid())
            {
                auto Design = Outpost(false);
                Design.Parts[1].bStone = false;
                Design.Parts[1].WallDefinitionId = 0;
                return Register(Design);
            }
            return Build(2, 0);
        }
        if (Parts.Num() != 2 || !Parts[0].Fixed()) return Fail(TEXT("绞盘地基丢失"));
        const auto& Cable = (bWriter ? Peer : Local)->GetWinch();
        if (Rev == 1)
        {
            if (bWriter || Step == 3 || Cable.Serial != Step) return false;
            const auto& Floor = Parts[0].Floor;
            const auto& Pose = Parts[1].Pose();
            FGHBuildRequest Request;
            if (!Step)
            {
                if (Local->PreviewWinch(Floor.TransformPosition(FVector(-160,0,100)), -Floor.GetUnitAxis(EAxis::Z),
                    Request) != EPlacement::Ready || Request.TargetId != 1) return Fail(TEXT("绞盘无法挂地基"));
                ++Step;
                return Send(Request, 1, 1);
            }
            if (Step == 1)
            {
                const auto X = Pose.GetUnitAxis(EAxis::X);
                if (Local->PreviewWinch(Pose.GetLocation()-X*145, X, Request) != EPlacement::Ready ||
                    Request.TargetId != 2) return Fail(TEXT("绞盘无法挂墙"));
                ++Step;
                return Send(Request, 1, 2);
            }
            ++Step;
            Expected = {Local->SubmitWinchControl(EGHBuildAction::Reel), 0, 1, EPlacement::Ready, false, EGHBuildAction::Reel};
            return Expected.Operation ? false : Fail(TEXT("绞盘没有开始收绳"));
        }
        if (Rev != 2 || Parts[1].GroupId != 2 || Parts[1].BrokenSupports != TArray<int32>{1} ||
            !NetworkChecks::StaticScene(*State, 1)) return Fail(TEXT("同一步撞击与超载断边不唯一"));
        const auto* Group = State->GetHomeScene()->FindDebris(2);
        double Movement = 0.;
        if (!Group || !Group->IsActiveGroup() || !NetworkChecks::Shape(*Group, Parts, 1, Movement) ||
            !Cable.bReeling || Cable.B.GroupId != 2) return false;
        return Finish();
    }

    bool FRun::Mill(const TArray<FPiece>& Parts)
    {
        // 两轮分别在加工中、完工后失支。夹具只负责产生一次跨物理步的撞击。
        const bool bReady = Scene == EScene::MillReady;
        auto* Journey = Local->GetController()->FindComponentByClass<UGHJourney>();
        if (!Journey || !Bag->Layout.Version) return false;
        const auto& Journal = Journey->State();
        if (!bWriter)
        {
            if (Rev != 4 || Peer->HeldItem() != EGHHeldItem::Drill) return false;
            if (Journal.Mill || Journal.Order != EGHOrder::Idle || Bag->Quantity(Inventory::Plank))
                return Fail(TEXT("旁观端收到了他人工单或产物"));
            return Finish();
        }
        if (Job)
        {
            const auto& Reply = Journey->Last();
            if (Reply.Id != Job || Journal.Revision < Reply.Revision || Bag->Revision < Reply.Inventory ||
                Bag->Layout.Version < Reply.Layout) return false;
            if (Reply.bReplay || Reply.Result != (Step == 8 ? EGHResult::NotReady : EGHResult::Success))
                return Fail(*FString::Printf(TEXT("工单请求 %d 裁决 %d"), int32(Reply.Action), int32(Reply.Result)));
            Job = 0;
        }
        auto Act = [&](EGHAction Action)
        {
            ++Step;
            Job = Journey->Send(Action);
            return Job ? false : Fail(TEXT("工单请求未发送"));
        };
        if (Step == 0) return Act(EGHAction::Open);
        if (!IsValid(Journal.Camp)) return false;
        if (Step == 1) return Act(EGHAction::Harvest);
        if (Step == 2)
        {
            if (!Handle.IsValid())
            {
                auto Design = BlueprintPreset(0);
                Design.Parts.SetNum(1);
                return Register(Design);
            }
            if (!Rev) return Build(1, 0);
            if (Book->Sites().Num() != 1) return false;
            return Act(EGHAction::BuildMill);
        }
        if (Step == 3)
        {
            if (!IsValid(Journal.Mill)) return false;
            if (Journal.Mill->FloorId != 1 || Bag->Quantity(Inventory::Wood) != 2)
                return Fail(TEXT("锯木厂建造成本或归属异常"));
            return Act(EGHAction::Start);
        }
        FGHBuildRequest Request;
        if (Step == 4)
        {
            if (bReady && Journal.Order == EGHOrder::Running) return false;
            if (Journal.Order != (bReady ? EGHOrder::Ready : EGHOrder::Running) || Bag->Quantity(Inventory::Wood))
                return Fail(TEXT("失支前工单阶段或原料错误"));
            if (Rev != 1 || Parts.Num() != 1 || Parts[0].Id != 1 || !Parts[0].Fixed())
                return Fail(TEXT("工单地基未就绪"));
            const auto& Target = Parts[0];
            // 工单和设施分开复制。等保护同步后，仍将本地拦截的同一命中送到专服。
            if (CheckDismantle(*Local->GetWorld(), Target) != EPlacement::MillInUse) return false;
            const auto Up = Target.Floor.GetUnitAxis(EAxis::Z);
            const FVector From = Target.Floor.GetLocation() + Up * 150;
            Planet::FTerrainBrush Brush(Planet::ETool::Dig, 6);
            Brush.Tune(Local->GetWorld());
            FHitResult Hit;
            if (Local->TraceBrush(Brush, From, -Up, Hit) != Planet::EBrushResult::Blocked ||
                !Target.Owns(Cast<UGHBuildingBox>(Hit.GetComponent()))) return Fail(TEXT("钻机未命中受保护的厂房地基"));
            Local->Equip(EGHHeldItem::Drill);
            if (Local->HeldItem() != EGHHeldItem::Drill) return Fail(TEXT("未能装备钻机"));
            Local->ServerEditTerrain(uint8(Brush.Tool), From, -Up, Hit.ImpactPoint, Bag->Revision, Brush.HalfMeters,
                Brush.Revision, Target.Id, nullptr, Rev);
            ++Step;
            return false;
        }
        if (Step == 5)
        {
            if (!bDrillRejected)
            {
                if (!Local->WasBrushRejected()) return false;
                if (Local->GetBrushFeedback().ToString() != TEXT("请先移走地基上的生产设施"))
                    return Fail(*FString::Printf(TEXT("钻切未触达设施保护，反馈为 %s"), *Local->GetBrushFeedback().ToString()));
                UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintMill drill protected=1 ready=%d"), int32(bReady));
                bDrillRejected = true;
                // 最终重新装备钻机才通知旁观端结束。
                Local->Equip(EGHHeldItem::Empty);
                if (Local->HeldItem() != EGHHeldItem::Empty) return Fail(TEXT("未能收起钻机"));
            }
            if (Rev < 2 || IsValid(Journal.Mill) || Journal.Order != (bReady ? EGHOrder::Ready : EGHOrder::Refund))
                return false;
            if (Rev != 2 || Parts.Num() != 1 || Parts[0].GroupId != 1 || Parts[0].bRemoved || Parts[0].Drill.Edited())
                return Fail(TEXT("主动钻切绕过工单保护"));
            return Act(EGHAction::Collect);
        }
        if (Step == 6)
        {
            const auto* Group = State->GetHomeScene()->FindDebris(1);
            if (!Group || !Group->IsActiveGroup() || !NetworkChecks::AimRoof(*Local, *Group, Request)) return false;
            ++Step;
            return RequestLoss(Request, 1, 1);
        }
        if (Step == 7)
        {
            if (Rev == 3) return Repair(1, 0, 2);
            return Act(EGHAction::Collect);
        }
        if (Rev != 4 || Parts.Num() != 2 || !Parts[0].bRemoved || !Parts[1].Fixed() || Parts[1].Id != 2 ||
            Journal.Order != EGHOrder::Collected || Journal.Mill || Bag->Quantity(Inventory::Wood) != (bReady ? 0 : 2) ||
            Bag->Quantity(Inventory::Plank) != int32(bReady))
            return Fail(TEXT("失支后工单重复发放或被重建恢复"));
        UE_LOG(LogTemp, Display, TEXT("NetworkBlueprintMill collected ready=%d wood=%d plank=%d"), int32(bReady),
            Bag->Quantity(Inventory::Wood), Bag->Quantity(Inventory::Plank));
        Local->Equip(EGHHeldItem::Drill);
        return Finish();
    }

    bool Start(FAutomationTestBase& Test, EScene Scene, const TCHAR* Name)
    {
        const auto Run = MakeShared<FRun>(Test, Scene, Name);
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintCaptureNetworkTest, "GalaxyHaven.Network.BlueprintCapture",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintCaptureNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Capture, TEXT("BlueprintCapture"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintReloadNetworkTest, "GalaxyHaven.Network.BlueprintReload",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintReloadNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Reload, TEXT("BlueprintReload"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRaceNetworkTest, "GalaxyHaven.Network.BlueprintRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRaceNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Race, TEXT("BlueprintRace"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintPlaceNetworkTest, "GalaxyHaven.Network.BlueprintPlace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintPlaceNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Place, TEXT("BlueprintPlace"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRecoveryNetworkTest, "GalaxyHaven.Network.BlueprintRecovery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRecoveryNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Recovery, TEXT("BlueprintRecovery"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRebuildNetworkTest, "GalaxyHaven.Network.BlueprintRebuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRebuildNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Rebuild, TEXT("BlueprintRebuild"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintCollapseNetworkTest, "GalaxyHaven.Network.BlueprintCollapse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintCollapseNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Collapse, TEXT("BlueprintCollapse"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintImpactNetworkTest, "GalaxyHaven.Network.BlueprintImpact",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintImpactNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Impact, TEXT("BlueprintImpact"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintMillNetworkTest, "GalaxyHaven.Network.BlueprintMill",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintMillNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Mill, TEXT("BlueprintMill"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintMillReadyNetworkTest, "GalaxyHaven.Network.BlueprintMillReady",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintMillReadyNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::MillReady, TEXT("BlueprintMillReady"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRootsNetworkTest, "GalaxyHaven.Network.BlueprintRoots",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRootsNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::Roots, TEXT("BlueprintRoots"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlueprintRootImpactNetworkTest, "GalaxyHaven.Network.BlueprintRootImpact",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlueprintRootImpactNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::BlueprintNetwork;
    return Start(*this, EScene::RootImpact, TEXT("BlueprintRootImpact"));
}
#endif
