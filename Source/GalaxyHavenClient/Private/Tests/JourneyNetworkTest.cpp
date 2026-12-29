#include "Journey/GHJourney.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Building/GHPartShape.h"
#include "Building/GHBlueprintComponent.h"
#include "Data/GHOfferCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Action/GHActions.h"
#include "Animation/GHPoseTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "UI/Surface/SGHPlanetView.h"
#include "Combat/GHTrainingBeast.h"
#include "Combat/GHArrow.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Planet/GHHomeScene.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHStock.h"
#include "Inventory/GHStorageChest.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHCampTest.h"
#include "Tests/GHMeleeApproach.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHSlateTest.h"
#include "Widgets/SViewport.h"

namespace GH::JourneyTests
{
    using Action = EGHAction;
    using Result = EGHResult;
    using Item = Pack::EEntry;
    enum class ECase { CraftAndWear, HarvestRace, GatherQuest, GatherOff, FightAndLoot, QuestTradeSkill, QuestVariant, TransactionReplay, Mill, FacilityVariant, Actions };
    enum class EExpect { Success, Refusal, Full, Replay, Conflict, ResourceRace, Stale, Blocked, NotReady, Busy };

    // 两个客户端各自运行。用公开点位版本和怪物生命同步，只读取自己的背包和委托。
    struct FRun
    {
        FAutomationTestBase& Test;
        MeleeTests::FApproach Approach;
        const TCHAR* Name;
        ECase Scenario;
        bool bFirst = false;
        int32 Step = 0;
        double Started = FPlatformTime::Seconds();
        double Resume = 0;
        int32 Pending = 0;
        int32 PendingLayout = 0;
        EExpect Expected = EExpect::Success;
        FGHReceipt Original;
        FGHJourneyRequest Request;
        FGHJourneyRequest Collected;
        int32 InitialWood = 0;
        int32 LootAmount = 0;
        int32 LootVersion = 0;
        int32 LastHealth = 0;
        int32 Hits = 0;
        uint8 SeenCombo = 0;
        int32 SeenDamage = 0;
        bool bSawCharge = false;
        bool bSawRoll = false;
        FGHBagSlot OriginalGear, SmallGear, LargeGear;
        FGHBagLayout BeforeShrink;
        TOptional<Inventory::FAmounts> AfterCraft;
        bool bWon = false;
        int32 BuildOperation = 0;
        FGHBuildReply Placed;
        int32 PlatformUpload = 0;
        int32 RefitUpload = 0;
        int32 RefitOperation = 0;
        FGHBuildRequest RefitRequest;
        TArray<int32> MillSupports;
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        FVector LocalStart = FVector::ZeroVector;
        FVector RemoteStart = FVector::ZeroVector;

        // PoseMix 复用真实输入和回执的 Actions 路线。两端都观测同一个出招者。
        TWeakObjectPtr<AGHPlanetCharacter> Observed;
        FDelegateHandle PoseHandle;
        EVisibilityBasedAnimTickOption Visibility{};
        int32 Origins[GH::Melee::SwordSteps]{};
        bool bSwordCombo = false;
        int32 Sampled = 0;
        uint8 Captured = 0;
        int32 WeaponStage = 0;
        bool bSawArrow = false;
        GH::PoseTests::FReadyPair Pair;
        bool bMixedRoll = false, bMixedCharge = false, bBadLayer = false;

        ~FRun()
        {
            if (PoseHandle.IsValid()) GH::Animation::OnPose().Remove(PoseHandle);
            if (Observed.IsValid()) Observed->GetMesh()->VisibilityBasedAnimTickOption = Visibility;
        }

        void Observe(const AActor& Actor, const GH::Animation::FPoseInput& Input, const GH::Animation::FPoseTrace& Trace)
        {
            using namespace GH::Animation;
            if (Observed.Get() != &Actor) return;
            const auto& Frame = Input.Action.Frame;
            if (Trace.Plan.Base == EBase::Roll)
            {
                bMixedRoll = true;
                bBadLayer |= Trace.Plan.Upper != EUpper::Free || Trace.Plan.bEquipment;
                return;
            }
            if (Trace.Plan.Upper != EUpper::Combat) return;
            bMixedCharge |= Frame.Motion == EGHMotion::Charge;
            if (Frame.Motion != EGHMotion::Strike) return;
            if (Frame.Combo < 1 || Frame.Combo > GH::Melee::LightSteps(bSwordCombo) || !Frame.OriginPress ||
                Trace.Clip.IsNone() || (bSwordCombo && Trace.Clip != TEXT("SwordRegular")))
            {
                bBadLayer = true;
                return;
            }
            int32& Origin = Origins[Frame.Combo-1];
            if (!Origin)
                UE_LOG(LogTemp,Display,TEXT("PoseMix combo=%d origin=%d seq=%d clip=%s"),Frame.Combo,
                    Frame.OriginPress,Frame.Instance,*Trace.Clip.ToString());
            bBadLayer |= Origin && Origin != Frame.OriginPress;
            Origin = Frame.OriginPress;
            if (FMath::IsNearlyZero(Trace.CorrectionMs))
                bBadLayer |= FMath::Abs(Trace.Phase - Input.Action.Phase) * Frame.DurationMs > Input.Delta*1000.f + 1.f;
            const uint8 Bit = 1 << (Frame.Combo-1);
            // 离屏截图可能阻塞一帧，操作端先发出下一刀的缓存输入，避免读回图像占用接招窗口。
            const bool bCanCapture = !bFirst || Frame.QueuedId || Frame.Combo == GH::Melee::LightSteps(bSwordCombo);
            if (bCanCapture && !(Captured & Bit) && Trace.Phase >= .22f)
            {
                Captured |= Bit;
                GH::PoseTests::CaptureFrame(*FString::Printf(TEXT("Strike%d"),Frame.Combo));
            }
            ++Sampled;
        }

