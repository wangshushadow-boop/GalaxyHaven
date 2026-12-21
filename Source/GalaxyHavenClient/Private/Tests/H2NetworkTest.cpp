#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "BuildingNetworkChecks.h"
#include "Building/GHBlockTypes.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::SiegeTest
{
    // 地基负 X 边朝向双方，找一处可步行进入且看得见最上排石格的平地。
    static bool FindSite(AGHPlanetCharacter& Pawn, const AGHPlanetCharacter& Peer, FGHBuildRequest& Request)
    {
        const FVector A = Pawn.GetActorLocation(), B = Peer.GetActorLocation();
        const FVector Mid = (A + B) * .5;
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Across = Up.Cross(B - A).GetSafeNormal();
        for (double Angle : {0., 15., -15., 30., -30., 60., -60.})
        for (double Range : {480., 440., 540., 580., 390., 620.})
        for (double Sign : {1., -1.})
        {
            const FVector Front = Across.RotateAngleAxis(Angle, Up) * Sign;
            const FVector Eye = Mid + Front * Range + Up * 200;
            FPiece Base;
            if (Pawn.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Base, Request, true) != EPlacement::Ready) continue;
            const FVector Dir = Base.Floor.InverseTransformVector(Front);
            const int32 Turns = (24 + FMath::RoundToInt(FMath::Atan2(Dir.Y, Dir.X) * 12 / UE_PI)) % 24;
            if (Pawn.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Base, Request, true) != EPlacement::Ready) continue;
            const FVector Start = Base.Floor.InverseTransformPosition(A);
            if (Start.X > -310 || Start.Z < 45 || Base.Floor.InverseTransformPosition(B).X > -310) continue;
            bool bWalkable = true;
            for (double Y : {-100., 0., 100.})
            {
                const FVector P = Base.Floor.TransformPosition(FVector(-214, Y, 0));
                FHitResult Hit;
                bWalkable &= Pawn.GetWorld()->LineTraceSingleByObjectType(Hit, P + Up * 100, P - Up * 100,
                    FCollisionObjectQueryParams(ECC_WorldStatic)) && (P - Hit.ImpactPoint).Dot(Up) < 37;
            }
            if (bWalkable) return true;
        }
        return false;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        const bool bSiege;
        const bool bVariant;
        const TCHAR* Name;
        const double Start = FPlatformTime::Seconds();
        double Done = 0., Next = 0.;
        int32 Player = 0, Rev = 0, Checked = 0, Step = 0, Walk = 0;
        bool bA = false, bRace = false, bWon = false;
        FGHBuildReply Expected;
        FGHBuildRequest Saved, Shell;
        int32 Operation = 0, ShellOperation = 0, WallChecks = 0;
        TWeakObjectPtr<UGHBuildingBox> Beam;
        AGHGalaxyGameState* State = nullptr;
        AGHPlanetCharacter* Local = nullptr;
        AGHPlanetCharacter* Peer = nullptr;
        const FGHInventorySnapshot* Bag = nullptr;
        TArray<int32> BeforeReplacement;

        FRun(FAutomationTestBase& InTest, bool bInSiege, bool bInVariant)
            : Test(InTest), bSiege(bInSiege), bVariant(bInVariant),
              Name(bSiege ? TEXT("BlockSiege") : bVariant ? TEXT("WallVariant") : TEXT("WallReplace")) {}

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
            UE_LOG(LogTemp, Display, TEXT("Network%s OK player=%d revision=%d stone=%d walk=%d won=%d wall=%d catalog=%d brick=%d"),
                Name, Player, Rev, Bag->Quantity(Inventory::Stone), Walk, int32(bWon),
                Saved.WallDefinitionId, Saved.WallCatalogVersion, Bag->Quantity(Inventory::Brick));
            Done = FPlatformTime::Seconds();
            return false;
        }

        bool Send(const FGHBuildRequest& Request, int32 Version, int32 Id,
            EPlacement Result = EPlacement::Ready, int32 Replay = 0)
        {
            Expected = {Replay ? Replay : Local->SubmitBuild(Request), Id, Version, Result, Replay != 0, Request.Action};
            if (Replay) Local->ServerBuild(Request, Replay);
            return Expected.Operation ? false : Fail(TEXT("请求未提交"));
        }

        bool Tick()
        {
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            const double Now = FPlatformTime::Seconds();
            if (Done)
            {
                if (!State || State->GetBuildRevision() != Rev) return Fail(TEXT("终态出现额外提交"));
                return Now - Done > 2.;
            }
            if (Now - Start > 95.) return Fail(TEXT("等待超时"));
            const auto* Items = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
                !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
                !Items || !Items->GetSnapshot().Revision) return false;
            Bag = &Items->GetSnapshot();
            Peer = nullptr;
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy && Pawn->GetPlayerState()) Peer = Pawn;
            if (!Peer || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
            Player = Local->GetPlayerState()->GetPlayerId();
            if (Player == Peer->GetPlayerState()->GetPlayerId()) return false;
            bA = Player < Peer->GetPlayerState()->GetPlayerId();
            Rev = State->GetBuildRevision();
            if (Expected.Operation)
            {
                const auto& Reply = Local->GetBuildReply();
                if (Reply.Operation != Expected.Operation || (Expected.bReplay && !Reply.bReplay)) return false;
                if (bRace)
                {
                    bWon = Reply.Result == EPlacement::Ready;
                    Expected.Result = bWon ? EPlacement::Ready : EPlacement::Stale;
                    Expected.PieceId = bWon ? 4 : 0;
                    bRace = false;
                }
                if (Reply.Action != Expected.Action || Reply.Result != Expected.Result || Reply.Revision != Expected.Revision ||
                    Reply.PieceId != Expected.PieceId || Reply.bReplay != Expected.bReplay)
                    return Fail(*FString::Printf(TEXT("回执结果/版本/编号/重放=%d/%d/%d/%d，预期=%d/%d/%d/%d"),
                        int32(Reply.Result), Reply.Revision, Reply.PieceId, int32(Reply.bReplay),
                        int32(Expected.Result), Expected.Revision, Expected.PieceId, int32(Expected.bReplay)));
                Expected.Operation = 0;
            }
            if (Rev < Expected.Revision || Now < Next) return false;
            if (!Rev)
            {
                if (!Bag->bFreeTerrain || Bag->Quantity(Inventory::Stone) != Bag->MaterialLimit)
                    return Fail(TEXT("需要专服开启 -GHFullBag"));
                if (!bA) return false;
                FGHBuildRequest Base;
                if (!FindSite(*Local, *Peer, Base)) return Fail(TEXT("无可步行的入口"));
                return Send(Base, 1, 1);
            }
            const auto& Parts = State->GetHomePieces();
            if (Parts.IsEmpty() || Parts[0].Id != 1 || Parts[0].Kind != EPart::Foundation || !Parts[0].Fixed())
                return Fail(TEXT("地基失效"));
            return bSiege ? Blocks(Parts) : Replace(Parts);
        }

        bool Replace(const TArray<FPiece>& Parts);
        bool Blocks(const TArray<FPiece>& Parts);
        bool CrossGap(const FTransform& Floor);
    };

    bool FRun::Replace(const TArray<FPiece>& Parts)
    {
        if (Rev > (bVariant ? 8 : 6) || Parts.Num() != FMath::Min(Rev, 6)) return Fail(TEXT("新旧墙未按编号一进一出"));
        const auto& Floor = Parts[0].Floor;
        const FVector From = Floor.TransformPosition(FVector(60, 30, 195));
        const FVector Down = -Floor.GetUnitAxis(EAxis::Z);
        FPiece Preview;
        FGHBuildRequest Request;
        if (Rev < 3)
        {
            if (!bA) return false;
            if (Local->PreviewBuild(From, Down, Rev == 1 ? EPart::Wall : EPart::Beam, 0, Preview, Request,
                false, 0, Rev == 1 ? 12 : 0) != EPlacement::Ready || Preview.Slot != 0)
                return Fail(TEXT("翻面木墙或其上横梁无法预览"));
            return Send(Request, Rev + 1, Rev + 1);
        }
        const FVector Eye = Local->GetActorLocation() + Local->GetActorUpVector() * 50;
        if (Step == 0 && !Saved.TargetId)
        {
            const FVector Aim = (Parts[1].Pose().GetLocation() - Eye).GetSafeNormal();
            const int32 Id = bVariant ? 9091 : DefaultStoneWall;
            const auto& Catalog = State->GetWallCatalog();
            const auto* Wall = Catalog.Find(Id);
            BeforeReplacement = Bag->Bag;
            if (!Catalog.Version || !Wall || Wall->Costs.Num() != Inventory::ResourceCount ||
                BeforeReplacement.Num() != Inventory::ResourceCount ||
                Wall->Costs[Inventory::Stone] != (bVariant ? 3 : 1) || Wall->Costs[Inventory::Brick] != (bVariant ? 2 : 0))
                return Fail(TEXT("专服加固配方或费用未同步"));
            if (Rev != 3 || !Parts[1].Supports(Parts[2]) || !NetworkChecks::StaticScene(*State, 3) ||
                Local->PreviewReplacement(Eye, Aim, true, Preview, Request) != EPlacement::NeedSupport ||
                Local->PreviewReplacement(Eye, Aim, false, Preview, Saved, Id) != EPlacement::Ready ||
                Saved.WallDefinitionId != Id || Saved.WallCatalogVersion != Catalog.Version ||
                Preview.Surface != Wall->Surface ||
                Saved.TargetId != 2 || Preview.Id != 4 || !Preview.bStone || Preview.Rotation != 12)
                return Fail(TEXT("必保顶梁或翻面石墙预览错误"));
            // 故意提交客户端已判定不可行的门框请求，专服必须独立拒绝。
            Beam = Parts[2].Body;
            return Send(Request, 3, 0, EPlacement::NeedSupport);
        }
        if (Step == 0)
        {
            Request = Saved;
            if (bVariant)
            {
                switch (++WallChecks)
                {
                case 1:
                    Request.WallDefinitionId = -1;
                    return Send(Request, 3, 0, EPlacement::Invalid);
                case 2:
                {
                    Request.WallCatalogVersion ^= 1;
                    const bool Failed = Send(Request, 3, 0, EPlacement::Stale);
                    Operation = Expected.Operation;
                    return Failed;
                }
                case 3:
                    // 同一编号与旧版报价，只更换选中的材料配方。
                    Request.WallCatalogVersion ^= 1;
                    Request.WallDefinitionId = DefaultStoneWall;
                    return Send(Request, 3, 0, EPlacement::Invalid, Operation);
                }
            }
            ++Request.InventoryRevision;
            Step = 1;
            return Send(Request, 3, 0, EPlacement::Stale);
        }
        if (Step == 1)
        {
            if (Bag->Bag != BeforeReplacement) return Fail(TEXT("拒绝时扣料"));
            Local->Equip(EGHHeldItem::Sword);
            Step = 2;
        }
        if (Step == 2)
        {
            // 双方在同一现场完成预览和拒绝测试后才争抢改建，胜者只分配一个新编号。
            if (Peer->HeldItem() == EGHHeldItem::Empty) return false;
            bRace = true;
            Step = 3;
            const bool Failed = Send(Saved, 4, 4);
            Operation = Expected.Operation;
            return Failed;
        }
        if (Rev < 4 || !Parts[1].bRemoved || Parts[1].Body.IsValid() || !Parts[3].Fixed() ||
            Parts[3].Surface != (bVariant ? EGHWallSurface::Mosaic : EGHWallSurface::Stone) ||
            !Parts[3].bStone || Parts[3].Rotation != 12 || !Parts[3].Pose().Equals(Parts[1].Pose(), .1) ||
            (Rev < 8 && (!Parts[3].Supports(Parts[2]) || !Beam.IsValid() || Beam != Parts[2].Body)))
            return Fail(TEXT("石墙错位、横梁脱落或旧碰撞未释放"));
        const auto* Quote = State->GetWallCatalog().Find(Saved.WallDefinitionId);
        if (!Quote || State->GetWallCatalog().Version != Saved.WallCatalogVersion) return Fail(TEXT("加固报价意外改变"));
        for (int32 Item = 0; Item < Inventory::ResourceCount; ++Item)
            if (Bag->Quantity(Item) != BeforeReplacement[Item] - (bWon ? Quote->Costs[Item] : 0)) return false;
        if (Step == 3)
        {
            Step = 4;
            return Send(Saved, 4, bWon ? 4 : 0, bWon ? EPlacement::Ready : EPlacement::Stale, Operation);
        }
        if (Rev == 4)
        {
            if (Step == 4)
            {
                if (!NetworkChecks::StaticScene(*State, 3)) return Fail(TEXT("改建后静态模型或碰撞不符"));
                Local->Equip(bWon ? EGHHeldItem::Shovel : EGHHeldItem::Drill);
                Step = 5;
            }
            if (!bA || Peer->HeldItem() == EGHHeldItem::Sword) return false;
            if (Peer->HeldItem() != (bWon ? EGHHeldItem::Drill : EGHHeldItem::Shovel))
                return Fail(TEXT("没有恰好一人获胜"));
            if (Local->PreviewBuild(From, Down, EPart::Wall, 1, Preview, Request) != EPlacement::Ready ||
                Preview.Slot != 1) return Fail(TEXT("邻边木墙无法建造"));
            return Send(Request, 5, 5);
        }
        if (Rev == 5)
        {
            if (bA) return false;
            const FVector Aim = (Parts[4].Pose().GetLocation() - Eye).GetSafeNormal();
            if (Local->PreviewReplacement(Eye, Aim, true, Preview, Request) != EPlacement::Ready ||
                Request.TargetId != 5 || !Preview.bDoorFrame) return Fail(TEXT("独立木墙改门框失败"));
            return Send(Request, 6, 6);
        }
        const auto& Door = Parts[5];
        if (!Parts[4].bRemoved || Parts[4].Body.IsValid() || !Door.Fixed() || !Door.Body.IsValid() ||
            !Door.bDoorFrame || Door.bStone || Door.OriginalId() != 6 || Algo::Count(Door.Cells, uint8(1)) != 172)
            return Fail(TEXT("门框形状、身份或材料错误"));
        for (double Height : {-40., 120.})
        {
            FHitResult Hit;
            const bool bBlocked = Local->GetWorld()->LineTraceSingleByObjectType(Hit,
                Door.Pose().TransformPosition(FVector(-40,0,Height)), Door.Pose().TransformPosition(FVector(40,0,Height)),
                FCollisionObjectQueryParams(ECC_WorldDynamic));
            if (bBlocked != (Height > 0.) || (bBlocked && !Door.Owns(Cast<UGHBuildingBox>(Hit.GetComponent()))))
                return Fail(TEXT("门洞或过梁实际阻挡不符"));
        }
        if (!bVariant) return Finish();

        const auto& Target = Parts[3];
        const int32 Mid = Wall::OriginalRows / 2 * Wall::Columns + Wall::Columns / 2;
        const auto& Profile = Target.WallProfile();
        if (Rev == 7)
        {
            const auto* Hit = Target.WallDamage.FindByPredicate([&](const auto& H){ return H.Cell == Mid; });
            if (!Hit || Hit->Damage != WallBlastPower - Profile.BlastReduction ||
                !Target.Cells.IsEmpty() || Target.MassKg() != Profile.MassKg || !Target.Body.IsValid())
                return Fail(TEXT("第一次命中后应保留完整墙面，中央格累计减伤后的损伤"));
            if (Step == 5)
            {
                UE_LOG(LogTemp, Display, TEXT("NetworkWallVariant damage=%d mass=%.1f rev=7"), Hit->Damage, Target.MassKg());
                Step = 6;
                if (!bA) Local->Equip(EGHHeldItem::Sword);
            }
            if (Peer->HeldItem() != EGHHeldItem::Sword) return false;
        }
        if (Rev < 8)
        {
            if (!bA) return false;
            // 瞄准中央偏上 8 厘米，让 110 厘米爆破球覆盖墙顶梁座，仍不直接命中横梁。
            const FVector Aim = (Target.Pose().TransformPosition(FVector(0,0,8)) - Eye).GetSafeNormal();
            if (Local->PreviewBlast(Eye, Aim, Preview, Request) != EPlacement::Ready || Request.TargetId != 4)
                return Fail(TEXT("无法继续瞄准加固墙中心"));
            return Send(Request, Rev + 1, 4);
        }
        if (Step != 6 || !Target.Cells.IsValidIndex(Mid) || Target.Cells[Mid] || Target.MassKg() >= Profile.MassKg ||
            Target.WallDamage.ContainsByPredicate([&](const auto& H){ return H.Cell == Mid; }))
            return Fail(TEXT("第二次命中后中央格未击穿或重量未降低"));
        if (Wall::Top(Target.Cells) || Target.Supports(Parts[2]) || Parts[2].GroupId != 3 || Parts[2].bRemoved)
            return Fail(TEXT("击穿墙顶梁座后，横梁应脱落为独立残件"));
        UE_LOG(LogTemp, Display, TEXT("NetworkWallVariant breach mass=%.1f beamGroup=%d rev=8"),
            Target.MassKg(), Parts[2].GroupId);
        FHitResult Hole;
        if (Local->GetWorld()->LineTraceSingleByObjectType(Hole, Target.Pose().TransformPosition(FVector(-40,0,0)),
            Target.Pose().TransformPosition(FVector(40,0,0)), FCollisionObjectQueryParams(ECC_WorldDynamic)))
            return Fail(TEXT("击穿后中央仍有碰撞"));
        return Finish();
    }

    // 11 列、5 排。炮击半径四格，以格心为原点手算每排去除列数 7、7、9、7、7。
    static bool CheckGrid(const AGHGalaxyGameState& State, int32 Revision)
    {
        const auto& Parts = State.GetHomePieces();
        const auto& Floor = Parts[0].Floor;
        const int32 Rows = FMath::Min(5, Revision - 1);
        int32 Count = 0;
        for (const auto& P : Parts)
        {
            if (P.bRemoved || P.Id == 1) continue;
            if (!P.Fixed() || P.Kind != EPart::Block || P.FloorId != 1 || !P.Body.IsValid()) return false;
            Count += P.Cells.Num() / Block::Stride;
        }
        const int32 ExpectedCount = Revision >= 7 ? 18 + int32(Revision == 8) : 11 * Rows;
        if (Count != ExpectedCount) return false;
        for (int32 Row = 0; Row < Rows; ++Row)
        for (int32 Col = -5; Col <= 5; ++Col)
        {
            const bool bSolid = Revision < 7 || FMath::Abs(Col) > (Row == 2 ? 4 : 3) ||
                (Revision == 8 && Col == 0 && Row == 0);
            const FVector Point(-10., 20 * Col + 10., 20 * Row + 10.);
            const FVector Offset(28.,0.,0.);
            FHitResult Hit;
            const bool bContact = State.GetWorld()->LineTraceSingleByObjectType(Hit,
                Floor.TransformPosition(Point - Offset), Floor.TransformPosition(Point + Offset),
                FCollisionObjectQueryParams(ECC_WorldDynamic));
            if (bSolid != bContact) return false;
            if (!bSolid) continue;
            const auto* Box = Cast<UGHBuildingBox>(Hit.GetComponent());
            if (!Box || !Parts.IsValidIndex(Box->PieceIndex) || Box->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block)
                return false;
            const auto& Part = Parts[Box->PieceIndex];
            if (!Part.Owns(Box) || Block::Find(Part.Cells, Block::Index({Col,Row,0})) != Block::Stone) return false;
        }
        return true;
    }

    bool FRun::Blocks(const TArray<FPiece>& Parts)
    {
        const auto& Floor = Parts[0].Floor;
        const int32 Stone = Bag->Quantity(Inventory::Stone);
        if (Checked != Rev)
        {
            if (Rev > 8 || !CheckGrid(*State, Rev)) return Fail(TEXT("石墙格表与场景阻挡不一致"));
            Checked = Rev;
        }
        FPiece Preview;
        FGHBuildRequest Request;
        if (Rev < 6)
        {
            if (!bA || Stone != Bag->MaterialLimit - 11 * (Rev - 1)) return false;
            const int32 Row = Rev - 1;
            const FVector Eye = Floor.TransformPosition(FVector(-10, 10, 210));
            const auto Ray = [&](double Y)
            {
                return (Floor.TransformPosition(FVector(-10, Y, Row * 20)) - Eye).GetSafeNormal();
            };
            const auto Result = Local->PreviewBlock(Eye, Ray(-90), Ray(110), Block::ETool::Line, Block::Stone, Preview, Request);
            if (Result != EPlacement::Ready || Request.StartCell != Block::Index({-5,Row,0}) ||
                Request.EndCell != Block::Index({5,Row,0}) || Preview.Cells.Num() != 11 * Block::Stride)
                return Fail(*FString::Printf(TEXT("铺石墙第 %d 排预览错误 %d"), Row, int32(Result)));
            return Send(Request, Rev + 1, Request.TargetId);
        }

        if (Rev == 6)
        {
            if (Stone != Bag->MaterialLimit - (bA ? 55 : 0)) return false;
            const FVector Eye = Floor.TransformPosition(FVector(-150,10,50));
            const FVector Aim = Floor.GetUnitAxis(EAxis::X);
            const auto Plan = [&](Block::ETool Tool, FGHBuildRequest& Intent)
            {
                return Local->PreviewBlock(Eye,Aim,Aim,Tool,Block::Stone,Preview,Intent) == EPlacement::Ready &&
                    Intent.StartCell == Block::Index({0,2,0}) && Intent.TargetId == 2;
            };
            if (!bA)
            {
                if (!Saved.TargetId)
                {
                    if (!Plan(Block::ETool::Repair,Saved)) return Fail(TEXT("乙未能瞄准待抢修石格"));
                    Local->Equip(EGHHeldItem::Sword);
                }
                return false;
            }
            if (Step == 0)
            {
                if (!Plan(Block::ETool::Shoot,Request)) return Fail(TEXT("试射未命中中心格"));
                Local->Equip(EGHHeldItem::BlockGun);
                Step = 1;
                Next = FPlatformTime::Seconds() + 1.;
                return Send(Request, 6, 2);
            }
            if (Peer->HeldItem() != EGHHeldItem::Sword) return false;
            if (!Plan(Block::ETool::Repair,Saved) || !Plan(Block::ETool::Shell,Shell) || Preview.Cells.Num() != 37 * Block::Stride)
                return Fail(TEXT("旧伤修复或跨块炮击范围预览错误"));
            // 同帧在同一可靠通道提交三笔，最后一次抢修必须看到过期版本。
            // 依次重放前两笔，核对其各自的历史回执、版本与实际扣料。
            Operation = Local->SubmitBuild(Saved);
            ShellOperation = Local->SubmitBuild(Shell);
            if (!Operation || ShellOperation != Operation + 1) return Fail(TEXT("修复与炮击顺序错误"));
            Step = 2;
            return Send(Saved, 7, 0, EPlacement::Stale);
        }

        if (Rev == 8)
        {
            if (Walk != 3 || Step != (bA ? 7 : 3)) return Fail(TEXT("未完成两人穿越与补洞拒绝"));
            if (Stone != Bag->MaterialLimit - (bA ? 57 : 0)) return false;
            return Finish();
        }
        if (bA)
        {
            if (Step == 2)
            {
                Step = 3;
                return Send(Saved, 6, 2, EPlacement::Ready, Operation);
            }
            if (Step == 3)
            {
                Step = 4;
                return Send(Shell, 7, 2, EPlacement::Ready, ShellOperation);
            }
            if (Stone != Bag->MaterialLimit - 56) return false;
            if (Step == 4)
            {
                const FVector Eye = Floor.TransformPosition(FVector(-10,10,160));
                const FVector Down = -Floor.GetUnitAxis(EAxis::Z);
                if (Local->PreviewBlock(Eye,Down,Down,Block::ETool::Place,Block::Stone,Preview,Saved) != EPlacement::Ready ||
                    Saved.StartCell != Block::Index({0,0,0})) return Fail(TEXT("未取得缺口内的补洞预览"));
                Local->Equip(EGHHeldItem::Sword);
                Step = 5;
            }
        }
        else if (Step == 0)
        {
            if (Saved.Revision != 6) return Fail(TEXT("乙未保存击穿前的抢修意图"));
            Step = 1;
            return Send(Saved, 7, 0, EPlacement::Stale);
        }
        return CrossGap(Floor);
    }

    bool FRun::CrossGap(const FTransform& Floor)
    {
        // 乙先走到破口，甲提交原本合法的补洞意图，拒绝后乙让出位置。
        // 甲也从原墙中心穿过，乙在另一端看见甲站稳才允许重新施工。
        const FVector Other = Floor.InverseTransformPosition(Peer->GetActorLocation());
        if (bA && Step == 5)
        {
            if (Peer->HeldItem() != EGHHeldItem::Shovel || FMath::Abs(Other.X + 10.) > 15.) return false;
            Step = 6;
            return Send(Saved, 7, 0, EPlacement::Occupied);
        }
        if (bA && Step == 6)
        {
            Local->Equip(EGHHeldItem::Drill);
            Step = 7;
        }
        if (bA && (Other.X < 90 || Other.Y > -80)) return false;
        if (!bA && Step == 1 && Peer->HeldItem() != EGHHeldItem::Sword) return false;
        if (!bA && Step == 2 && Peer->HeldItem() != EGHHeldItem::Drill) return false;

        if (Walk < 3)
        {
            const FVector P = Floor.InverseTransformPosition(Local->GetActorLocation());
            const FVector Destinations[] = {{-115,10,0}, {-10,10,0}, {115,bA ? 105. : -105.,0}};
            const FVector Target = Destinations[Walk];
            const FVector Delta(Target.X-P.X,Target.Y-P.Y,0.);
            const double Distance = Delta.Size();
            if (Distance > 7.)
            {
                Local->AddMovementInput(Floor.TransformVector(Delta / Distance), FMath::Clamp(Distance / 150., .15, .45));
                return false;
            }
            if (Local->GetVelocity().Size() > 20. ||
                FMath::Abs(P.Z - Local->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) > 7.) return false;
            UE_LOG(LogTemp, Display, TEXT("NetworkBlockSiege walk player=%d point=%d position=%s"),Player,Walk,*P.ToString());
            ++Walk;
            if (!bA && Walk == 2)
            {
                Local->Equip(EGHHeldItem::Shovel);
                Step = 2;
            }
            return false;
        }
        if (!bA)
        {
            if (Step == 2 && Other.X > 90 && Other.Y > 80)
            {
                Step = 3;
                Local->Equip(EGHHeldItem::BlockGun);
            }
            return false;
        }
        if (Peer->HeldItem() != EGHHeldItem::BlockGun) return false;
        return Send(Saved, 8, 1);
    }

    static bool StartTest(FAutomationTestBase& Test, bool bSiege, bool bVariant = false)
    {
        const auto Run = MakeShared<FRun>(Test, bSiege, bVariant);
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockSiegeNetworkTest, "GalaxyHaven.Network.BlockSiege",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallReplaceNetworkTest, "GalaxyHaven.Network.WallReplace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWallVariantNetworkTest, "GalaxyHaven.Network.WallVariant",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHBlockSiegeNetworkTest::RunTest(const FString&) { return GH::Building::SiegeTest::StartTest(*this,true); }
bool FGHWallReplaceNetworkTest::RunTest(const FString&) { return GH::Building::SiegeTest::StartTest(*this,false); }
bool FGHWallVariantNetworkTest::RunTest(const FString&) { return GH::Building::SiegeTest::StartTest(*this,false,true); }
#endif
