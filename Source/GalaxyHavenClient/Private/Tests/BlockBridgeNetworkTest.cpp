#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuildingNetworkChecks.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBlockGeometry.h"
#include "Building/GHBlockMaterial.h"
#include "Debug/GHDebug.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockBridgeNetworkTest, "GalaxyHaven.Network.BlockBridge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHBlockRepairNetworkTest, "GalaxyHaven.Network.BlockRepair",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFullBagNetworkTest, "GalaxyHaven.Network.FullBag",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

static bool RunBlockBridge(FAutomationTestBase& Test, bool bRepair, bool bFullBag = false)
{
    using namespace GH::Building;
    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Done = 0, NextShot = 0;
        int32 Pending = 0, ExpectedRevision = 0, Checked = INDEX_NONE, Shots = 0;
        EPlacement Expected = EPlacement::Ready;
        bool bForged = false, bReplaying = false, bRepaired = false, bFullRejected = false;
        FGHBuildRequest Request;
        TWeakObjectPtr<UGHBuildingBox> OriginalBox;
        TWeakObjectPtr<USceneComponent> LeftMesh;
        struct
        {
            FGHBuildRequest Place, OldShot;
            double Prepared = 0, Next = 0;
            bool bRejected = false;
            int32 Shots = 0;
        } Rebuild;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, Run, bRepair, bFullBag]
    {
        const double Now = FPlatformTime::Seconds();
        const TCHAR* Name = bFullBag ? TEXT("NetworkFullBag") : bRepair ? TEXT("NetworkBlockRepair") : TEXT("NetworkBlockBridge");
        auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
        auto* State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const int32 Rev = State ? State->GetBuildRevision() : INDEX_NONE;
        // 两轮只相差一次换料。修复轮在版本 5 把右墩换成石，两轮都在阶段 6 脱落。
        const int32 Stage = Rev - int32(bRepair && Rev >= 5);
        const auto Fail = [&](const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("%s %s 版本=%d 已查=%d 操作=%d 预期=%d"),
                Name, Reason, Rev, Run->Checked, Run->Pending, Run->ExpectedRevision));
            return true;
        };
        if (Run->Done && !bRepair) return Stage != 6 ? Fail(TEXT("脱落后重复提交")) : Now - Run->Done > 2;
        if (Now - Run->Start > 65) return Fail(TEXT("超时"));
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
        auto* Inventory = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
        if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client ||
            !State || !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady() ||
            !Inventory || !Inventory->GetSnapshot().Revision || !Local->GetCharacterMovement()->IsMovingOnGround())
            return false;
        AGHPlanetCharacter* Other = nullptr;
        for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy) Other = Pawn;
        if (!Other || !Other->GetPlayerState()) return false;
        const int32 Player = Local->GetPlayerState()->GetPlayerId();
        const int32 OtherId = Other->GetPlayerState()->GetPlayerId();
        if (Player == OtherId) return false;
        const bool bA = Player < OtherId;
        if (Run->Done)
        {
            // 混材轮继续清场。两端在版本 8 预览同一格，故意让乙的请求晚于甲到达。
            auto& R = Run->Rebuild;
            const auto& Parts = State->GetHomePieces();
            const auto& Floor = Parts[0].Floor;
            const int32 Left = Block::Index({-1,0,2});
            const auto Send = [&](const FGHBuildRequest& Intent, int32 Revision, EPlacement Expected = EPlacement::Ready)
            {
                Local->Equip(Intent.BlockTool == uint8(Block::ETool::Shoot) ? EGHHeldItem::BlockGun : EGHHeldItem::Empty);
                Run->Pending = Local->SubmitBuild(Intent);
                Run->ExpectedRevision = Revision;
                Run->Expected = Expected;
                if (!Run->Pending) return Fail(TEXT("原址重建请求未提交"));
                return false;
            };
            if (Run->Pending)
            {
                const auto& Reply = Local->GetBuildReply();
                if (Reply.Operation != Run->Pending) return false;
                if (Reply.bReplay || Reply.Result != Run->Expected || Reply.Revision != Run->ExpectedRevision)
                    return Fail(TEXT("清场、抢建或射击裁决错误"));
                Run->Pending = 0;
                R.Next = Now + .45;
            }
            if (Rev < Run->ExpectedRevision || Now < R.Next) return false;

            FPiece Plan;
            FGHBuildRequest Intent;
            if (Rev == 7)
            {
                if (bA || Now - Run->Done < 1.5) return false;
                for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                {
                    if (!Group->IsActiveGroup()) continue;
                    const FVector Center = Group->GetActorTransform().TransformPosition(Block::Center({0,1,2}));
                    const FVector Up = Floor.GetRotation().GetUpVector();
                    if (Local->PreviewDismantle(Center + Up*180, -Up, Plan, Intent) == EPlacement::Ready &&
                        Intent.GroupId == Group->GetGroupId()) return Send(Intent,8);
                }
                return false;
            }
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
                if (Group->IsActiveGroup()) return false;
            int32 Active = 0;
            for (const auto& P : Parts)
            {
                if (P.Kind != EPart::Block) continue;
                if (P.bRemoved)
                {
                    if (P.GroupId || P.Body.IsValid() || !P.Cells.IsEmpty()) return Fail(TEXT("已清除的积木仍有形状"));
                    continue;
                }
                if (!P.Fixed() || !P.Body.IsValid() || P.Cells.Num() != 2 || Block::Find(P.Cells,Left) != Block::Wood)
                    return Fail(TEXT("重建的左墩格号或材质不符"));
                ++Active;
            }
            if (Active != int32(Rev == 9)) return Fail(TEXT("重建的静态件数量错误"));
            if (Rev == 8)
            {
                if (!R.Prepared)
                {
                    const FVector Eye = Floor.TransformPosition(FVector(-50,10,180));
                    const FVector Aim = (Floor.TransformPosition(FVector(-50,-10,0)) - Eye).GetSafeNormal();
                    if (Local->PreviewBlock(Eye,Aim,Aim,Block::ETool::Place,Block::Wood,Plan,R.Place) != EPlacement::Ready ||
                        R.Place.StartCell != Left) return Fail(TEXT("原址无法放置"));
                    R.Prepared = Now;
                }
                if (bA && Now - R.Prepared > 1.) return Send(R.Place,9);
                return false;
            }
            if (!R.Prepared) return Fail(TEXT("缺少相同基线的施工请求"));
            if (Inventory->GetSnapshot().Quantity(GH::Inventory::Wood) != (bA ? 2 : 1)) return false;
            if (Rev == 9)
            {
                if (!R.bRejected)
                {
                    // 用新操作号重发击穿前的瞄准意图，避免只验证到回执缓存。
                    R.bRejected = true;
                    return Send(bA ? R.OldShot : R.Place,9,EPlacement::Stale);
                }
                if (!bA || R.Shots == 2) return false;
                const FVector Aim = R.OldShot.Aim;
                if (Local->PreviewBlock(R.OldShot.Eye,Aim,Aim,Block::ETool::Shoot,Block::Wood,Plan,Intent) != EPlacement::Ready ||
                    Intent.StartCell != Left || Intent.TargetId == R.OldShot.TargetId) return Fail(TEXT("新格身份或命中错误"));
                ++R.Shots;
                return Send(Intent,R.Shots == 1 ? 9 : 10);
            }
            if (Rev != 10 || !R.bRejected || (bA && R.Shots != 2)) return Fail(TEXT("原址新格耐久错误"));
            UE_LOG(LogTemp,Display,TEXT("NetworkBlockRebuild OK player=%d rev=10 wood=%d shots=%d"),
                Player,Inventory->GetSnapshot().Quantity(GH::Inventory::Wood),R.Shots);
            return true;
        }
        // 修复轮每人先打一发再修满，随后木墩两发、石墩五发。重复操作号不计入。
        const int32 Required = bRepair ? (bA ? 3 : 6) : 2;
        if (Run->Pending)
        {
            const auto& Reply = Local->GetBuildReply();
            if (Reply.Operation != Run->Pending || (Run->bReplaying && !Reply.bReplay)) return false;
            UE_LOG(LogTemp, Display, TEXT("%s player=%d op=%d result=%d rev=%d replay=%d expected=%d"),
                Name, Player, Reply.Operation, int32(Reply.Result), Reply.Revision, int32(Reply.bReplay), int32(Run->Expected));
            if (Reply.Action != Run->Request.Action || Reply.Revision != Run->ExpectedRevision ||
                Reply.Result != Run->Expected || Reply.bReplay != Run->bReplaying)
                return Fail(TEXT("裁决、版本或重放标记不符"));

            if (Run->Expected == EPlacement::Stale) Run->bForged = true;
            else if (Run->Expected == EPlacement::Undamaged) Run->bFullRejected = true;
            else if (Run->Request.BlockTool == uint8(Block::ETool::Repair)) Run->bRepaired = true;
            else if (Run->Request.BlockTool == uint8(Block::ETool::Shoot))
            {
                if (!Run->Shots && !Run->bReplaying)
                {
                    Run->bReplaying = true;
                    Local->ServerBuild(Run->Request, Run->Pending);
                    return false;
                }
                if (bA) Run->Rebuild.OldShot = Run->Request;
                ++Run->Shots;
                Run->NextShot = Now + .45;
            }
            Run->bReplaying = false;
            Run->Pending = 0;
        }
        if (Rev < Run->ExpectedRevision) return false;
        const auto& Parts = State->GetHomePieces();
        if (!bA && Run->Checked == INDEX_NONE && Rev == 1) Run->Checked = 0;
        const bool bStone = bRepair && Rev >= 5;
        if (Stage > 6 || State->GetBuildRecoveryCount() != int32(bStone && bA)) return Fail(TEXT("意外提交或恢复"));
        const int32 Left = Block::Index({-1,0,2}), Right = Block::Index({1,0,2});
        const int32 Deck = Block::Index({-1,1,2});
        if (Rev != Run->Checked)
        {
            if (Rev != Run->Checked + 1) return Fail(TEXT("遗漏版本"));
            if (Rev && (Parts.IsEmpty() || Parts[0].Kind != EPart::Foundation ||
                Parts[0].Id != 1 || !Parts[0].Fixed() || !Parts[0].Body.IsValid())) return Fail(TEXT("地基无效"));
            int32 Solid = 0, Pieces = 0;
            for (const auto& P : Parts)
            {
                if (P.Kind != EPart::Block || P.bRemoved) continue;
                if (P.FloorId != 1 || (Stage < 6) != P.Fixed() || P.Body.IsValid() != P.Fixed())
                    return Fail(TEXT("碰撞或脱落归属错误"));
                ++Pieces;
                if (Stage == 4 || Stage == 5)
                {
                    // 换右墩材质时，两块的碰撞和左侧静态模型均应复用。
                    USceneComponent* LeftVisual = nullptr;
                    int32 Sections = 0;
                    for (USceneComponent* Child : P.Body->GetAttachChildren())
                    {
                        if (Child->ComponentHasTag(Block::VisualTag(Block::Chunk({-1,0,2}))))
                        {
                            ++Sections;
                            LeftVisual = Child;
                        }
                        if (Child->ComponentHasTag(Block::VisualTag(Block::Chunk({1,0,2})))) ++Sections;
                    }
                    if (Sections != 2 || !LeftVisual) return Fail(TEXT("跨块静态模型不完整"));
                    if (bRepair && Rev == 5 && (Run->OriginalBox != P.Body || Run->LeftMesh.Get() != LeftVisual))
                        return Fail(TEXT("换料重建了未变化的模型或碰撞"));
                    Run->LeftMesh = LeftVisual;
                    Run->OriginalBox = P.Body;
                }
                for (int32 I = 0; I < P.Cells.Num(); I += 2)
                {
                    const int32 Key = Block::KeyAt(P.Cells, I);
                    const bool bPier = (Key == Left && Stage >= 2 && Stage <= 4) || (Key == Right && Stage >= 3 && Stage <= 5);
                    const uint8 Material = bStone && Key == Right ? Block::Stone : Block::Wood;
                    if (Block::MatAt(P.Cells, I) != Material || (!bPier && !(Stage >= 4 && Key >= Deck && Key <= Deck + 2)))
                        return Fail(TEXT("命中格或桥面材质不符"));
                    ++Solid;
                }
            }
            const int32 Counts[] = {0,0,1,2,5,4,3};
            if (Solid != Counts[Stage] || Pieces != (Stage == 3 ? 2 : int32(Stage >= 2))) return Fail(TEXT("桥的形状或分片数错误"));
            if (bStone && bA && Rev == 5 && !State->ReplaySkippedBuildDeltaForTest())
                return Fail(TEXT("补齐快照后旧换料包未被忽略"));
            Run->Checked = Rev;
        }

        const auto& Bag = Inventory->GetSnapshot();
        if (bRepair && Rev < 4 && Bag.Quantity(GH::Inventory::Stone) != 2)
            return Fail(TEXT("请给新空服添加 -GHBlockTestStone"));
        const int32 Spent = bA ? int32(Stage >= 3) + int32(Run->bRepaired) : int32(Stage >= 2) + 3 * int32(Stage >= 4);
        const int32 StoneSpent = bA ? int32(bStone) : int32(Run->bRepaired);
        const int32 StartWood = bFullBag ? GH::Inventory::Resources[GH::Inventory::Wood].Capacity : 5;
        if (bFullBag && Stage < 2)
        {
            for (int32 Item = 0; Item < GH::Inventory::ResourceCount; ++Item)
                if (Bag.Quantity(Item) != GH::Inventory::Resources[Item].Capacity)
                    return Fail(TEXT("请确认专用服已开启 -GHFullBag，所有材料应为满额"));
        }
        if (Bag.Quantity(GH::Inventory::Wood) != StartWood - Spent ||
            (bRepair && Bag.Quantity(GH::Inventory::Stone) != 2 - StoneSpent)) return false;
        if (Stage == 6)
        {
            // 残件与建筑走不同通道。等待唯一残件获得三格桥面及动态碰撞。
            int32 Active = 0;
            for (auto* Group : TActorRange<AGHBuildingDebris>(World))
            {
                if (!Group->IsActiveGroup()) continue;
                const auto& Members = Group->GetMembers();
                if (++Active > 1 || Members.Num() != 1 || Members[0].Cells.Num() != 6 ||
                    !Parts.ContainsByPredicate([&](const FPiece& P)
                    {
                        return P.Kind == EPart::Block && P.Id == Members[0].Id &&
                            P.GroupId == Group->GetGroupId() && P.Cells == Members[0].Cells;
                    })) return Fail(TEXT("残件成员或材料不符"));
            }
            if (!Active) return false;
            if (Run->Shots != Required || (bA && !Run->bForged) || (bRepair && (!Run->bRepaired || !Run->bFullRejected)))
                return Fail(TEXT("未验证射击、修复或拒绝"));
            UE_LOG(LogTemp, Display, TEXT("%s OK player=%d rev=%d wood=%d deck=3 groups=1 stone=%d shots=%d recoveries=%d"),
                Name, Player, Rev, StartWood-Spent, Bag.Quantity(GH::Inventory::Stone), Run->Shots, State->GetBuildRecoveryCount());
            Run->Done = Now;
            return false;
        }

        // 甲选地基，乙左墩，甲右墩，乙拖出桥面。两人各打断一墩。
        if (bA != (Stage == 0 || Stage == 2 || Stage == 4) || Now < Run->NextShot) return false;
        auto& Request = Run->Request;
        Run->ExpectedRevision = Rev + 1;
        Run->Expected = EPlacement::Ready;
        if (!Rev)
        {
            if (!NetworkChecks::FindSite(*Local, Other, false, Request)) return Fail(TEXT("找不到地基"));
        }
        else
        {
            const auto& Floor = Parts[0].Floor;
            const bool bSide = Stage >= 4;
            const bool bReplace = bRepair && Rev == 4;
            const bool bLine = Stage == 3;
            const bool bRight = Stage == 2 || Stage == 5 || bReplace;
            // 搭桥时从上向下瞄准，射击从地基前侧水平命中墩的中心，避开桥面。
            const FVector Eye = Floor.TransformPosition(bSide ? FVector(-180,10,10) : FVector(-50,10,180));
            const auto Aim = [&](bool bEnd)
            {
                const FVector Target(bSide ? -60 : -50, bEnd ? 30 : -10, bSide ? 10 : bLine ? 20 : 0);
                return (Floor.TransformPosition(Target) - Eye).GetSafeNormal();
            };
            auto Tool = bLine ? Block::ETool::Line : Block::ETool::Place;
            if (bReplace) Tool = Block::ETool::Replace;
            else if (bSide)
            {
                const bool bFix = bRepair && Run->Shots == 1 && !Run->bFullRejected;
                Tool = bFix ? Block::ETool::Repair : Block::ETool::Shoot;
                if (bFix || Run->Shots+1 < Required) Run->ExpectedRevision = Rev;
                if (bFix && Run->bRepaired) Run->Expected = EPlacement::Undamaged;
            }
            FPiece Plan;
            const auto Material = bRepair && bRight && bSide ? Block::Stone : Block::Wood;
            const auto Result = Local->PreviewBlock(Eye, Aim(bRight), Aim(bLine || bRight), Tool, Material, Plan, Request);
            if (Result != EPlacement::Ready || Request.StartCell != (bLine ? Deck : bRight ? Right : Left) ||
                Request.EndCell != (bLine ? Deck+2 : Request.StartCell))
                return Fail(*FString::Printf(TEXT("预览或命中格错误 result=%d cells=%d,%d"), int32(Result), Request.StartCell, Request.EndCell));
            if (bRepair && Tool == Block::ETool::Repair)
            {
                // 分别检查木墩、石墩。修复前后几何版本相同，旧查询不得覆盖最新回执。
                int32 HP, Maximum;
                if (!Local->InspectBlock(Request, HP, Maximum)) return false;
                const int32 Full = Block::MaxHP(Material, World);
                const int32 Damage = int32(GH::Debug::Read(World, EGHParam::ShotDamage));
                const int32 ExpectedHP = Run->bRepaired ? Full : Block::RemainingHP(Material, Full, Damage, World);
                if (Maximum != Full || HP != ExpectedHP) return Fail(TEXT("查询耐久与实际材料或修复结果不符"));
                UE_LOG(LogTemp, Display, TEXT("NetworkBlockRepair health=%d/%d cell=%d rev=%d"),
                    HP, Maximum, Request.StartCell, Rev);
                // 完好时界面会阻止提交，此处仍发送一次以验证服务器拒绝且不扣料。
            }
            if (Tool == Block::ETool::Shoot && bA && !Run->bForged)
            {
                Run->Expected = EPlacement::Stale;
                Request.StartCell = Right;
            }
            if (bSide && (!Run->OriginalBox.IsValid() || !Run->OriginalBox->IsCollisionEnabled()))
                return Fail(TEXT("未击穿时重建了碰撞"));
            // 甲刻意不应用换料增量，末页确认触发快照恢复，随后继续用真实射线射击。
            if (bReplace) State->SkipNextBuildDeltaForTest();
        }
        Local->Equip(Request.BlockTool == uint8(Block::ETool::Shoot) ? EGHHeldItem::BlockGun : EGHHeldItem::Empty);
        Run->Pending = Local->SubmitBuild(Request);
        return !Run->Pending ? Fail(TEXT("意图未提交")) : false;
    }));
    return true;
}

bool FGHBlockBridgeNetworkTest::RunTest(const FString&) { return RunBlockBridge(*this,false); }
bool FGHFullBagNetworkTest::RunTest(const FString&) { return RunBlockBridge(*this,false,true); }
bool FGHBlockRepairNetworkTest::RunTest(const FString&) { return RunBlockBridge(*this,true); }
#endif