        FRun(FAutomationTestBase& InTest, const TCHAR* InName, ECase InScenario)
            : Test(InTest), Name(InName), Scenario(InScenario) {}

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("Network%s %s 甲=%d 阶段=%d 请求=%d 格位=%d"),
                Name, Reason, bFirst, Step, Pending, PendingLayout));
            return true;
        }

        bool Finish(const FGHJournal& State, const FGHInventorySnapshot& Bag)
        {
            if (PoseHandle.IsValid() && (bBadLayer || !bMixedRoll || !bMixedCharge || !Origins[0] ||
                Origins[0] >= Origins[1] || Origins[1] >= Origins[2] || (bSwordCombo && Origins[2] >= Origins[3])))
                return Fail(*FString::Printf(TEXT("混合姿态异常 违例=%d 翻滚=%d 蓄力=%d 来源=%d/%d/%d 采样=%d"),
                    bBadLayer,bMixedRoll,bMixedCharge,Origins[0],Origins[1],Origins[2],Sampled));
            UE_LOG(LogTemp, Display, TEXT("Network%s OK first=%d won=%d hits=%d journal=%d inventory=%d layout=%d wood=%d metal=%d balance=%lld"),
                Name, bFirst, bWon, Hits, State.Revision, Bag.Revision, Bag.Layout.Version,
                Bag.Quantity(Inventory::Wood), Bag.Quantity(Inventory::Metal), State.Wallet.Balance);
            return true;
        }

        bool Accepts(const FGHReceipt& Reply) const
        {
            if (Expected == EExpect::Replay)
                return Reply.bReplay && Reply.Result == Original.Result && Reply.Revision == Original.Revision &&
                    Reply.Inventory == Original.Inventory && Reply.Layout == Original.Layout;
            if (Reply.bReplay) return false;
            switch (Expected)
            {
            case EExpect::Success: return Reply.Result == Result::Success;
            case EExpect::Busy: return Reply.Result == Result::Busy;
            case EExpect::Blocked: return Reply.Result == Result::Blocked;
            case EExpect::NotReady: return Reply.Result == Result::NotReady;
            case EExpect::Refusal:
                switch (Request.Action)
                {
                case Action::Collect:
                case Action::Loot: return Reply.Result == Result::NotReady;
                case Action::Accept:
                case Action::Learn:
                case Action::TurnIn: return Reply.Result == Result::Already;
                case Action::Trade: return Request.DefinitionId == 1003 && Reply.Result == Result::Funds;
                case Action::Dash: return Reply.Result == Result::Cooldown;
                case Action::Charge: return Reply.Result == Result::NoTarget;
                case Action::ReleaseCharge: return Reply.Result == Result::NoTarget;
                case Action::BuildMill: return Reply.Result == Result::NoFloor;
                default: return false;
                }
            case EExpect::Full: return Reply.Result == Result::NoRoom;
            case EExpect::Conflict: return Reply.Result == Result::Invalid;
            case EExpect::ResourceRace: return Reply.Result == Result::Success || Reply.Result == Result::Stale ||
                                               Reply.Result == Result::Depleted;
            case EExpect::Stale: return Reply.Result == Result::Stale;
            default: return false;
            }
        }

        bool Wait(UGHJourney& Journey, int32 RequestId, int32 Next, EExpect Expect = EExpect::Success)
        {
            Pending = RequestId;
            Request = Journey.LastRequest();
            Expected = Expect;
            Step = Next;
            return Pending ? false : Fail(TEXT("请求没有发出"));
        }

        bool Send(UGHJourney& Journey, Action Intent, int32 Next, EExpect Expect = EExpect::Success)
        {
            auto* Target = Intent == Action::Charge ? Journey.State().Camp->Beast.Get() : nullptr;
            return Wait(Journey, Journey.Send(Intent, 0, Target), Next, Expect);
        }

        bool Resend(UGHJourney& Journey, FGHJourneyRequest Intent, int32 Next, EExpect Expect)
        {
            Original = Journey.Last();
            Journey.ServerAct(Intent);
            Pending = Intent.Id;
            Request = Intent;
            Expected = Expect;
            Step = Next;
            return false;
        }

        // 同一批泥土按一份一格拆分，使用实际背包 RPC，等待每次布局复制。
        bool Split(UGHInventoryComponent& PackComponent)
        {
            const auto& Layout = PackComponent.GetSnapshot().Layout;
            const int32 From = Layout.Slots.IndexOfByPredicate([](const FGHBagSlot& Cell)
                { return Cell.Item() == Item::Soil && Cell.Count > 1; });
            if (From == INDEX_NONE) return Fail(TEXT("拆分需要 -GHJourneyTest 的 40 份泥土"));
            PendingLayout = Layout.Version + 1;
            PackComponent.ServerMove(From, Layout.FreeSlot(), 1, Layout.Version);
            return false;
        }

        bool Sort(UGHInventoryComponent& PackComponent, int32 Next)
        {
            PendingLayout = PackComponent.GetSnapshot().Layout.Version + 1;
            PackComponent.ServerSort(PendingLayout - 1);
            Step = Next;
            return false;
        }

        bool Tick()
        {
            const double Now = FPlatformTime::Seconds();
            if (Now - Started > 100.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? Cast<AGHPlanetCharacter>(PC->GetPawn()) : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* PackComponent = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Journey || !PackComponent || World->GetNetMode() != NM_Client)
                return false;
            const auto& Bag = PackComponent->GetSnapshot();
            const auto& State = Journey->State();
            const auto& Reply = Journey->Last();
            if (!Bag.Revision || !Bag.Layout.Version || Bag.Layout.Version < PendingLayout) return false;
            PendingLayout = 0;
            if (Pending)
            {
                if (Reply.Id != Pending || Reply.Action != Request.Action ||
                    (Expected == EExpect::Replay && !Reply.bReplay && Reply.Result == Result::Success)) return false;
                if (Reply.DefinitionId != Request.DefinitionId || Reply.CatalogVersion != Request.CatalogVersion) return false;
                if (!Accepts(Reply))
                    return Fail(*FString::Printf(TEXT("裁决不符 操作=%d 预期=%d 实际=%d 重放=%d"),
                        int32(Request.Action), int32(Expected), int32(Reply.Result), Reply.bReplay));
                if (State.Revision < Reply.Revision || Bag.Revision < Reply.Inventory || Bag.Layout.Version < Reply.Layout)
                    return false;
                if ((Expected == EExpect::Refusal || Expected == EExpect::Full ||
                    Expected == EExpect::Blocked || Expected == EExpect::NotReady || Expected == EExpect::Busy ||
                    (Scenario == ECase::FacilityVariant && Expected == EExpect::Conflict)) &&
                    (Request.Inventory != Bag.Revision || Request.Layout != Bag.Layout.Version || Request.Journal != State.Revision))
                    return Fail(TEXT("拒绝后背包或日志版本变化"));
                Pending = 0;
            }
            if (Step == 0)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (Scenario == ECase::FacilityVariant)
                {
                    // 第一端独自建厂并完成工单，第二端收到启动信号后才进场。
                    bFirst = !FParse::Param(FCommandLine::Get(), TEXT("GHJourneyObserver"));
                    InitialWood = Bag.Quantity(Inventory::Wood);
                    return Send(*Journey, Action::Open, 1);
                }
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole() != ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    const int32 Peer = Other->GetPlayerState()->GetPlayerId();
                    const int32 Player = Local->GetPlayerState()->GetPlayerId();
                    if (Peer == Player) continue;
                    bFirst = Player < Peer;
                    Partner = Other;
                    if (FCString::Strcmp(Name,TEXT("WeaponArt")) == 0)
                    {
                        if (!Pair.Ready(*Local,*Other,bFirst)) return false;
                        bSwordCombo = true;
                        WeaponStage = 1;
                    }
                    if (WeaponStage || FCString::Strcmp(Name,TEXT("PoseMix")) == 0)
                    {
                        Observed = bFirst ? Local : Other;
                        Visibility = Observed->GetMesh()->VisibilityBasedAnimTickOption;
                        Observed->GetMesh()->VisibilityBasedAnimTickOption =
                            EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
                        PoseHandle = GH::Animation::OnPose().AddRaw(this,&FRun::Observe);
                    }
                    LocalStart = Local->GetActorLocation();
                    RemoteStart = Other->GetActorLocation();
                    InitialWood = Bag.Quantity(Inventory::Wood);
                    return Send(*Journey, Action::Open, 1);
                }
                return false;
            }
            if (!IsValid(State.Camp) || Now < Resume) return false;
            switch (Scenario)
            {
            case ECase::CraftAndWear: return Craft(*Journey, *PackComponent);
            case ECase::HarvestRace: return Race(*Journey, Bag);
            case ECase::GatherQuest:
            case ECase::GatherOff: return Gather(*Journey, *PackComponent);
            case ECase::TransactionReplay: return Replay(*Journey, Bag);
            case ECase::Mill: return Mill(*Journey, Bag, *Local);
            case ECase::FacilityVariant: return FacilityVariant(*Journey, Bag, *Local);
            case ECase::Actions: return Actions(*Journey, Bag, *Local, Now);
            case ECase::QuestVariant:
            case ECase::FightAndLoot:
            case ECase::QuestTradeSkill: return Encounter(*Journey, *PackComponent, *Local, Now);
            }
            return Fail(TEXT("测试编号无效"));
        }

        static void ToggleCamp()
        {
            auto& Slate = FSlateApplication::Get();
            const FKeyEvent Key(EKeys::J, FModifierKeysState(), 0, false, 0, 0);
            Slate.ProcessKeyDownEvent(Key);
            Slate.ProcessKeyUpEvent(Key);
        }

        bool PlaceFloor(AGHPlanetCharacter& Local, AGHPlanetCharacter* Other = nullptr)
        {
            using namespace GH::Building;
            auto* Book = Local.GetController()->FindComponentByClass<UGHBlueprintComponent>();
            if (!Book) return Fail(TEXT("缺少组合组件"));
            if (!PlatformUpload)
            {
                FBlueprintDesign Design;
                for (int32 Y : {0,-20,20,-40,40,-60,60})
                {
                    auto& P = Design.Parts.AddDefaulted_GetRef();
                    P.Kind = EPart::Module;
                    P.Id = Design.Parts.Num();
                    P.LocalCm = FIntVector(0,Y,10);
                    P.Spec.Material = 1;
                    P.Spec.Shape = EGHShape::Rod2;
                    P.Rotation = 2;
                }
                PlatformUpload = Book->Register(Design);
                return PlatformUpload ? false : Fail(TEXT("台面设计登记未发送"));
            }
            if (Book->Completed() != PlatformUpload) return false;
            if (Book->Result() != EPlacement::Ready) return Fail(TEXT("台面设计登记失败"));
            const FVector Mid = Other ? (Local.GetActorLocation() + Other->GetActorLocation()) * .5 : Local.GetActorLocation();
            const FVector Up = Planet::FrameFor(Local.GetWorld()).UpAt(Mid);
            const FVector Across = Other ? Up.Cross(Other->GetActorLocation() - Local.GetActorLocation()).GetSafeNormal() :
                Local.GetActorForwardVector();
            for (double Range : {450., 400., 500., 360.})
            for (int32 Angle = 0; Angle < 360; Angle += 15)
            {
                const FVector Eye = Mid + Across.RotateAngleAxis(Angle, Up) * Range + Up * 250;
                FConstructionPlan Plan;
                FGHBuildRequest Build;
                if (Book->Preview(Eye,-Up,0,false,Plan,Build) != EPlacement::Ready ||
                    Plan.Added.Num() != 7 || Plan.Cost.Required(Stock::Index(1,EGHShape::Rod2)) != 7) continue;
                const auto Mount = AGHFieldStation::MillPose(Plan.Added[0]);
                TArray<int32> Supports;
                if (!Mount || !AGHFieldStation::MillSupport(*Mount,Plan.Added,Supports) || Supports.Num() != 7)
                    continue;
                const FVector Center = Mount->GetLocation();
                // 参与建厂的玩家都必须能看到建成后的台面，射线终点稍离开实体表面。
                const auto CanSeeTop = [&](const AGHPlanetCharacter& Walker)
                {
                    const FVector From = Walker.GetActorLocation() + Walker.GetActorUpVector() * 50;
                    return FVector::Dist(Center, Walker.GetActorLocation()) <= 590 &&
                        Mount->InverseTransformPosition(From).Z > 10 &&
                        !Local.GetWorld()->LineTraceTestByChannel(From, Center + Mount->GetUnitAxis(EAxis::Z), ECC_Visibility,
                            FCollisionQueryParams(SCENE_QUERY_STAT(MillTest), true, &Walker));
                };
                if (!CanSeeTop(Local) || (Other && !CanSeeTop(*Other))) continue;
                BuildOperation = Local.Construction().SubmitBuild(Build);
                ++Step;
                return false;
            }
            return Fail(TEXT("未找到空地"));
        }

        bool Mill(UGHJourney& Journey, const FGHInventorySnapshot& Bag, AGHPlanetCharacter& Local)
        {
            using namespace GH::Building;
            auto* World = Local.GetWorld();
            const auto* Galaxy = World->GetGameState<AGHGalaxyGameState>();
            if (!Galaxy || !Galaxy->Planet().Structures().IsReady()) return false;
            const auto& State = Journey.State();
            const auto& Pieces = Galaxy->Planet().Structures().Pieces();
            if (!bFirst)
            {
                // 在同一台面上重复申请，不能扣掉第二人的木材。
                if (Step == 1)
                {
                    for (auto* Station : TActorRange<AGHFieldStation>(World))
                        if (Station->FloorId && !Pieces.IsEmpty())
                            return Wait(Journey, Journey.SendDefinition(Action::BuildMill, 8001), 2, EExpect::Refusal);
                    return false;
                }
                if (Bag.Quantity(Inventory::Wood) != InitialWood || Bag.StockCount(1,EGHShape::Rod2) != 7 || State.Mill)
                    return Fail(TEXT("重复建厂扣料"));
                return Finish(State, Bag);
            }
            if (Step == 9)
            {
                const auto& Removed = Local.Construction().GetBuildReply();
                if (Removed.Operation != BuildOperation) return false;
                if (Removed.Result != EPlacement::Ready) return Fail(TEXT("领取后拆除台面仍被拒绝"));
                if (Galaxy->Planet().Structures().Revision() < Removed.Revision || Bag.Revision < Removed.InventoryRevision ||
                    IsValid(State.Mill)) return false;
                int32 Lost = 0;
                for (const auto& P : Pieces) Lost += int32(P.bRemoved);
                if (Removed.Revision != Placed.Revision+1 || Pieces.Num() != 7 || Lost != 1 ||
                    State.Order.Stage != EGHOrder::Collected || Bag.Quantity(Inventory::Plank) != 1 ||
                    Bag.Quantity(Inventory::Wood) != InitialWood+5 || Bag.StockCount(1,EGHShape::Rod2))
                    return Fail(TEXT("失去支撑后工厂、成品或拆除返料不符"));
                UE_LOG(LogTemp,Display,TEXT("NetworkMill collected=1 released=%d removed=1 wood_return=10 plank=1"),
                    MillSupports.Num());
                return Finish(State,Bag);
            }
            if (Step == 3) Placed = Local.Construction().GetBuildReply();
            if (Step >= 3)
            {
                if (Placed.Operation != BuildOperation || Galaxy->Planet().Structures().Revision() < Placed.Revision ||
                    Bag.Revision < Placed.InventoryRevision) return false;
                if (Placed.Result != EPlacement::Ready || Galaxy->Planet().Structures().Revision() != Placed.Revision ||
                    Pieces.Num() != 7 || Pieces[0].Id != Placed.PieceId ||
                    Pieces.ContainsByPredicate([](const FPiece& P){
                        return !P.GroundModule() || P.Spec.Shape != EGHShape::Rod2 || P.Spec.Material != 1 ||
                            !P.Fixed() || P.Drill.Edited();
                    }))
                    return Fail(TEXT("台面未建成或遭到钻切"));
            }
            if (Step >= 5 && Step <= 7)
            {
                // 钻机回执和工单复制走不同通道。期间只允许原工单自然完工一次。
                const auto& Start = Journey.Last();
                const bool bReady = State.Order.Stage == EGHOrder::Ready;
                if (!IsValid(State.Mill) || !State.Mill->HasSupport() ||
                    (!bReady && State.Order.Stage != EGHOrder::Running) || State.Revision != Start.Revision + int32(bReady) ||
                    State.Order.Id != Request.OrderId + 1 || State.Order.DefinitionId != Request.DefinitionId ||
                    State.Order.FacilityId != 8001 || State.Order.Consumed(Inventory::Wood) != 2 || State.Order.Produced(Inventory::Plank) != 1 ||
                    Bag.Revision != Start.Inventory || Bag.Layout.Version != Start.Layout ||
                    Bag.Quantity(Inventory::Wood) != InitialWood - 5 || Bag.Quantity(Inventory::Plank))
                    return Fail(TEXT("钻切前后锯木厂、工单或库存变化"));
                // 开工回执与设施保护标记分属不同对象，先等中央承重杆的标记到达。
                if (Step == 5 && !AGHFieldStation::InUse(*World,Placed.PieceId)) return false;
                for (const auto& Part : Pieces)
                    if ((CheckDismantle(*World,Part) == EPlacement::MillInUse) != MillSupports.Contains(Part.Id))
                        return Fail(TEXT("工单保护范围与真实台面足迹不一致"));
            }
            switch (Step)
            {
            case 1:
                return Send(Journey, Action::Harvest, 2);
            case 2:
            {
                if (Bag.StockCount(1,EGHShape::Rod2) != 7) return Fail(TEXT("台面施工前应有七根两米方材"));
                for (auto* Peer : TActorRange<AGHPlanetCharacter>(World))
                    if (Peer != &Local && Peer->GetLocalRole() == ROLE_SimulatedProxy) return PlaceFloor(Local, Peer);
                return false;
            }
            case 4:
            {
                if (!IsValid(State.Mill)) return false;
                if (!State.Mill->HasSupport()) return false;
                if (State.Mill->FacilityId != 8001 ||
                    FMath::Abs(Pieces[0].Floor.InverseTransformPosition(State.Mill->GetActorLocation()).Z-20.) > 1. ||
                    Bag.Quantity(Inventory::Wood) != InitialWood - 3)
                    return Fail(TEXT("锯木厂归属或成本错误"));
                // 服务端可以把设施居中或横移半格。由实际安装位置反算足迹，消除 Actor 复制的位置量化。
                auto Mount = AGHFieldStation::MillPose(Pieces[0]);
                if (!Mount) return Fail(TEXT("中央木方缺少顶面"));
                const double Shift = Mount->InverseTransformPosition(State.Mill->GetActorLocation()).Y;
                Mount->AddToTranslation(Mount->GetUnitAxis(EAxis::Y)*FMath::GridSnap(Shift,10.));
                if (!AGHFieldStation::MillSupport(*Mount,Pieces,MillSupports) ||
                    !MillSupports.Contains(Placed.PieceId) || (MillSupports.Num()!=6 && MillSupports.Num()!=7))
                    return Fail(TEXT("无法从已建锯木厂还原承重成员"));
                UE_LOG(LogTemp, Display, TEXT("NetworkMill module floor=%d top=20 rods=7->0"), Pieces[0].Id);
                return Wait(Journey, Journey.SendDefinition(Action::StartRecipe, 2001), 5);
            }
            case 3:
            case 5:
            {
                const auto& Part = Pieces[0];
                auto* Book = Local.GetController()->FindComponentByClass<UGHBlueprintComponent>();
                if (!Book) return Fail(TEXT("缺少现场改造组件"));
                // 斜坡上组合可用边杆定位，公共坐标原点不一定在中央木方上。
                const FVector Center = Part.Pose().GetLocation();
                const FVector Up = Part.Floor.GetUnitAxis(EAxis::Z);
                const FVector Eye = Center + Up * 140;
                Planet::FTerrainBrush Brush(Planet::ETool::Dig, 6);
                Brush.Tune(World);
                FHitResult Hit;
                Planet::FDrillStroke Cut;
                if (Local.TerrainTool().TraceBrush(Brush,Eye,-Up,Hit) != Planet::EBrushResult::Ready ||
                    !Part.Owns(Cast<UGHBuildingBox>(Hit.GetComponent())) || !Cut.Advance(0,Hit,Brush.CuttingRadiusCm()))
                    return Fail(TEXT("钻机未命中同一台面"));
                const auto Opening = Galaxy->Planet().Structures().CheckOpening(Cut,0);
                if (Step == 3)
                {
                    if (Bag.StockCount(1,EGHShape::Rod2) != 0 || Bag.Revision != Placed.InventoryRevision)
                        return Fail(TEXT("台面应一次扣完七根方材"));
                    if (Opening != EPlacement::Ready || CheckDismantle(*World, Part) != EPlacement::Ready)
                        return Fail(TEXT("未建厂就禁止钻切台面"));
                    // 先登记并报价真实改造，确认替换平台木方的唯一阻碍是后来开工的设施。
                    if (!RefitUpload)
                    {
                        FBlueprintDesign Draft;
                        if (Bag.StockCount(2,EGHShape::Rod2) != 1 || !Part.GroundModule() || !Part.Contacts)
                            return Fail(TEXT("改造前缺少两米石材或目标未接地"));
                        const auto From = Local.GetActorLocation()+Local.GetActorUpVector()*50.;
                        FCollisionQueryParams Query(SCENE_QUERY_STAT(MillRefit),true,&Local);
                        if (Part.Body.IsValid()) Query.AddIgnoredComponent(Part.Body.Get());
                        UE_LOG(LogTemp,Display,TEXT("NetworkMill refit wood=%d stone=%d anchor=%d contacts=%d center_blocked=%d top_blocked=%d"),
                            Bag.StockCount(1,EGHShape::Rod2),Bag.StockCount(2,EGHShape::Rod2),Part.FloorId,Part.Contacts,
                            int32(World->LineTraceTestByChannel(From,Center,ECC_Visibility,Query)),
                            int32(World->LineTraceTestByChannel(From,Center+Up*10.,ECC_Visibility,Query)));
                        if (CaptureBlueprint(Pieces,{Part.Id},Part.Id,Draft) != EPlacement::Ready)
                            return Fail(TEXT("采集锯木厂台面木方失败"));
                        Draft.Parts[0].Spec.Material = 2;
                        RefitUpload = Book->RegisterRefit(Draft,{Part.Id},Part.Id);
                        return RefitUpload ? false : Fail(TEXT("原地换材登记失败"));
                    }
                    if (Book->Completed() != RefitUpload) return false;
                    FConstructionPlan Plan;
                    const auto Status = Book->Preview(Eye,-Up,0,false,Plan,RefitRequest);
                    if (Book->Result() != EPlacement::Ready || Status != EPlacement::Ready ||
                        Plan.Retired != TArray<int32>{0} || Plan.Added.Num() != 1 ||
                        Plan.Added[0].Id == Part.Id || Plan.Cost.Required(Stock::Index(2,EGHShape::Rod2)) != 1)
                        return Fail(*FString::Printf(TEXT("开工前中央木方换料失败 登记=%d 预览=%d 移除=%d 新增=%d 石料=%d 报价=%d"),
                            int32(Book->Result()),int32(Status),Plan.Retired.Num(),Plan.Added.Num(),
                            Bag.StockCount(2,EGHShape::Rod2),Plan.Cost.Required(Stock::Index(2,EGHShape::Rod2))));
                    return Wait(Journey, Journey.SendDefinition(Action::BuildMill, 8001), 4);
                }
                if (Opening != EPlacement::MillInUse || CheckDismantle(*World, Part) != EPlacement::MillInUse)
                    return Fail(TEXT("本地预览未保护工单台面"));
                FGHBuildRequest Intent, Build;
                Intent.Eye = Eye;
                Intent.Aim = -Up;
                Intent.Spec.Material = 2;
                Intent.Spec.Shape = EGHShape::Rod2;
                FConstructionPlan Preview;
                if (Local.Construction().PreviewStock(Intent,Preview,Build) == EPlacement::Ready)
                    return Fail(TEXT("新增方材不得占用锯木厂的操作区"));
                if (!RefitOperation)
                {
                    FConstructionPlan Plan;
                    if (Book->Preview(Eye,-Up,0,false,Plan,Build) != EPlacement::MillInUse ||
                        !Plan.Retired.IsEmpty() || !Plan.Added.IsEmpty())
                        return Fail(TEXT("加工期间不能替换台面方材"));
                    // 施工和开工已改变库存，使用当前版本以排除旧报价拒绝。
                    RefitRequest.InventoryRevision = Bag.Revision;
                    RefitOperation = Local.Construction().SubmitBuild(RefitRequest);
                    return RefitOperation ? false : Fail(TEXT("未能验证专服改造保护"));
                }
                const auto& Rejected = Local.Construction().GetBuildReply();
                if (Rejected.Operation != RefitOperation) return false;
                if (Rejected.Result != EPlacement::MillInUse || Rejected.Action != EGHBuildAction::Blueprint ||
                    Rejected.Revision != Placed.Revision || Rejected.PieceId ||
                    Rejected.InventoryRevision != Bag.Revision || Bag.StockCount(2,EGHShape::Rod2) != 1)
                    return Fail(*FString::Printf(TEXT("专服改造拒绝或库存状态不符，结果 %d"),int32(Rejected.Result)));
                UE_LOG(LogTemp,Display,TEXT("NetworkMill refit protected=1 floor=%d rev=%d inventory=%d"),
                    Part.Id,Placed.Revision,Bag.Revision);
                // 即使客户端已拦截，仍发送同一命中，核对专服独立判定的拒绝原因。
                Local.Hands().EquipEntry(Item::Tunnel);
                if (Local.HeldItem() != EGHHeldItem::Drill) return Fail(TEXT("未能装备钻机"));
                FGHTerrainRequest Drill(*Galaxy, Brush, Eye, -Up, Hit.ImpactPoint);
                Drill.InventoryRevision = Bag.Revision;
                Drill.TargetPiece = Part.Id;
                Local.TerrainTool().SubmitTerrain(Drill);
                Step = 6;
                return false;
            }
            case 6:
                if (!Local.WasToolRejected()) return false;
                if (Local.GetToolFeedback().ToString() != TEXT("请先完成支撑上的生产工单"))
                    return Fail(*FString::Printf(TEXT("钻切未触达设施保护，反馈为 %s"), *Local.GetToolFeedback().ToString()));
                UE_LOG(LogTemp, Display, TEXT("NetworkMill drill protected=1 floor=%d rev=%d order=%d inventory=%d"),
                    Placed.PieceId, Placed.Revision, State.Order.Id, Bag.Revision);
                Step = 7;
                return false;
            case 7:
                if (State.Order.Stage != EGHOrder::Ready) return false;
                return Send(Journey, Action::Collect, 8);
            case 8:
            {
                if (Bag.Quantity(Inventory::Plank) != 1 || Bag.Quantity(Inventory::Wood) != InitialWood - 5)
                    return Fail(TEXT("台面工单产出错误"));
                for (const auto& Part : Pieces)
                    if (CheckDismantle(*World,Part) != EPlacement::Ready) return false;
                // 实际拆掉一根支撑，让服务端根据剩余覆盖撤销设施，已领成品仍留在背包。
                FGHBuildRequest Intent, Actual;
                Intent.Action = EGHBuildAction::Dismantle;
                Intent.Eye = Local.GetActorLocation()+Local.GetActorUpVector()*50.;
                for (const auto& Part : Pieces)
                {
                    if (!MillSupports.Contains(Part.Id)) continue;
                    const auto Top = Part.Pose().GetLocation()+Part.Floor.GetUnitAxis(EAxis::Z)*9.9;
                    Intent.Aim = (Top-Intent.Eye).GetSafeNormal();
                    FConstructionPlan Plan;
                    if (Local.Construction().PreviewStock(Intent,Plan,Actual) != EPlacement::Ready || Plan.Retired.Num()!=1 ||
                        !Pieces.IsValidIndex(Plan.Retired[0]) || !MillSupports.Contains(Pieces[Plan.Retired[0]].Id) ||
                        Plan.Cost.Returns[Inventory::Wood] != 10*Stock::UnitsPerItem) continue;
                    BuildOperation = Local.Construction().SubmitBuild(Actual);
                    Step = 9;
                    return BuildOperation ? false : Fail(TEXT("领取后未能发送拆除请求"));
                }
                return Fail(TEXT("领取后没有可拆除的台面支撑"));
            }
            }
            return Fail(TEXT("未知建厂步骤"));
        }

        // 专服额外配置砖坊。先尝试在营地违规开工，再通过真实面板建造和下单。
        bool FacilityVariant(UGHJourney& Session, const FGHInventorySnapshot& Bag, AGHPlanetCharacter& Local)
        {
            using namespace GH::Inventory;
            auto* World = Local.GetWorld();
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game || !Game->Planet().Structures().IsReady()) return false;
            const auto& Catalog = Game->Catalogs().Offers();
            if (!Catalog.Shops.Version || !Catalog.Recipes.Version || !Catalog.Facilities.Version) return false;
            const auto* Facility = Offers::ResolveDefinition(Action::BuildMill, 8091, World);
            const auto* Work = Offers::ResolveDefinition(Action::StartRecipe, 2097, World);
            if (!Facility || Facility->Label != TEXT("砖坊") || Facility->Inputs.Num() != 1 ||
                Facility->Inputs[0].Item != Wood || Facility->Inputs[0].Quantity.Get(World) != 2 ||
                !Work || Work->FacilityId != 8091 || Work->Material() != Brick || Work->Quantity.Get(World) != 2 ||
                Work->DurationMs.Get(World) != 2000 || Work->Inputs.Num() != 2)
                return Fail(TEXT("客户端未收到砖坊费用、专用配方或产物"));
            const auto& State = Session.State();
            const auto& Pieces = Game->Planet().Structures().Pieces();
            if (!bFirst)
            {
                if (State.Mill || State.Order.Stage != EGHOrder::Idle || State.Order.Id || State.Order.DefinitionId ||
                    State.Order.FacilityId || State.Order.Consumed(Wood) || State.Order.Consumed(Metal) || State.Order.Produced(Brick) ||
                    Bag.Quantity(Metal) || Bag.Quantity(Brick))
                    return Fail(TEXT("晚加入者收到他人的设施归属、工单或物资"));
                if (Pieces.IsEmpty()) return false;
                AGHFieldStation* Station = nullptr;
                for (auto* Actor : TActorRange<AGHFieldStation>(World))
                    if (Actor->FloorId && Actor->FacilityId == 8091) Station = Actor;
                if (!Station || !Station->HasSupport()) return false;
                if (Station->FacilityId != 8091) return Fail(TEXT("晚加入者设施编号不符"));
                const bool bProtected = AGHFieldStation::InUse(*World, Station->FloorId);
                if (Step == 1)
                {
                    // 采木通知第一端已看到未领取保护。先等矿脉刷新，避免旧版采集请求。
                    if (!bProtected || State.Camp->Metal != 3) return false;
                    return Send(Session, Action::Harvest, 2);
                }
                if (bProtected) return false;
                if (Bag.Quantity(Wood) != InitialWood + 1) return Fail(TEXT("晚加入者采木库存不符"));
            }
            else
            {
                switch (Step)
                {
                case 1: return Send(Session, Action::Mine, 2);
                case 2:
                    return Wait(Session, Session.SendDefinition(Action::StartRecipe, 2097), 3, EExpect::Conflict);
                case 3:
                    if (State.Order.Id || Bag.Quantity(Wood) != InitialWood || Bag.Quantity(Metal) != 3)
                        return Fail(TEXT("错站开工仍扣料或生成工单"));
                    return PlaceFloor(Local);
                case 4:
                    if (Local.Construction().GetBuildReply().Operation != BuildOperation) return false;
                    if (Local.Construction().GetBuildReply().Result != Building::EPlacement::Ready) return Fail(TEXT("砖坊台面放置失败"));
                    if (Pieces.IsEmpty() || Bag.Revision < Local.Construction().GetBuildReply().InventoryRevision) return false;
                    if (Pieces.Num() != 7 || !Pieces[0].GroundModule() || Bag.StockCount(1,EGHShape::Rod2))
                        return Fail(TEXT("砖坊台面应扣除七根落地方材"));
                    ToggleCamp();
                    ++Step;
                    return false;
                case 5:
                case 6:
                {
                    const bool bBuild = Step == 5;
                    if (!bBuild)
                    {
                        if (!IsValid(State.Mill)) return false;
                        if (!State.Mill->HasSupport()) return false;
                        if (State.Mill->FacilityId != Facility->Id ||
                            Bag.Quantity(Wood) != InitialWood - 2 || Bag.Quantity(Metal) != 3)
                            return Fail(TEXT("砖坊编号、归属或建造费用不符"));
                    }
                    const int32 Id = bBuild ? Facility->Id : Work->Id;
                    const auto Op = bBuild ? Action::BuildMill : Action::StartRecipe;
                    const auto View = FSlateApplication::Get().GetGameViewport();
                    if (!View) return false;
                    if (bBuild && Camp::ClickDefinition(View.ToSharedRef(), Action::StartRecipe, Work->Id))
                        return Fail(TEXT("未建造砖坊就能点击专用配方"));
                    const int32 Before = Session.LastRequest().Id;
                    if (!Camp::ClickDefinition(View.ToSharedRef(), Op, Id)) return false;
                    Request = Session.LastRequest();
                    if (Request.Id != Before + 1 || Request.Action != Op || Request.DefinitionId != Id ||
                        Request.CatalogVersion != Catalog.For(Op).Version || Request.PriceVersion != Offers::QuoteVersion(Op, World))
                        return Fail(TEXT("面板未提交对应的设施、工单或报价版本"));
                    Pending = Request.Id;
                    Expected = EExpect::Success;
                    ++Step;
                    return false;
                }
                case 7:
                    if (State.Order.Id != 1 || State.Order.DefinitionId != 2097 || State.Order.FacilityId != 8091 ||
                        State.Order.DurationMs != 2000 || State.Order.Consumed(Wood) != 1 || State.Order.Consumed(Metal) != 1 ||
                        State.Order.Produced(Brick) != 2 || State.Order.Produced(Plank) || Bag.Quantity(Wood) != InitialWood - 3 ||
                        Bag.Quantity(Metal) != 2 || Bag.Quantity(Brick))
                        return Fail(TEXT("砖坊工单投入、产出或耗时快照错误"));
                    if (State.Order.Stage != EGHOrder::Ready || !AGHFieldStation::InUse(*World, Pieces[0].Id)) return false;
                    UE_LOG(LogTemp, Display, TEXT("NetworkFacilityVariant ready"));
                    ++Step;
                    return false;
                case 8:
                    if (State.Camp->Wood) return false;
                    return Send(Session, Action::Collect, 9);
                case 9: return Send(Session, Action::Collect, 10, EExpect::NotReady);
                default:
                    if (State.Order.Stage != EGHOrder::Collected || Bag.Quantity(Wood) != InitialWood - 3 ||
                        Bag.Quantity(Metal) != 2 || Bag.Quantity(Brick) != 2 || Bag.Quantity(Plank))
                        return Fail(TEXT("砖坊产物丢失或重复领取"));
                }
            }
            UE_LOG(LogTemp, Display, TEXT("NetworkFacilityVariant OK first=%d facility=8091 recipe=2097 brick=%d shops=%d recipes=%d facilities=%d"),
                bFirst, Bag.Quantity(Brick), Catalog.Shops.Version, Catalog.Recipes.Version, Catalog.Facilities.Version);
            return true;
        }

        bool Craft(UGHJourney& Journey, UGHInventoryComponent& PackComponent)
        {
            const auto& Bag = PackComponent.GetSnapshot();
            const auto& Layout = Bag.Layout;
            const auto& State = Journey.State();
            const auto* World = Journey.GetWorld();
            const auto* Game = World->GetGameState<AGHGalaxyGameState>();
            if (!Game || !Game->Catalogs().Offers().Recipes.Version || !Game->Catalogs().ItemVersion()) return false;
            if (Game->Catalogs().ItemVersion() != Pack::ItemCatalogVersion()) return Fail(TEXT("客户端物品目录版本不符"));
            const auto& Catalog = Game->Catalogs().Offers();
            if (!Catalog.Shops.Version) return false;
            // 夹具中的商品与配方同号。按实际产物选取交易、工单和两款背包。
            const auto* Variant = Catalog.Recipes.Entries.FindByPredicate([&Catalog](const auto& Row)
            {
                const auto* Product = Row.EquipmentProduct();
                const auto* Shop = Catalog.Shops.Find(Row.Id);
                return Product && Product->ExtraSlots && Shop && Shop->Kind == EGHOfferKind::Buy &&
                    Row.Inputs.ContainsByPredicate([Shop](const auto& Cost){ return Cost.Item == Shop->Material(); });
            });
            const auto* Base = Catalog.Recipes.Entries.FindByPredicate([Variant](const auto& Row)
            {
                const auto* Product = Row.EquipmentProduct();
                return &Row != Variant && Product && Product->ExtraSlots > 0;
            });
            const auto* Work = Catalog.Recipes.Entries.FindByPredicate([](const auto& Row)
            {
                return Row.Kind == EGHOfferKind::Work && !Row.FacilityId && Row.Material() == Inventory::Plank &&
                    Row.Inputs.Num() == 1 && Row.Inputs[0].Item == Inventory::Wood;
            });
            const auto* Sale = Catalog.Shops.Entries.FindByPredicate([](const auto& Row)
                { return Row.Kind == EGHOfferKind::Sell && Row.Material() == Inventory::Wood; });
            if (!Base || !Variant || !Work || !Sale) return Fail(TEXT("测试目录缺少双背包、木板工单或配套交易"));
            const auto* Small = Base;
            const auto* Large = Variant;
            if (Small->EquipmentProduct()->ExtraSlots > Large->EquipmentProduct()->ExtraSlots) Swap(Small, Large);
            const int32 Low = Small->EquipmentProduct()->ExtraSlots;
            const int32 High = Large->EquipmentProduct()->ExtraSlots;
            const int32 WearIndex = Pack::WearSlot(Small->EquipmentProduct()->Slot);
            if (Low <= 0 || Low >= High || !Layout.Slots.IsValidIndex(WearIndex) ||
                WearIndex != Pack::WearSlot(Large->EquipmentProduct()->Slot)) return Fail(TEXT("两款装备须同部位且容量不同"));
            const auto& Worn = Layout.Slots[WearIndex];
            const auto Click = [&](Action Op, int32 Id, int32 From = INDEX_NONE, EExpect Expect = EExpect::Success)
            {
                const auto View = FSlateApplication::Get().GetGameViewport();
                if (!View) return false;
                const int32 Previous = Journey.LastRequest().Id;
                const bool Equipment = Op == Action::Wear || Op == Action::Remove;
                if (Equipment ? !Camp::ClickEquipment(View.ToSharedRef(), Id)
                              : !Camp::ClickDefinition(View.ToSharedRef(), Op, Id)) return false;
                const auto& Intent = Journey.LastRequest();
                if (Intent.Id != Previous + 1 || Intent.Action != Op || Intent.EquipmentSlot != From ||
                    Intent.DefinitionId != (Equipment ? 0 : Id) || Intent.Layout != Layout.Version ||
                    Intent.Inventory != Bag.Revision) return Fail(TEXT("营地提交的装备、来源格或版本错误"));
                return Wait(Journey, Intent.Id, Step + 1, Expect);
            };
            const auto Make = [&](const FGHOffer& Recipe)
            {
                AfterCraft = Layout.Materials();
                if (!AfterCraft) return Fail(TEXT("制作前背包布局无效"));
                for (const auto& Cost : Recipe.Inputs)
                {
                    if (Cost.Item >= Inventory::MaterialCount()) return Fail(TEXT("配方材料索引越界"));
                    (*AfterCraft)[Cost.Item] -= Cost.Quantity.Get(World);
                }
                return Click(Action::CraftRecipe, Recipe.Id);
            };
            const auto Equip = [&](const FGHOffer& Recipe, FGHBagSlot& Crafted)
            {
                const auto ItemId = Recipe.EquipmentProduct()->Entry;
                const int32 From = Layout.Slots.IndexOfByPredicate([ItemId](const auto& Cell)
                    { return Cell.Item() == ItemId && Cell.Count == 1 && Cell.InstanceId; });
                if (!Layout.IsBagSlot(From) || Layout.Materials() != AfterCraft || (Crafted.Count && Layout.Slots[From] != Crafted))
                    return Fail(TEXT("制作扣料、来源格或装备实例异常"));
                Crafted = Layout.Slots[From];
                return Click(Action::Wear, Recipe.Id, From);
            };
            const auto Unchanged = [&]
            {
                return Layout.Slots == BeforeShrink.Slots && Layout.NextInstance == BeforeShrink.NextInstance &&
                    Layout.Version == BeforeShrink.Version && Layout.Materials() == AfterCraft;
            };
            switch (Step)
            {
            case 1:
                return Wait(Journey, Journey.SendDefinition(Action::StartRecipe, Work->Id), 2);
            case 2:
                if (Bag.Quantity(Inventory::Wood) != InitialWood - Work->Inputs[0].Quantity.Get(World) ||
                    Bag.Quantity(Inventory::Plank) || State.Order.Id <= 0) return Fail(TEXT("开工扣料或提前产出异常"));
                if (Layout.FreeSlot() != INDEX_NONE) return Split(PackComponent);
                if (State.Order.Stage != EGHOrder::Ready) return false;
                return Send(Journey, Action::Collect, 3, EExpect::Full);
            case 3:
                if (Bag.Quantity(Inventory::Plank) || State.Order.Stage != EGHOrder::Ready) return Fail(TEXT("满包丢失工单"));
                return Sort(PackComponent, 4);
            case 4:
                return Send(Journey, Action::Collect, 5);
            case 5:
                if (State.Order.Stage != EGHOrder::Collected || Bag.Quantity(Inventory::Plank) != Work->Quantity.Get(World))
                    return Fail(TEXT("领取木板数量与工单不符"));
                return Send(Journey, Action::Collect, 6, EExpect::Refusal);
            case 6:
            {
                int32 Metal = 0;
                for (const auto* Recipe : {Small, Large})
                    for (const auto& Cost : Recipe->Inputs)
                        if (Cost.Item == Inventory::Metal) Metal += Cost.Quantity.Get(World);
                if (Bag.Quantity(Inventory::Metal) < Metal)
                {
                    if (!State.Camp->Metal) return false;
                    Resume = FPlatformTime::Seconds() + .25;
                    return Send(Journey, Action::Mine, 6, EExpect::ResourceRace);
                }
                ToggleCamp();
                ++Step;
                return false;
            }
            case 7: return Click(Action::Trade, Sale->Id);
            case 8: return Click(Action::Trade, Variant->Id);
            case 9:
                OriginalGear = Worn;
                if (OriginalGear.Count != 1 || !OriginalGear.InstanceId) return Fail(TEXT("初始装备实例缺失"));
                return Make(*Small);
            case 10:
                if (Worn != OriginalGear || Layout.BonusSlots()) return Fail(TEXT("制作不应自动穿戴"));
                return Equip(*Small, SmallGear);
            case 11:
                if (Worn != SmallGear || Layout.BonusSlots() != Low || !Layout.Slots.Contains(OriginalGear))
                    return Fail(TEXT("穿戴第一件背包后容量或原装备异常"));
                return Make(*Large);
            case 12:
                if (Worn != SmallGear || Layout.BonusSlots() != Low) return Fail(TEXT("制作第二件背包改变当前装备"));
                return Equip(*Large, LargeGear);
            case 13:
            {
                if (Worn != LargeGear || !Layout.Slots.Contains(SmallGear) || Layout.BonusSlots() != High)
                    return Fail(TEXT("大背包换装后实例或容量异常"));
                // 留一个可收纳装备的真实空格，让卸装失败发生在缩容搬迁时。
                int32 Free = 0;
                for (int32 I = 0; I < Layout.Capacity(); ++I)
                    if (!Layout.Slots[Pack::BagSlot(I)].Count) ++Free;
                if (Free > 1) return Split(PackComponent);
                if (Free != 1) return Fail(TEXT("卸装缩容前应留一个空格"));
                BeforeShrink = Layout;
                return Click(Action::Remove, Large->Id, WearIndex, EExpect::Full);
            }
            case 14:
                if (!Unchanged()) return Fail(TEXT("缩容卸装失败后格位、数量或实例变化"));
                ++Step;
                return Split(PackComponent);
            case 15:
                if (Layout.FreeSlot() != INDEX_NONE || Layout.Materials() != AfterCraft)
                    return Fail(TEXT("拆堆没有填满背包或改变了材料总量"));
                BeforeShrink = Layout;
                return Click(Action::Wear, Small->Id, Layout.Slots.IndexOfByKey(SmallGear), EExpect::Full);
            case 16:
                if (!Unchanged()) return Fail(TEXT("满包换装失败后格位、数量或实例变化"));
                return Sort(PackComponent, 17);
            case 17: return Equip(*Small, SmallGear);
            case 18:
                if (Worn != SmallGear || Layout.BonusSlots() != Low || !Layout.Slots.Contains(LargeGear))
                    return Fail(TEXT("整理后换回小背包失败"));
                return Click(Action::Remove, Small->Id, WearIndex);
            case 19:
                if (Layout.Capacity() != Pack::Cells || Worn.Count || !Layout.Slots.Contains(OriginalGear) ||
                    !Layout.Slots.Contains(SmallGear) || !Layout.Slots.Contains(LargeGear) || Layout.Materials() != AfterCraft)
                    return Fail(TEXT("卸装后格位或装备实例异常"));
                UE_LOG(LogTemp, Display, TEXT("Pack cycle first=%d small=%d large=%d version=%d rollback=2"),
                    bFirst, Low, High, Pack::ItemCatalogVersion());
                ToggleCamp();
                return Finish(State, Bag);
            }
            return Fail(TEXT("工单阶段无效"));
        }

        // 以新编号提交旧点位代次，背包和个人日志版本均保持最新。
        bool RetryStale(UGHJourney& Journey, const FGHInventorySnapshot& Bag, int32 Next)
        {
            auto Stale = Request;
            ++Stale.Id;
            Stale.Inventory = Bag.Revision;
            Stale.Layout = Bag.Layout.Version;
            Stale.Journal = Journey.State().Revision;
            return Resend(Journey, Stale, Next, EExpect::Stale);
        }

        bool Gather(UGHJourney& Journey, UGHInventoryComponent& PackComponent)
        {
            constexpr int32 Offer = 5291;
            const bool bEnabled = Scenario == ECase::GatherQuest;
            const auto& State = Journey.State();
            const auto& Quest = State.Quest;
            const auto& Camp = *State.Camp;
            const auto& Bag = PackComponent.GetSnapshot();
            const int32 Metal = Bag.Quantity(Inventory::Metal);
            const int32 Stored = Bag.Quantity(Inventory::Metal, false);
            const int32 Wood = Bag.Quantity(Inventory::Wood);
            if (Step == 1)
            {
                const auto* Game = Journey.GetWorld()->GetGameState<AGHGalaxyGameState>();
                if (!Game || !Game->Catalogs().Quests().Version || !Game->Catalogs().Offers().Shops.Version) return false;
                if ((Game->Catalogs().Quests().Find(Offer) != nullptr) != bEnabled || Quest.Id || State.Wallet.Balance || Metal || Stored)
                    return Fail(TEXT("采集委托目录或初始资产异常"));
                if (bEnabled) return Wait(Journey, Journey.SendDefinition(Action::Accept, Offer), 2);
                Step = 2;
            }
            if (bEnabled && (Quest.Id != Offer || Quest.Kind != EGHQuestKind::Gather || Quest.MonsterId ||
                Quest.Material != Inventory::Metal || Quest.Target != 5 || Quest.Reward != 75))
                return Fail(TEXT("接单未锁定金属目标和奖励"));
            if (!bEnabled && (Quest.Id || Quest.Progress || Quest.Stage != EGHQuest::Available || !Quest.Claimed.IsEmpty()))
                return Fail(TEXT("未启用委托却产生了任务状态"));

            // 乙先采木，甲等到木材刷新再采矿。以公共代次同步，避免依赖短暂的耗尽画面。
            if (!bFirst)
            {
                if (Metal || Stored || State.Wallet.Balance || PackComponent.HasChest() ||
                    (bEnabled && (Quest.Progress || Quest.Stage != EGHQuest::Active)))
                    return Fail(TEXT("非目标材料或他人的采集改变了乙的权益"));
                if (Step == 2) return Send(Journey, Action::Harvest, 3);
                if (Wood != InitialWood + 1) return Fail(TEXT("乙采木结算异常"));
                // 甲确认存箱或交单后才采木。乙等到该次采木，再经专服回执复核私人权益。
                if (Camp.Revision < (bEnabled ? 8 : 6)) return false;
                if (!bEnabled && !TActorIterator<AGHStorageChest>(Journey.GetWorld())) return false;
                if (Step == 3) return Send(Journey, Action::TurnIn, 4, EExpect::NotReady);
            }
            else switch (Step)
            {
            case 2:
                if (bEnabled && (Quest.Progress || Quest.Stage != EGHQuest::Active)) return Fail(TEXT("接单进度异常"));
                if (Camp.Revision < 3) return false;
                return Send(Journey, Action::Mine, 3);
            case 3:
                if (Metal != 3 || State.Wallet.Balance || (bEnabled && (Quest.Progress != 3 || Quest.Stage != EGHQuest::Active)))
                    return Fail(TEXT("首次采矿未按实得数量计入进度"));
                if (!bEnabled) return Wait(Journey, Journey.SendDefinition(Action::Trade, 1001), 11);
                return Resend(Journey, Request, 4, EExpect::Replay);
            case 4:
                if (Camp.Revision < 5) return false;
                return RetryStale(Journey, Bag, 5);
            case 5:
                // 手工发出的过期请求占用了下一个编号，同号改成交单也必须拒绝。
                return Send(Journey, Action::TurnIn, 6, EExpect::Conflict);
            case 6:
                if (Metal != 3 || Quest.Progress != 3 || Quest.Stage != EGHQuest::Active || State.Wallet.Balance ||
                    State.Revision != Request.Journal || Bag.Revision != Request.Inventory || Bag.Layout.Version != Request.Layout)
                    return Fail(TEXT("重放或拒绝改变了采集进度和资产"));
                return Send(Journey, Action::Mine, 7);
            case 7:
                if (Metal != 6 || Quest.Progress != 5 || Quest.Stage != EGHQuest::Ready || State.Wallet.Balance)
                    return Fail(TEXT("再次采集未保留超额材料或未封顶进度"));
                return Send(Journey, Action::TurnIn, 8);
            case 8: return Send(Journey, Action::TurnIn, 9, EExpect::Refusal);
            case 9:
                // 采矿消耗、刷新两轮后是第七代。领款完成再采木，乙看到第八代才核对隔离。
                if (Camp.Revision < 7) return false;
                return Send(Journey, Action::Harvest, 10);
            case 10:
                if (Metal != 6 || Quest.Stage != EGHQuest::Claimed || Quest.Progress != 5 || Quest.Claimed.Num() != 1 ||
                    !Quest.Claimed.Contains(Offer) || State.Wallet.Balance != 75 || Wood != InitialWood + 1)
                    return Fail(TEXT("采集奖励未按个人委托发放一次"));
                break;
            case 11:
                if (Metal != 1 || State.Wallet.Balance != 20 || Wood != InitialWood || Wood < PackComponent.ChestCost())
                    return Fail(TEXT("关闭委托后出售金属或初始木材异常"));
                PackComponent.ServerBuildChest(Bag.Revision, PackComponent.ChestCost());
                Step = 12;
                return false;
            case 12:
            {
                FGHChestPreview Preview;
                if (Wood != InitialWood - PackComponent.ChestCost() || !PackComponent.HasChest() ||
                    !PackComponent.ChestOption(&Preview).Available() || Preview.Deposit[Inventory::Metal] != 1) return false;
                PackComponent.RequestTransfer(Inventory::Metal, true);
                Step = 13;
                return false;
            }
            case 13:
                if (PackComponent.IsPending()) return false;
                if (Metal || Stored != 1 || Wood != InitialWood - PackComponent.ChestCost() || State.Wallet.Balance != 20)
                    return Fail(TEXT("关闭委托后私人箱存入或造箱扣费异常"));
                // 等待首轮采矿刷新，保证第六代只可能来自入箱确认后的采木。
                if (Camp.Revision < 5) return false;
                return Send(Journey, Action::Harvest, 14);
            case 14:
                if (Camp.Revision < 6) return false;
                if (Metal || Stored != 1 || Wood != InitialWood - PackComponent.ChestCost() + 1 || State.Wallet.Balance != 20)
                    return Fail(TEXT("存箱后的采木改变了已确认的交易或私人库存"));
                break;
            default: return Fail(TEXT("采集委托阶段无效"));
            }
            UE_LOG(LogTemp, Display, TEXT("Network%s OK first=%d quest=%d progress=%d metal=%d stored=%d balance=%lld camp=%d"),
                Name, bFirst, Quest.Id, Quest.Progress, Metal, Stored, State.Wallet.Balance, Camp.Revision);
            return true;
        }

        bool Race(UGHJourney& Journey, const FGHInventorySnapshot& Bag)
        {
            const auto& State = Journey.State();
            const auto& Camp = *State.Camp;
            switch (Step)
            {
            case 1:
                // 部分客户端可能已看到木材耗尽。两人都要尝试，分别核对自己的回执。
                return Send(Journey, Action::Harvest, 2, EExpect::ResourceRace);
            case 2:
                bWon = Journey.Last().Result == Result::Success;
                if (Bag.Quantity(Inventory::Wood) != InitialWood + int32(bWon))
                    return Fail(TEXT("公共资源的归属与库存不符"));
                if (Camp.Revision < 2) return false;
                if (Camp.Wood != 0 || Camp.Revision != 2) return Fail(TEXT("两端没有看到同一次耗尽"));
                Step = 3;
                return false;
            case 3:
                if (!Camp.Wood) return false;
                if (Camp.Wood != 1 || Camp.Revision != 3) return Fail(TEXT("刷新数量或代次不符"));
                return RetryStale(Journey, Bag, 4);
            case 4:
                if (Camp.Wood != 1 || Camp.Revision != 3 || Bag.Quantity(Inventory::Wood) != InitialWood + int32(bWon))
                    return Fail(TEXT("旧代次请求消耗了新资源"));
                return Finish(State, Bag);
            }
            return Fail(TEXT("采集阶段无效"));
        }

        bool Replay(UGHJourney& Journey, const FGHInventorySnapshot& Bag)
        {
            const auto& State = Journey.State();
            switch (Step)
            {
            case 1:
                return Wait(Journey, Journey.SendDefinition(Action::StartRecipe, 2001), 2);
            case 2:
                return Resend(Journey, Request, 3, EExpect::Replay);
            case 3:
            {
                auto Conflict = Request;
                Conflict.Action = Action::Trade;
                Conflict.DefinitionId = 1002;
                return Resend(Journey, Conflict, 4, EExpect::Conflict);
            }
            case 4:
                if (Bag.Quantity(Inventory::Wood) != InitialWood - 2 || State.Wallet.Balance ||
                    State.Order.Id != 1 || Bag.Revision != Request.Inventory + 1 ||
                    Bag.Layout.Version != Request.Layout + 1) return Fail(TEXT("重放或改参导致多次扣料"));
                if (State.Order.Stage != EGHOrder::Ready) return false;
                return Send(Journey, Action::Collect, 5);
            case 5:
                Collected = Request;
                return Resend(Journey, Request, 6, EExpect::Replay);
            case 6:
                return Send(Journey, Action::Collect, 7, EExpect::Refusal);
            case 7:
            {
                auto OldPrice = Request;
                ++OldPrice.Id;
                OldPrice.Action = Action::Trade;
                OldPrice.DefinitionId = 1002;
                OldPrice.CatalogVersion = Journey.GetWorld()->GetGameState<AGHGalaxyGameState>()->Catalogs().Offers().Shops.Version;
                OldPrice.PriceVersion = GH::Offers::QuoteVersion(Action::Trade, Journey.GetWorld()) - 1;
                return Resend(Journey, OldPrice, 8, EExpect::Stale);
            }
            case 8:
            {
                if (Bag.Quantity(Inventory::Plank) != 1 || State.Order.Stage != EGHOrder::Collected ||
                    Bag.Quantity(Inventory::Wood) != InitialWood - 2 || State.Wallet.Balance ||
                    Bag.Revision != Request.Inventory || Bag.Layout.Version != Request.Layout ||
                    State.Revision != Request.Journal) return Fail(TEXT("旧报价或工单重复结算"));
                // 已连接的 Open 不改变版本，连续请求使原领取回执离开缓存。
                FGHJourneyRequest Open;
                Open.Action = Action::Open;
                Open.Journal = State.Revision;
                Open.Inventory = Bag.Revision;
                Open.Layout = Bag.Layout.Version;
                for (int32 I = 1; I < 32; ++I)
                {
                    Open.Id = Request.Id + I;
                    Journey.ServerAct(Open);
                }
                Open.Id = Request.Id + 32;
                return Resend(Journey, Open, 9, EExpect::Success);
            }
            case 9:
                if (State.Revision != Request.Journal || Bag.Revision != Request.Inventory ||
                    Bag.Layout.Version != Request.Layout || State.Order.Stage != EGHOrder::Collected ||
                    State.Order.Id != 1 || Bag.Quantity(Inventory::Plank) != 1 ||
                    Bag.Quantity(Inventory::Wood) != InitialWood - 2 || State.Wallet.Balance)
                    return Fail(TEXT("重复打开改变了日志、工单或库存"));
                return Resend(Journey, Collected, 10, EExpect::Stale);
            case 10:
                if (State.Order.Stage != EGHOrder::Collected || Bag.Quantity(Inventory::Plank) != 1 ||
                    Bag.Revision != Collected.Inventory + 1 || State.Revision != Collected.Journal + 1)
                    return Fail(TEXT("窗口外请求重新入账"));
                return Finish(State, Bag);
            }
            return Fail(TEXT("重放阶段无效"));
        }

        bool Actions(UGHJourney& Journey, const FGHInventorySnapshot& Bag, AGHPlanetCharacter& Local, double Now)
        {
            using M = EGHMotion;
            auto& Moves = Local.Actions();
            const auto& State = Journey.State();
            const auto* Beast = State.Camp->Beast.Get();
            const auto ActionView = Moves.View();
            const auto Motion = ActionView.Frame.Motion;
            const float Phase = ActionView.Phase;
            // 伤害在有效窗结算，逐击记录实扣，不把掉血时间当作下一次输入的起点。
            if (bFirst && Step>=8 && IsValid(Beast))
            {
                constexpr int32 HandHp[]{120,100,75,40,0}, SwordHp[]{120,100,75,50,15,0};
                const auto Hp = bSwordCombo ? MakeArrayView(SwordHp) : MakeArrayView(HandHp);
                if (Beast->Health()!=Hp[SeenDamage])
                {
                    if (SeenDamage+1>=Hp.Num() || Beast->Health()!=Hp[SeenDamage+1]) return Fail(TEXT("连击扣血顺序不符"));
                    ++SeenDamage;
                }
            }
            const auto Mouse = [&](bool bDown)
            {
                if (!WeaponStage) return ArcheryInput::Mouse(EKeys::LeftMouseButton,bDown) &&
                    (!bDown || Journey.LastRequest().Action==Action::Charge);
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                if (!View || View->GetType() != TEXT("SGHPlanetView")) return false;
                const auto& Geo = View->GetCachedGeometry();
                const auto P = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
                TSet<FKey> Keys;
                if (bDown) Keys.Add(EKeys::LeftMouseButton);
                const FPointerEvent Event(0, P, P, Keys, EKeys::LeftMouseButton, 0, FModifierKeysState());
                const auto Reply = bDown ? View->OnMouseButtonDown(Geo,Event) : View->OnMouseButtonUp(Geo,Event);
                return Reply.IsEventHandled();
            };
            if (!Partner.IsValid()) return Fail(TEXT("动作期间队友离线"));
            if (WeaponStage)
            {
                const auto Key = [](FKey Code)
                {
                    FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Code,FModifierKeysState(),0,false,0,0));
                    FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Code,FModifierKeysState(),0,false,0,0));
                };
                const auto Part = [&](FName Tag){return Observed->FindComponentByTag<UStaticMeshComponent>(Tag);};
                const auto Visible = [&](FName Tag,FName Socket)
                {
                    const auto* Model = Part(Tag);
                    return Model && Model->IsVisible() && Model->GetStaticMesh() && Model->GetMaterial(0) &&
                        Model->GetAttachSocketName() == Socket && !Model->IsCollisionEnabled();
                };
                using Held = EGHHeldItem;
                if (Now-Started > 60.) return Fail(*FString::Printf(TEXT("武器联调超时 步骤=%d"),WeaponStage));
                switch (WeaponStage)
                {
                case 1:
                    if (!Bag.Layout.Has(Item::Sword) || !Bag.Layout.Has(Item::Bow)) return Fail(TEXT("初始武器缺失"));
                    if (bFirst) Key(EKeys::U);
                    ++WeaponStage;
                    return false;
                case 2:
                    if (Observed->HeldItem() != Held::Bow) return false;
                    if (!Visible(TEXT("LongBow"),TEXT("hand_l")) || !Visible(TEXT("NockedArrow"),NAME_None))
                        return false;
                    if (!bFirst) Key(EKeys::U);
                    else if (Partner->HeldItem() != Held::Bow) return false;
                    Resume = Now + 1.;
                    ++WeaponStage;
                    return false;
                case 3:
                    GH::PoseTests::CaptureFrame(TEXT("Bow"));
                    ++WeaponStage;
                    return false;
                case 4:
                    if (bFirst)
                    {
                        const auto Surface = SlateTests::PlanetView();
                        if (!Surface) return Fail(TEXT("未找到地表视图"));
                        if (Surface->IsMouseLook())
                        {
                            if (!Mouse(true) || !Observed->Ranged().DrawingBow()) return Fail(TEXT("长弓左键未进入拉弓"));
                            Key(EKeys::Escape);
                            if (Surface->IsMouseLook() || Observed->Ranged().DrawingBow()) return Fail(TEXT("退出环视未取消拉弓"));
                            return false; // 下一帧再点击刚显示的恢复环视按钮。
                        }
                        if (!SlateTests::ClickButton("ResumeLook") || !Surface->IsMouseLook()) return Fail(TEXT("恢复环视失败"));
                        if (!Mouse(true) || !Observed->Ranged().DrawingBow()) return Fail(TEXT("恢复环视后不能重新开弓"));
                    }
                    ++WeaponStage;
                    return false;
                case 5:
                    if (!Observed->Ranged().DrawingBow() || Observed->Ranged().BowCharge() < .55f ||
                        !Visible(TEXT("NockedArrow"),NAME_None)) return false;
                    GH::PoseTests::CaptureFrame(TEXT("Draw"),true);
                    UE_LOG(LogTemp,Display,TEXT("WeaponArt draw first=%d charge=%.2f"),bFirst,Observed->Ranged().BowCharge());
                    ++WeaponStage;
                    Resume = Now+.15;
                    return false;
                case 6:
                    if (bFirst)
                    {
                        auto& Ranged = Observed->Ranged();
                        if (!Ranged.DrawingBow()) return Fail(TEXT("拉弓预测被拒绝"));
                        // 等旁观端实际看到持弓和搭箭，再松手，避免低帧率机器跳过整段蓄力。
                        if (Partner->HeldItem()!=Held::Empty) return false;
                        if (!Mouse(false) || Ranged.DrawingBow()) return Fail(TEXT("松开左键未结束拉弓"));
                    }
                    else Key(EKeys::X);
                    ++WeaponStage;
                    return false;
                case 7:
                {
                    for (auto* Flight : TActorRange<AGHArrow>(Local.GetWorld()))
                    {
                        if (Flight->GetInstigator() != Observed.Get()) continue;
                        const auto* Model = Flight->FindComponentByClass<UStaticMeshComponent>();
                        if (Model && Model->IsVisible() && Model->GetStaticMesh() && !Model->IsCollisionEnabled() &&
                            Flight->Distance() > 0) bSawArrow = true;
                    }
                    const auto* Pack = Journey.GetOwner()->FindComponentByClass<UGHInventoryComponent>();
                    if (!bSawArrow || !Pack || Observed->Ranged().BowShots() != 1 ||
                        Pack->ArrowCount() != (bFirst ? 29 : 30)) return false;
                    UE_LOG(LogTemp,Display,TEXT("WeaponArt arrow flight first=%d arrows=%d"),bFirst,Pack->ArrowCount());
                    if (!bFirst) Key(EKeys::K);
                    ++WeaponStage;
                    return false;
                }
                case 8:
                    if (bFirst && Partner->HeldItem() != Held::Sword) return false;
                    if (bFirst) Key(EKeys::K);
                    ++WeaponStage;
                    return false;
                case 9:
                    if (Observed->HeldItem() != Held::Sword) return false;
                    if (!Visible(TEXT("KnightSword"),TEXT("hand_r")) || Part(TEXT("LongBow"))->IsVisible() ||
                        Part(TEXT("NockedArrow"))->IsVisible()) return Fail(TEXT("换剑后外观错误"));
                    Resume = Now + .5;
                    ++WeaponStage;
                    return false;
                case 10:
                    GH::PoseTests::CaptureFrame(TEXT("Sword"));
                    WeaponStage = 0;
                    Resume = Now + .5;
                    return false;
                }
            }
            switch (Step)
            {
            case 1:
                if (Wait(Journey, Journey.SendDefinition(Action::Dash, Skills::DefaultDash), 2, EExpect::NotReady)) return true;
                return !Moves.IsPredicting() || Moves.Current() != M::Dash ? Fail(TEXT("未本地预测疾步")) : false;
            case 2:
                if (Moves.IsPredicting() || Motion != M::Idle || Local.Stamina() != 100 || Local.KnowsDash(Skills::DefaultDash) ||
                    FVector::Dist(LocalStart,Local.GetActorLocation()) > 30.)
                    return Fail(TEXT("未学疾步被拒后预测或属性未还原"));
                if (!bFirst) return Send(Journey, Action::Hunt, 3);
                Step = 3;
                return false;
            case 3:
                if (!IsValid(Beast)) return false;
                if (!bFirst)
                {
                    const auto Peer = Partner->Actions().View();
                    bSawCharge |= Peer.Frame.Motion == M::Charge;
                    bSawRoll |= Partner->GetTraversal() == EGHTraversal::Roll;
                    if (const uint8 StepSeen = Peer.ActiveCombo()) SeenCombo |= 1 << (StepSeen - 1);
                    if (Beast->Health()) return false;
                    if (!bSawCharge || !bSawRoll || SeenCombo != (bSwordCombo ? 15 : 7) || State.Loot.Pending)
                        return Fail(*FString::Printf(TEXT("远端蓄力=%d 翻滚=%d 连击=%d 掉落=%d"),
                            bSawCharge, bSawRoll, SeenCombo, State.Loot.Pending));
                    return Finish(State,Bag);
                }
                Resume = Now + .45;
                if (!Mouse(true)) return Fail(TEXT("未进入空手左键蓄力"));
                Request = Journey.LastRequest();
                Pending = Request.Id;
                Expected = EExpect::Success;
                Step = 4;
                return false;
            case 4:
                if (Motion != M::Charge || Moves.IsPredicting() ||
                    Local.GetCharacterMovement()->GetMaxSpeed() > 250.f) return Fail(TEXT("蓄力未确认或未限速"));
                return Send(Journey, Action::Harvest, 5, EExpect::Blocked);
            case 5:
                if (Bag.Quantity(Inventory::Wood) != InitialWood) return Fail(TEXT("蓄力期间采集成功"));
                if (!ArcheryInput::Tap(EKeys::LeftControl)) return Fail(TEXT("未接受翻滚按键"));
                Step = 6;
                return false;
            case 6:
                bSawRoll |= Local.GetTraversal() == EGHTraversal::Roll;
                if (!bSawRoll || Motion != M::Idle) return false;
                Mouse(false);
                return Send(Journey, Action::ReleaseCharge, 7, EExpect::NotReady);
            case 7:
                if (Local.GetTraversal() != EGHTraversal::None) return false;
                if (!IsValid(Beast) || Beast->Health() != 120) return Fail(TEXT("翻滚取消后仍有伤害"));
                if (!Approach.Ready(Local,*Beast)) return false;
                Expected = EExpect::Success;
                if (!Mouse(true) || !Mouse(false)) return Fail(TEXT("首击未触发"));
                Step = 8;
                return false;
            case 8:
            case 10:
            case 12:
            {
                const int32 Combo = 1 + (Step-8)/2;
                if (ActionView.ActiveCombo() != Combo || Phase < .32f || !IsValid(Beast)) return false;
                if (!Mouse(true) || !Mouse(false)) return Fail(TEXT("连击轻点未触发"));
                ++Step;
                return false;
            }
            case 9:
            case 11:
            case 13:
                if (Journey.LastRequest().Action != Action::ReleaseCharge) return false;
                if (!ActionView.bHasBuffer && ActionView.ActiveCombo() == (Step-7)/2)
                    return Fail(TEXT("未提前缓存连击"));
                Request = Journey.LastRequest();
                Pending = Request.Id;
                Step = Step == 11 && !bSwordCombo ? 14 : Step+1;
                return false;
            case 14:
                if (!IsValid(Beast) || Beast->Health() != (bSwordCombo ? 15 : 40)) return false;
                Hits = ActionView.ActiveCombo();
                if (Hits != GH::Melee::LightSteps(bSwordCombo)) return Fail(TEXT("末段连击缺失"));
                Resume = Now + .65;
                Step = 15;
                return false;
            case 15:
                if (!Mouse(true)) return Fail(TEXT("长按未触发"));
                Step = 16;
                return false;
            case 16:
                if (Motion != M::Charge || Phase < 1.f) return false;
                if (Moves.ChargePercent() != 100 || !Mouse(false)) return Fail(TEXT("满蓄未释放"));
                Step = 17;
                return false;
            case 17:
                if (Journey.LastRequest().Action != Action::ReleaseCharge) return false;
                Request = Journey.LastRequest();
                Pending = Request.Id;
                Step = 18;
                return false;
            case 18:
                if (!IsValid(Beast) || Beast->Health() || State.Loot.Pending != 1) return false;
                ++Hits;
                return Resend(Journey, Request, 19, EExpect::Replay);
            case 19:
                // 剑击按压不绑定目标，重复松手会因没有有效按压而拒绝。空手先校验已倒下的训练兽。
                return Send(Journey, Action::ReleaseCharge, 20, bSwordCombo ? EExpect::NotReady : EExpect::Refusal);
            case 20:
                if (SeenDamage != Hits || State.Loot.Pending != 1 || Moves.IsPredicting())
                    return Fail(TEXT("重击重复结算或预测残留"));
                return Finish(State,Bag);
            }
            return Fail(TEXT("动作阶段无效"));
        }

        // 只有专服启用额外配置。双端从实际按钮接单，共用普通用例的近战、满包和重领流程。
        bool Variant(UGHJourney& Journey, const FGHInventorySnapshot& Bag)
        {
            const auto* Game = Journey.GetWorld()->GetGameState<AGHGalaxyGameState>();
            if (!Game || !Game->Catalogs().Quests().Version || !Game->Catalogs().Monsters().Version) return false;
            const auto& Catalog = Game->Catalogs().Quests();
            const auto& State = Journey.State();
            switch (Step)
            {
            case 1:
            {
                const auto* Offer = Catalog.Find(5091);
                const auto* Monster = Game->Catalogs().Monsters().Find(6091);
                if (!Offer || Offer->Label != TEXT("巡猎") || Offer->MonsterId != 6091 ||
                    Offer->Target != 1 || Offer->Reward != 137 || !Monster || Monster->Label != TEXT("巡猎兽") ||
                    Monster->Health != 80 || Monster->Power != 5 || Monster->RespawnMs != 8000 ||
                    Monster->TableId != 7091 || Game->Catalogs().Loot().Version || !Game->Catalogs().Loot().Tables.IsEmpty())
                    return Fail(TEXT("委托、目标同步不符或客户端收到私有掉落表"));
                ToggleCamp();
                Step = 22;
                return false;
            }
            case 22:
            {
                auto View = FSlateApplication::Get().GetGameViewport();
                const int32 Before = Journey.LastRequest().Id;
                if (!View || !Camp::ClickQuest(View.ToSharedRef(), 5091)) return false;
                Request = Journey.LastRequest();
                if (Request.Id != Before + 1 || Request.Action != Action::Accept ||
                    Request.DefinitionId != 5091 || Request.CatalogVersion != Catalog.Version ||
                    Request.PriceVersion != int64(GH::Offers::RulesVersion) + Catalog.Version)
                    return Fail(TEXT("面板未提交选中的委托或报价版本"));
                Pending = Request.Id;
                Expected = EExpect::Success;
                Step = 23;
                ToggleCamp();
                return false;
            }
            case 23:
                return Resend(Journey, Request, 24, EExpect::Replay);
            case 24:
                Request.DefinitionId = Quests::DefaultQuest;
                return Resend(Journey, Request, 25, EExpect::Conflict);
            case 25:
                if (State.Quest.Id != 5091 || State.Quest.MonsterId != 6091 || State.Quest.Label != TEXT("巡猎") ||
                    State.Quest.Reward != 137 || State.Quest.Target != 1 || State.Quest.Progress ||
                    State.Revision != Request.Journal + 1) return Fail(TEXT("接单重放或同号换单修改了原快照"));
                return Wait(Journey, Journey.SendDefinition(Action::Accept, Quests::DefaultQuest), 2, EExpect::Busy);
            case 26:
                return Resend(Journey, Request, 27, EExpect::Replay);
            case 27:
                return Send(Journey, Action::TurnIn, 28, EExpect::Refusal);
            case 28:
                return Wait(Journey, Journey.SendDefinition(Action::Accept, 5091), 29, EExpect::Refusal);
            case 29:
                ++Request.Id;
                Request.DefinitionId = MAX_int32;
                return Resend(Journey, Request, 30, EExpect::Conflict);
            case 30:
                ++Request.Id;
                Request.DefinitionId = Quests::DefaultQuest;
                --Request.CatalogVersion;
                return Resend(Journey, Request, 31, EExpect::Stale);
            case 31:
                ++Request.Id;
                Request.CatalogVersion = Catalog.Version;
                --Request.PriceVersion;
                return Resend(Journey, Request, 32, EExpect::Stale);
            case 32:
                if (State.Revision != Request.Journal || State.Quest.Stage != EGHQuest::Claimed ||
                    State.Quest.Id != 5091 || State.Quest.Claimed.Num() != 1 || !State.Quest.Claimed.Contains(5091) ||
                    State.Wallet.Balance != 137 || State.Loot.Pending || Bag.Quantity(Inventory::Brick) != 2 ||
                    Bag.Quantity(Inventory::Metal)) return Fail(TEXT("重复交单、重复接单或非法编号造成额外结算"));
                UE_LOG(LogTemp, Display, TEXT("NetworkQuestVariant OK first=%d hits=%d quest=5091 monster=6091 table=7091 brick=%d balance=%lld version=%d"),
                    bFirst, Hits, Bag.Quantity(Inventory::Brick), State.Wallet.Balance, Catalog.Version);
                return true;
            }
            return Fail(TEXT("委托变体阶段无效"));
        }

        bool Encounter(UGHJourney& Journey, UGHInventoryComponent& PackComponent, AGHPlanetCharacter& Local, double Now)
        {
            const bool bVariant = Scenario == ECase::QuestVariant;
            const bool bCoop = Scenario == ECase::QuestTradeSkill || bVariant;
            const auto& State = Journey.State();
            const auto& Bag = PackComponent.GetSnapshot();
            const auto* Beast = State.Camp->Beast.Get();
            const auto Material = bVariant ? Inventory::Brick : Inventory::Metal;
            if (bVariant && (Step == 1 || Step >= 22)) return Variant(Journey, Bag);
            switch (Step)
            {
            case 1:
                return Wait(Journey, Journey.SendDefinition(Action::Accept, Quests::DefaultQuest), 2);
            case 2:
                if (State.Quest.Stage != EGHQuest::Active || State.Loot.Pending || State.Wallet.Balance)
                    return Fail(TEXT("接单时状态异常"));
                if (bFirst) return Send(Journey, Action::Hunt, 3);
                Step = 3;
                return false;
            case 3:
                if (!IsValid(Beast)) return false;
                {
                    const auto* Game = Local.GetWorld()->GetGameState<AGHGalaxyGameState>();
                    const int32 MonsterId = bVariant ? 6091 : Monsters::DefaultMonster;
                    const auto* Spec = Game ? Game->Catalogs().Monsters().Find(MonsterId) : nullptr;
                    if (!Spec || Beast->MonsterId() != MonsterId || Beast->HealthLimit() != Spec->Health)
                        return Fail(TEXT("召唤目标与委托定义不符"));
                }
                if (Beast->Health())
                {
                    if (!bCoop && !bFirst) return false;
                    // 合作用例按剩余生命轮流出手，保证两人都有有效贡献。另一用例只有甲攻击。
                    const int32 Strikes = (Beast->HealthLimit() - Beast->Health()) / 20;
                    if ((bCoop && (Strikes % 2 == 0) != bFirst) || Beast->Health() == LastHealth) return false;
                    if (!Approach.Ready(Local,*Beast,125.,20.,bCoop ? (bFirst ? -15. : 15.) : 0.))
                        return false;
                    LastHealth = Beast->Health();
                    ++Hits;
                    Resume = Now + .65;
                    Journey.Send(Action::Charge, 0, State.Camp->Beast.Get());
                    return Send(Journey, Action::ReleaseCharge, 3);
                }
                Resume = Now + .7;
                Step = 4;
                return false;
            case 4:
                if (!bCoop && !bFirst)
                {
                    if (State.Loot.Pending || State.Quest.Stage != EGHQuest::Active || Bag.Quantity(Inventory::Metal))
                        return Fail(TEXT("旁观者被当作击败者"));
                    return Finish(State, Bag);
                }
                if (State.Loot.Pending != 1 || State.Quest.Stage != EGHQuest::Ready || State.Quest.Progress != 1 ||
                    State.Loot.Material != Material || State.Loot.TableId != (bVariant ? 7091 : 7001) || !State.Loot.Version ||
                    (bVariant ? State.Loot.Amount != 2 : (State.Loot.Amount < 1 || State.Loot.Amount > 3)) ||
                    Hits != (bVariant ? 2 : bCoop ? 3 : 6))
                    return Fail(TEXT("击败进度或个人掉落错误"));
                LootAmount = State.Loot.Amount;
                LootVersion = State.Loot.Version;
                if (Scenario == ECase::QuestTradeSkill)
                {
                    // 疾步位移从战斗收招后起算，不能把接近目标的路程当成疾步通过。
                    if (!Partner.IsValid()) return Fail(TEXT("战斗后同伴离线"));
                    LocalStart = Local.GetActorLocation();
                    RemoteStart = Partner->GetActorLocation();
                    return Wait(Journey, Journey.SendDefinition(Action::Trade, 1003), 10, EExpect::Refusal);
                }
                // 已倒地的同一目标不能重复产生击败与掉落。
                return Send(Journey, Action::Charge, 5, EExpect::Refusal);
            case 5:
                if (Bag.Layout.FreeSlot() != INDEX_NONE) return Split(PackComponent);
                return Send(Journey, Action::Loot, 6, EExpect::Full);
            case 6:
                if (State.Loot.Pending != 1 || State.Loot.Amount != LootAmount || State.Loot.Material != Material ||
                    State.Loot.Version != LootVersion || State.Loot.TableId != (bVariant ? 7091 : 7001) || Bag.Quantity(Material))
                    return Fail(TEXT("满包时丢失或重抽掉落"));
                return Sort(PackComponent, 7);
            case 7:
                return Send(Journey, Action::Loot, 8);
            case 8:
                return Send(Journey, Action::Loot, 9, EExpect::Refusal);
            case 9:
                if (State.Loot.Pending || Bag.Quantity(Material) != LootAmount)
                    return Fail(TEXT("重复领取或入账错误"));
                if (bVariant) return Send(Journey, Action::TurnIn, 26);
                return Finish(State, Bag);
            case 10:
                if (Journey.Last().Result != Result::Funds || Bag.Quantity(Inventory::Brick))
                    return Fail(TEXT("余额不足仍能买砖"));
                return Send(Journey, Action::TurnIn, 11);
            case 11:
                return Send(Journey, Action::TurnIn, 12, EExpect::Refusal);
            case 12:
                if (State.Wallet.Balance != 100 || State.Quest.Stage != EGHQuest::Claimed)
                    return Fail(TEXT("奖励没有按个人委托结算一次"));
                if (Bag.Layout.FreeSlot() != INDEX_NONE) return Split(PackComponent);
                return Wait(Journey, Journey.SendDefinition(Action::Trade, 1003), 13, EExpect::Full);
            case 13:
                if (State.Wallet.Balance != 100 || Bag.Quantity(Inventory::Brick)) return Fail(TEXT("满包仍成交"));
                return Sort(PackComponent, 14);
            case 14:
                return Wait(Journey, Journey.SendDefinition(Action::Trade, 1003), 15);
            case 15:
                if (State.Wallet.Balance != 90 || Bag.Quantity(Inventory::Brick) != 1) return Fail(TEXT("商店买入异常"));
                return Wait(Journey, Journey.SendDefinition(Action::Trade, 1002), 16);
            case 16:
                if (State.Wallet.Balance != 94 || Bag.Quantity(Inventory::Wood) != InitialWood - 2)
                    return Fail(TEXT("商店卖出异常"));
                return Wait(Journey, Journey.SendDefinition(Action::Learn, Skills::DefaultDash), 17);
            case 17:
                return Wait(Journey, Journey.SendDefinition(Action::Learn, Skills::DefaultDash), 18, EExpect::Refusal);
            case 18:
                if (!State.Skills.Knows(GH::Skills::DefaultDash) || State.Wallet.Balance != 84) return Fail(TEXT("疾步未授予或重复收费"));
                if (!Local.KnowsDash(Skills::DefaultDash)) return false;
                return Wait(Journey, Journey.SendDefinition(Action::Dash, Skills::DefaultDash), 19);
            case 19:
                return Wait(Journey, Journey.SendDefinition(Action::Dash, Skills::DefaultDash), 20, EExpect::Refusal);
            case 20:
                if (Journey.Last().Result != Result::Cooldown) return Fail(TEXT("疾步冷却未生效"));
                if (Local.Stamina() == 100) return false;
                if (Local.Stamina() != 75 || State.Wallet.Balance != 84)
                    return Fail(TEXT("疾步重复扣体力或收费"));
                Step = 21;
                return false;
            case 21:
            {
                if (!Partner.IsValid()) return Fail(TEXT("疾步期间队友失去连接"));
                // 此阶段没有行走输入。等待疾步位移同时到达自主代理与远端模拟代理。
                const double SelfCm = FVector::Dist(LocalStart, Local.GetActorLocation());
                const double PeerCm = FVector::Dist(RemoteStart, Partner->GetActorLocation());
                if (SelfCm < 100. || PeerCm < 100.) return false;
                if (Partner->Stamina() != 100) return Fail(TEXT("他人体力应仅向所属端复制"));
                UE_LOG(LogTemp, Display, TEXT("NetworkQuestTradeSkill dash local=%.1f remote=%.1f"), SelfCm, PeerCm);
                return Finish(State, Bag);
            }
            }
            return Fail(TEXT("委托阶段无效"));
        }
    };

    static bool Begin(FAutomationTestBase& Test, const TCHAR* Name, ECase Scenario)
    {
        const auto Run = MakeShared<FRun>(Test, Name, Scenario);
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHWeaponArtTest, "GalaxyHaven.Network.WeaponArt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
bool FGHWeaponArtTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("WeaponArt"), GH::JourneyTests::ECase::Actions);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPoseMixTest, "GalaxyHaven.Network.PoseMix",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
bool FGHPoseMixTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("PoseMix"), GH::JourneyTests::ECase::Actions);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHActionsTest, "GalaxyHaven.Network.Actions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCraftAndWearTest, "GalaxyHaven.Network.CraftAndWear",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMillTest, "GalaxyHaven.Network.Mill",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFacilityVariantTest, "GalaxyHaven.Network.FacilityVariant",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHarvestRaceTest, "GalaxyHaven.Network.HarvestRace",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGatherQuestTest, "GalaxyHaven.Network.GatherQuest",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHGatherOffTest, "GalaxyHaven.Network.GatherOff",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFightAndLootTest, "GalaxyHaven.Network.FightAndLoot",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestTradeSkillTest, "GalaxyHaven.Network.QuestTradeSkill",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHQuestVariantTest, "GalaxyHaven.Network.QuestVariant",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHTransactionReplayTest, "GalaxyHaven.Network.TransactionReplay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHActionsTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("Actions"), GH::JourneyTests::ECase::Actions);
}

bool FGHMillTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("Mill"), GH::JourneyTests::ECase::Mill);
}

bool FGHFacilityVariantTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("FacilityVariant"), GH::JourneyTests::ECase::FacilityVariant);
}

bool FGHCraftAndWearTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("CraftAndWear"), GH::JourneyTests::ECase::CraftAndWear);
}

bool FGHHarvestRaceTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("HarvestRace"), GH::JourneyTests::ECase::HarvestRace);
}

bool FGHGatherQuestTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("GatherQuest"), GH::JourneyTests::ECase::GatherQuest);
}

bool FGHGatherOffTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("GatherOff"), GH::JourneyTests::ECase::GatherOff);
}

bool FGHFightAndLootTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("FightAndLoot"), GH::JourneyTests::ECase::FightAndLoot);
}

bool FGHQuestTradeSkillTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("QuestTradeSkill"), GH::JourneyTests::ECase::QuestTradeSkill);
}

bool FGHQuestVariantTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("QuestVariant"), GH::JourneyTests::ECase::QuestVariant);
}

bool FGHTransactionReplayTest::RunTest(const FString&)
{
    return GH::JourneyTests::Begin(*this, TEXT("TransactionReplay"), GH::JourneyTests::ECase::TransactionReplay);
}
#endif
