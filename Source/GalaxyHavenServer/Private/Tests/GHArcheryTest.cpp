#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHArrow.h"
#include "Combat/GHTrainingRules.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Journey/GHJourneyService.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHWildBeast.h"
#include "Tests/GHPlanetTestStage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryTest, "GalaxyHaven.Server.Archery",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHArcheryTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("射箭专用服"),World)) return false;

    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        // 仅让临时角色消耗箭、销毁座位。测试平台远离正常玩家和星球碰撞。
        auto* PC = World->SpawnActor<APlayerController>();
        auto* Stage = World->SpawnActor<AActor>();
        auto* Pawn = World->SpawnActor<AGHExplorerCharacter>(Origin,FRotator::ZeroRotator);
        auto* Target = World->SpawnActor<AGHWildBeast>(Origin+FVector(800,0,40),FRotator::ZeroRotator);
        struct FRun
        {
            TArray<TWeakObjectPtr<AActor>> Temporary;
            TWeakObjectPtr<AGHArrow> Arrow;
            int32 Step = 0;
            bool bReleased = false;
            double Started = FPlatformTime::Seconds();
            double Ready = 0.;
            ~FRun()
            {
                for (auto Actor : Temporary)
                    if (Actor.IsValid()) Actor->Destroy();
            }
        };
        const auto Run = MakeShared<FRun>();
        Run->Temporary = {Pawn,PC,Target,Stage};
        if (!TestTrue(TEXT("创建试射平台"),PC && Stage && Pawn && Target)) return false;
        const auto Box = [Stage](FVector Center,FVector Extent)
        {
            auto* Shape = NewObject<UBoxComponent>(Stage);
            Shape->InitBoxExtent(Extent);
            Shape->SetWorldLocation(Center);
            Shape->SetCollisionObjectType(ECC_WorldStatic);
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Shape->SetCollisionResponseToAllChannels(ECR_Block);
            Shape->RegisterComponent();
            return Shape;
        };
        Box(Origin-FVector(0,0,102),FVector(1200,1200,10))->ComponentTags.Add(TEXT("HomeSurface"));
        auto* Wall = Box(Origin+FVector(400,0,0),FVector(5,160,160));
        Target->SetReplicates(false);
        Pawn->SetReplicates(false);
        auto* Bag = NewObject<UGHInventoryComponent>(PC);
        Bag->RegisterComponent();
        Bag->RestorePlayer({});
        auto* Session = NewObject<UGHPlayerSession>(PC);
        Session->RegisterComponent();
        Session->RestorePlayer({});
        PC->Possess(Pawn);
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        auto& Ranged = *Pawn->Ranged();
        auto& Seat = *Pawn->Mount();
        const auto Aim = FVector::ForwardVector;
        const auto Begin = [Pawn,Aim,&Ranged,&Seat](int32 Id)
        {
            Ranged.ServerBeginBow_Implementation(FGHActionEpoch(*Pawn), Id,Seat.SeatRevision(),Aim);
            return Ranged.BowRequest() == Id;
        };
        // 旧控制期有未发射的箭和已用过的枪械编号。新操作者从 1 起号，旧松弦、回执和换弹定时器均须失效。
        auto* Other = World->SpawnActor<AGHInventoryPlayerController>();
        if (!TestNotNull(TEXT("临时控制器"), Other)) return false;
        auto* OtherSession = Other->FindComponentByClass<UGHPlayerSession>();
        auto* OtherBag = Other->FindComponentByClass<UGHInventoryComponent>();
        FGHSessionSnapshot Role;
        ON_SCOPE_EXIT
        {
            if (OtherSession) OtherSession->ReleasePlayer(Role);
            Other->Destroy();
        };
        const auto* Rifle = GH::Pack::FindItem(TEXT("Rifle"));
        if (!TestTrue(TEXT("准备换控角色与步枪"), OtherSession && OtherBag && Rifle)) return false;
        FGHPlayerInventory Saved{Bag->GetSnapshot(), Bag->Ammunition(), {}};
        auto& OtherLayout = Saved.Snapshot.Layout;
        if (!OtherLayout.Has(Rifle->Entry))
        {
            const int32 Slot = OtherLayout.FreeSlot();
            if (!TestTrue(TEXT("步枪有可用格位"), Slot != INDEX_NONE)) return false;
            OtherLayout.Slots[Slot] = FGHBagSlot(Rifle->Entry, 1, OtherLayout.NextInstance++);
        }
        for (auto& Spent : Saved.Ammo.Spent) Spent = 1;
        OtherBag->RestorePlayer(MoveTemp(Saved));
        OtherSession->RestorePlayer({});
        auto& Hands = Pawn->Hands();
        const FGHActionEpoch Previous(*Pawn);
        const uint8 Gun = uint8(Rifle->Entry);
        Ranged.ServerFirearm_Implementation(Previous, Gun, 9, true, FVector::ZeroVector);
        if (!TestTrue(TEXT("持弓且已拒绝枪械请求"), Ranged.GunRequest == 9 &&
            Hands.SetHeldEntry(GH::Pack::EEntry::Bow))) return false;
        const auto InterruptShot = [&](int32 Id, TFunctionRef<void()> Interrupt)
        {
            if (!Begin(Id)) return false;
            Ranged.Bow.Start -= Ranged.BowDrawWait() + .01;
            const int32 Arrows = Bag->ArrowCount();
            TWeakObjectPtr<AActor> Pending;
            const auto Hook = World->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateLambda(
                [&](AActor* Actor)
                {
                    if (!Actor->IsA<AGHArrow>()) return;
                    Pending = Actor;
                    Interrupt();
                }));
            Ranged.ServerEndBow_Implementation(Previous, Id, true, Ranged.ShotOrigin() + Aim * 800.);
            World->RemoveOnActorPreSpawnInitialization(Hook);
            return !Pending.IsExplicitlyNull() && !Pending.IsValid() && !Ranged.PendingBowTarget &&
                !Ranged.BowShots() && !Ranged.BowCooldown() && Bag->ArrowCount() == Arrows;
        };
        if (!TestTrue(TEXT("箭体生成中取消或换手，不发射、不扣箭、不进冷却"),
            InterruptShot(1, [&]{ Ranged.CancelBow(); }) && !Ranged.DrawingBow() &&
            InterruptShot(2, [&]{ Hands.SetHeldEntry(GH::Pack::EEntry::Sword); }) &&
            Hands.HeldItem() == EGHHeldItem::Sword && !Ranged.DrawingBow())) return false;
        if (!TestTrue(TEXT("生成中重新拉弓，旧松弦不影响新拉弓"),
            Hands.SetHeldEntry(GH::Pack::EEntry::Bow) &&
            InterruptShot(3, [&]{ Ranged.CancelBow(); Begin(9); }) && Ranged.BowRequest() == 9)) return false;
        Ranged.ServerEndBow_Implementation(Previous, 9, true, Ranged.ShotOrigin() + Aim * 800.);
        if (!TestTrue(TEXT("换控时松弦尚在等待起拉"), Ranged.PendingBowTarget.IsSet())) return false;
        const FGHActorIntent FirstLoadout(*Pawn);
        const double RebindAt = World->GetTimeSeconds();
        Ranged.NextShot = RebindAt + .6;
        Ranged.NextFire = RebindAt + .3;
        PC->UnPossess();
        PC->Possess(Pawn);
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const auto& Recovery = Ranged.ControlRecovery;
        if (!TestTrue(TEXT("同人重绑撤销旧松弦，弓枪保留原冷却终点"), !Previous.Matches(*Pawn) &&
            !Ranged.PendingBowTarget && Recovery.Epoch.Matches(*Pawn) && Recovery.Epoch.Life == Previous.Life &&
            Recovery.BowUntil == RebindAt + .6 && Recovery.GunUntil == RebindAt + .3 &&
            Ranged.NextShot == Recovery.BowUntil && Ranged.NextFire == Recovery.GunUntil &&
            Hands.SetHeldEntry(GH::Pack::EEntry::Bow) && Ranged.DrawBlock(Aim) == EGHBowBlock::Cooldown)) return false;
        Other->Possess(Pawn);
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        const FGHActionEpoch Taken(*Pawn);
        Hands.ServerCarry_Implementation(Previous);
        Ranged.ServerBeginBow_Implementation(Previous, 10, Seat.SeatRevision(), Aim);
        if (!TestTrue(TEXT("接管清空旧姿态，首个弓箭编号可用"), Taken != Previous &&
            Recovery.Epoch == Taken && !Recovery.BowUntil && !Recovery.GunUntil && !Ranged.NextShot && !Ranged.NextFire &&
            !Hands.IsCarrying() && Hands.HeldItem() == EGHHeldItem::Empty && !Ranged.PendingBowTarget &&
            Hands.HasArmor() && Ranged.Bow.bHasArrow && Hands.SetHeldEntry(GH::Pack::EEntry::Bow) && Begin(1) &&
            Hands.SetHeldEntry(GH::Pack::EEntry::Sword))) return false;

        // 同一控制器与角色直接恢复快照，不重新 Possess，也不手工补绑装备。
        OtherSession->ReleasePlayer(Role);
        OtherBag->ReleasePlayer(Saved);
        for (auto& Slot : Saved.Snapshot.Layout.Slots)
            if (Slot.Item() == GH::Pack::EEntry::Sword || Slot.Item() == GH::Pack::EEntry::Armor) Slot = {};
        Saved.Ammo.Arrows = 0;
        OtherBag->RestorePlayer(MoveTemp(Saved));
        OtherSession->RestorePlayer(MoveTemp(Role));
        if (!TestTrue(TEXT("失去长剑后空手，穿戴和箭量匹配新快照"),
            !Taken.Matches(*Pawn) && Hands.HeldItem() == EGHHeldItem::Empty && !Hands.HasArmor() &&
            !Ranged.Bow.bHasArrow && Hands.SetHeldEntry(GH::Pack::EEntry::Bow))) return false;
        const FGHActionEpoch Carry(*Pawn);
        Pawn->Construction()->BuildCenter = Pawn->GetActorLocation();
        Hands.SyncCarry();
        Hands.ServerCarry_Implementation(Carry);
        if (!TestTrue(TEXT("建造搬运时不能拉弓"), Hands.IsCarrying() && Ranged.DrawBlock(Aim) == EGHBowBlock::Busy)) return false;
        OtherSession->ReleasePlayer(Role);
        OtherBag->ReleasePlayer(Saved);
        Saved.Ammo.Arrows = 1;
        OtherBag->RestorePlayer(MoveTemp(Saved));
        OtherSession->RestorePlayer(MoveTemp(Role));
        const FGHActionEpoch Current(*Pawn);
        Hands.ServerCarry_Implementation(Carry);
        if (!TestTrue(TEXT("换绑保留弓并自动更新箭量，迟到的搬运请求不阻塞拉弓"),
            Current.Control != Carry.Control && Current.Life == Carry.Life && Recovery.Epoch == Current &&
            Hands.HeldItem() == EGHHeldItem::Bow && !Hands.IsCarrying() && Ranged.Bow.bHasArrow && Begin(1))) return false;
        Ranged.ServerEndBow_Implementation(Previous, 1, false, FVector::ZeroVector);
        Ranged.ClientRejectBow_Implementation(Previous, 1, EGHBowBlock::Busy);
        Hands.ServerEquip_Implementation(Previous, uint8(GH::Pack::EEntry::Empty), 0, 1);
        if (!TestTrue(TEXT("旧操作不能打断同号新拉弓"), Ranged.DrawingBow() &&
            Hands.SetHeldEntry(Rifle->Entry))) return false;
        const auto Ammo = OtherBag->Ammunition();
        Ranged.ServerFirearm_Implementation(Previous, Gun, 10, true, FVector::ZeroVector);
        Ranged.ServerFirearm_Implementation(Current, Gun, 1, true, FVector::ZeroVector);
        const FGHActionEpoch OldLife(Current.Control, Current.Life - 1);
        Ranged.ServerGunSight_Implementation(OldLife, Gun, Aim);
        Ranged.FinishReload(OldLife, Gun);
        Ranged.ClientRejectFirearm_Implementation(OldLife, 1);
        Ranged.FinishReload(Previous, Gun);
        Ranged.ClientRejectFirearm_Implementation(Previous, 1);
        if (!TestTrue(TEXT("首个换弹不受旧请求、回执或回调影响"), Ranged.GunRequest == 1 &&
            Ranged.GunSight().IsNearlyZero() && Ranged.Reloading() && Ammo == OtherBag->Ammunition())) return false;
        PC->Possess(Pawn);
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        if (!TestTrue(TEXT("换回原角色不保留待换弹动作"), !Ranged.Reloading() && !Ranged.GunRequest)) return false;

        const int32 Stock = Bag->ArrowCount();
        if (!TestTrue(TEXT("领弓与箭"),Stock>=3 && Pawn->Hands().SetHeldEntry(GH::Pack::EEntry::Bow))) return false;
        // 肩侧准星偏离兽心 30 厘米。箭应穿过准星射线的入点，且不能越过出箭点前的墙。
        const FVector Muzzle = Ranged.ShotOrigin();
        const FVector Side(0., 30., 0.);
        const FVector Eye = Muzzle + Side - Aim * 215.;
        AActor* Seen = nullptr;
        const auto Blocked = Ranged.ResolveSightPoint(Eye, Aim, &Seen);
        TestTrue(TEXT("准星与出箭点在墙面会合"), !Seen && Blocked &&
            Blocked->Equals(Muzzle + Aim * 395. + Side, .05));
        Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        const auto Edge = Ranged.ResolveSightPoint(Eye, Aim, &Seen);
        const double Depth = 800. - FMath::Sqrt(52. * 52. - Side.SizeSquared());
        TestTrue(TEXT("瞄兽身边缘不吸附到兽心"), Seen == Target && Edge &&
            Edge->Equals(Muzzle + Aim * Depth + Side, .05));
        Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Seat.bHandsFree = false;
        TestFalse(TEXT("未配置双手离把不准带弓上车"),Seat.TryMount());
        Seat.bHandsFree = true;
        Seat.SeatWeapon = EGHHeldItem::Empty;
        TestFalse(TEXT("未指定骑射武器不准带弓上车"),Seat.TryMount());
        Seat.SeatWeapon = EGHHeldItem::Bow;
        const int32 Ground = Seat.SeatRevision();
        // 同一件装备分别走营地指令和背包拖拽。未连接营地也允许穿脱。
        const auto& BagState = Bag->GetSnapshot();
        constexpr int32 Head = GH::Pack::WearSlot(GH::Pack::EWearSlot::Helmet);
        const int32 Free = BagState.Layout.FreeSlot();
        if (!TestTrue(TEXT("头盔有可用收纳格"),Free != INDEX_NONE && BagState.Layout.Slots[Head].Count == 1)) return false;
        const auto Helmet = BagState.Layout.Slots[Head];
        const auto BeforeWear = BagState.Layout.Version;
        Bag->ServerMove(FirstLoadout, Head, Free, 1, BeforeWear);
        FGHActorIntent BeforeLife(*Pawn);
        --BeforeLife.Life;
        Bag->ServerMove(BeforeLife, Head, Free, 1, BeforeWear);
        if (!TestTrue(TEXT("换控前或复活前拖拽的头盔不得卸下"),
            BagState.Layout.Version == BeforeWear && BagState.Layout.Slots[Head] == Helmet)) return false;
        const auto Remove = [&]
        {
            FGHJourneyRequest Request;
            Request.Motion.Capture(*Pawn);
            Request.Action = EGHAction::Remove;
            Request.EquipmentSlot = Head;
            Request.Journal = Session->State().Revision;
            Request.Inventory = BagState.Revision;
            Request.Layout = BagState.Layout.Version;
            return FGHJourneyService::Decide(*Session, Request);
        };
        const int32 BeforeJournal = Session->State().Revision, BeforeInventory = BagState.Revision;
        if (!TestTrue(TEXT("营地卸装只推进库存和布局"), Remove() == EGHResult::Success &&
            BagState.Layout.Slots[Free] == Helmet && Session->State().Revision == BeforeJournal &&
            BagState.Revision == BeforeInventory + 1 && BagState.Layout.Version == BeforeWear + 1)) return false;
        Bag->ServerMove(FGHActorIntent(*Pawn), Free, Head, 1, BagState.Layout.Version);
        if (!TestTrue(TEXT("背包穿回头盔与营地共用版本规则"),
            BagState.Layout.Slots[Head] == Helmet && Session->State().Revision == BeforeJournal &&
            BagState.Revision == BeforeInventory + 2 && BagState.Layout.Version == BeforeWear + 2)) return false;
        const auto BeforeDraw = BagState;
        const auto WearReservations = Bag->Reservations;
        Bag->Reservations.BindLambda([&]
        {
            Begin(1);
            return Session->State().PendingGrants();
        });
        const auto Interrupted = Remove();
        Bag->Reservations = WearReservations;
        if (!TestTrue(TEXT("背包拖回头盔后，营地卸装在预留期间开始拉弓，保留头盔和新动作"),
            BeforeDraw.Layout.Slots[Head] == Helmet && Interrupted == EGHResult::Stale && Ranged.BowRequest() == 1 &&
            FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&BeforeDraw, &BagState, 0))) return false;
        const auto BothRefuseRemoval = [&]
        {
            const int32 Revision = BagState.Revision, Layout = BagState.Layout.Version, Journal = Session->State().Revision;
            Bag->ServerMove(FGHActorIntent(*Pawn), Head, Free, 1, Layout);
            return Remove() == EGHResult::Blocked && BagState.Layout.Slots[Head] == Helmet &&
                BagState.Revision == Revision && BagState.Layout.Version == Layout && Session->State().Revision == Journal;
        };
        TestTrue(TEXT("蓄弓时两种卸装均被拒，保留拉弓和手持切换权限"),
            BothRefuseRemoval() && Ranged.DrawingBow() && Pawn->Hands().CanEquip(EGHHeldItem::Sword));
        if (!TestTrue(TEXT("步射拉弓中落座"),Seat.TryMount())) return false;
        Ranged.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 1,true,Muzzle + Aim*800.);
        Ranged.ServerBeginBow_Implementation(FGHActionEpoch(*Pawn), 2,Ground,Aim);
        TestTrue(TEXT("落座取消步射，旧座位按下和迟到松弦无效"),
            !Ranged.DrawingBow() && Bag->ArrowCount()==Stock && !Ranged.BowShots());
        TestTrue(TEXT("落座后即使未拉弓也不能卸装"),BothRefuseRemoval());
        TestTrue(TEXT("座位只准持弓，拒绝后向与垂直射击"),Pawn->Hands().CanEquip(EGHHeldItem::Bow) &&
            !Pawn->Hands().CanEquip(EGHHeldItem::Sword) && !Seat.AllowsBow(-Aim) && !Seat.AllowsBow(FVector::UpVector));
        if (!TestTrue(TEXT("正向骑射"),Begin(3))) return false;
        Pawn->SetActorRotation(FRotator(0,180,0));
        Ranged.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 3,true,Ranged.ShotOrigin() + Aim*800.);
        TestTrue(TEXT("转弯后重新复核扇区"),!Ranged.DrawingBow() && Bag->ArrowCount()==Stock && !Ranged.BowShots());
        Pawn->SetActorRotation(FRotator::ZeroRotator);

        const int32 Hp = Target->Health();
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([=,this]
        {
            const double Now = FPlatformTime::Seconds();
            if (Now - Run->Started > 110.)
            {
                AddError(FString::Printf(TEXT("射箭专服超时 步骤=%d"),Run->Step));
                return true;
            }
            if (!TestTrue(TEXT("试射场有效"),IsValid(World) && IsValid(Target))) return true;
            if (Run->Step < 3)
            {
                if (!TestTrue(TEXT("临时角色有效"),IsValid(Pawn) && IsValid(Bag))) return true;
                auto& Gear = *Pawn->Ranged();
                auto& Vehicle = *Pawn->Mount();
                if (Run->Arrow.IsStale())
                {
                    AddError(TEXT("箭在观测到终点前销毁"));
                    return true;
                }
                if (Run->Arrow.IsValid())
                {
                    auto* Arrow = Run->Arrow.Get();
                    if (!Arrow->Stopped()) return false;
                    const float Expected = Run->Step==0 ? 395.f : Gear.BowRules.Range;
                    TestTrue(TEXT("墙前或射程终点停箭，目标无伤"),
                        FMath::IsNearlyEqual(Arrow->Distance(),Expected,1.f) && Target->Health()==Hp);
                    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Arrow->Destroy();
                    Run->Arrow.Reset();
                    ++Run->Step;
                }
                const int32 Id = Run->Step*2+4;
                if (!Run->bReleased)
                {
                    if (!Gear.ArrowReady()) return false;
                    if (!TestTrue(TEXT("骑射按下"),Begin(Id))) return true;
                    if (Run->Step < 2)
                    {
                        const float Beyond = Gear.BowRules.Range + Gear.BowRules.Radius + 20.f;
                        Target->SetActorLocation(Gear.ShotOrigin()+Aim*(Run->Step==0 ? 800.f : Beyond));
                        const FVector Point = Target->GetActorLocation();
                        Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), Id,true,Point);
                        Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), Id,true,Point);
                        Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), Id,false,FVector::ZeroVector);
                        Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), Id,true,Gear.ShotOrigin()-Aim*800.);
                        TestTrue(TEXT("等待起拉时同号取消和改向无效，不提前扣箭"),Gear.DrawingBow() &&
                            Gear.PendingBowTarget && Gear.PendingBowTarget->Equals(Point) &&
                            Gear.BowShots()==Run->Step && Bag->ArrowCount()==Stock-Run->Step);
                        Run->bReleased = true;
                        return false;
                    }
                }
                if (Run->bReleased)
                {
                    if (Gear.DrawingBow()) return false;
                    Run->bReleased = false;
                    TestTrue(TEXT("重复释放只消耗一支箭"),Gear.BowShots()==Run->Step+1 && Bag->ArrowCount()==Stock-(Run->Step+1));
                    Gear.ServerBeginBow_Implementation(FGHActionEpoch(*Pawn), Id+1,Vehicle.SeatRevision(),Aim);
                    TestFalse(TEXT("射击间隔内不能立即再次开弓"),Gear.DrawingBow());
                    int32 Count = 0;
                    for (auto* Arrow : TActorRange<AGHArrow>(World))
                        if (Arrow->GetInstigator()==Pawn)
                        {
                            ++Count;
                            Run->Arrow = Arrow;
                        }
                    if (!TestEqual(TEXT("重复释放只生成一支箭"),Count,1)) return true;
                    return false;
                }
                for (int32 I=Bag->ArrowCount(); I>0; --I) Bag->SpendArrow();
                Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), Id,true,Gear.ShotOrigin() + Aim*800.);
                TestTrue(TEXT("松手前耗尽弹药，释放和新按压均拒绝"),
                    !Gear.DrawingBow() && !Begin(9) && Gear.BowShots()==2 && Bag->ArrowCount()==0);
                if (!TestTrue(TEXT("下车补箭"),Vehicle.TryDismount())) return true;
                const int32 Revision = Bag->GetSnapshot().Revision;
                const FGHActionEpoch Downed(*Pawn);
                FGHCounterInput Hit;
                Hit.Power = Pawn->Health() + 100;
                Pawn->ReceiveCounterattack(*Target, Hit);
                Pawn->ReturnToLanding();
                Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
                if (!TestTrue(TEXT("同一控制期复活更新冷却快照并保留原弓"), Gear.ControlRecovery.Epoch.Matches(*Pawn) &&
                    Pawn->ControlId() == Downed.Control &&
                    Pawn->Actions().Life() == Downed.Life + 1 && Pawn->HeldItem() == EGHHeldItem::Bow)) return true;
                auto& Held = Pawn->Hands();
                Held.ServerEquip_Implementation(FGHActionEpoch(*Pawn), uint8(GH::Pack::EEntry::Empty), 0, 0);
                if (!TestTrue(TEXT("复活纠正的零号不能作为换装请求"), Held.HeldItem() == EGHHeldItem::Bow)) return true;
                Gear.ServerMakeArrows_Implementation(Downed, Revision);
                Gear.ClientRefill_Implementation(Downed, INVTEXT("过期制箭回执"));
                Held.ServerCarry_Implementation(Downed);
                Held.ServerEquip_Implementation(Downed, uint8(GH::Pack::EEntry::Empty), 0, 1);
                Held.ClientRestoreHands_Implementation(Downed, uint8(GH::Pack::EEntry::Empty), Held.EquipRequest);
                if (!TestTrue(TEXT("旧生命的制箭、换装、搬运和回执均失效"), !Bag->ArrowCount() &&
                    Bag->GetSnapshot().Revision == Revision && Gear.BowNotice().IsEmpty() &&
                    !Held.IsCarrying() && Held.HeldItem() == EGHHeldItem::Bow)) return true;
                // 试算后可能在预留回调中收弓。拒绝的制箭不能扣木材、增加箭或发布箭袋外观。
                const int32 Wood = Bag->GetSnapshot().Quantity(GH::Inventory::Wood);
                const auto Reservations = Bag->Reservations;
                Bag->Reservations.BindLambda([&]
                {
                    Held.SetHeldEntry(GH::Pack::EEntry::Empty);
                    return FGHInventoryReservation{};
                });
                Gear.ServerMakeArrows_Implementation(FGHActionEpoch(*Pawn), Revision);
                Bag->Reservations = Reservations;
                if (!TestTrue(TEXT("收弓后取消制箭，材料与箭袋状态不变"), Held.HeldItem() == EGHHeldItem::Empty &&
                    !Bag->ArrowCount() && !Gear.Bow.bHasArrow && Bag->GetSnapshot().Revision == Revision &&
                    Bag->GetSnapshot().Quantity(GH::Inventory::Wood) == Wood && Held.SetHeldEntry(GH::Pack::EEntry::Bow))) return true;
                Gear.ServerMakeArrows(FGHActionEpoch(*Pawn), Revision);
                const int32 Refilled = Bag->ArrowCount();
                Gear.ServerMakeArrows(FGHActionEpoch(*Pawn), Revision);
                TestTrue(TEXT("未满袋重发旧制箭请求不再扣料或加箭"),Refilled==10 && Bag->ArrowCount()==Refilled &&
                    Bag->GetSnapshot().Revision==Revision+1);
                if (!TestTrue(TEXT("复活后重用首号上车拉弓"),Bag->ArrowCount()>0 && Gear.Bow.bHasArrow && Vehicle.TryMount() && Begin(1))) return true;
                const int32 Epoch = Vehicle.SeatRevision(), Before = Bag->ArrowCount();
                Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 1,false,FVector::ZeroVector);
                Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 1,true,Gear.ShotOrigin()+Aim*800.);
                if (!TestTrue(TEXT("先取消后松弦不会发射，下一次拉弓可用"),
                    !Gear.DrawingBow() && !Gear.PendingBowTarget && Bag->ArrowCount()==Before && Begin(11))) return true;
                Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 11,true,Gear.ShotOrigin()+Aim*800.);
                TestTrue(TEXT("松弦后等待发射"),Gear.PendingBowTarget.IsSet());
                // 同一帧结束座位生命期并销毁临时角色，后续移动帧不再访问座位。
                Vehicle.EndPlay(EEndPlayReason::Destroyed);
                Gear.ServerEndBow_Implementation(FGHActionEpoch(*Pawn), 11,true,Gear.ShotOrigin() + Aim*800.);
                TestTrue(TEXT("座位销毁中断待发射击，迟到释放不扣箭"),!Vehicle.IsMounted() && !Gear.PendingBowTarget &&
                    Vehicle.SeatRevision()>Epoch && !Gear.DrawingBow() && Gear.BowShots()==2 && Bag->ArrowCount()==Before);
                Pawn->Destroy();
                PC->Destroy();
                ++Run->Step;
                return false;
            }

            // 两个客户端都已进入拉弓姿态，再预留一段复制时间让对端观测。
            TArray<AGHPlanetCharacter*> Riders;
            for (auto It = World->GetPlayerControllerIterator(); It; ++It)
            {
                auto* Controller = It->Get();
                auto* Rider = Controller ? Controller->GetPawn<AGHPlanetCharacter>() : nullptr;
                if (!IsValid(Rider)) continue;
                if (Run->Step == 4 ? Rider->HeldItem() == EGHHeldItem::Sword :
                    Rider->IsMounted() && Rider->IsDrawingBow()) Riders.Add(Rider);
            }
            if (Riders.Num()!=2)
            {
                Run->Ready = 0.;
                return false;
            }
            if (Run->Step == 4)
                for (auto* Rider : Riders)
                    Rider->Construction()->BuildCenter = Rider->GetActorLocation();
                    Rider->Hands().SyncCarry();
                    Rider->Hands().ServerCarry_Implementation(FGHActionEpoch(*Rider));
            if (!Run->Ready) Run->Ready = Now + .75;
            if (Now < Run->Ready) return false;
            if (Run->Step == 4)
            {
                // 两端用持剑确认已下车。同帧交换两名玩家的角色，专服不额外复制空手过渡帧。
                auto* First = Riders[0]->GetController();
                auto* Second = Riders[1]->GetController();
                First->UnPossess();
                Second->UnPossess();
                First->Possess(Riders[1]);
                Second->Possess(Riders[0]);
                Run->Ready = 0.;
                ++Run->Step;
                return false;
            }
            for (auto* Rider : Riders)
            {
                auto& Equipment = *Rider->Ranged();
                auto* Inventory = Rider->GetController()->FindComponentByClass<UGHInventoryComponent>();
                if (!TestNotNull(TEXT("玩家箭袋"),Inventory)) return true;
                const int32 Request = Equipment.BowRequest(), Epoch = Rider->SeatRevision();
                const int32 Before = Inventory->ArrowCount(), Shots = Equipment.BowShots();
                const FVector Point = Equipment.ShotOrigin() + Equipment.BowDirection()*800.;
                if (Run->Step==3) Rider->Mount()->ForceDismount();
                else
                {
                    // 走真实反击、死亡和复活计时流程，不直接写生命或座位状态。
                    // 野兽进入预警时才从物种配置获取本次攻击力。
                    Target->SetPhase(EGHWildPhase::Windup,Rider);
                    if (!TestTrue(TEXT("反击已锁定伤害"),Target->CounterInput().Power > 0)) return true;
                    const int32 Health = Rider->Health();
                    for (int32 I=0; I<Health && Rider->Health()>0; ++I)
                        Rider->ReceiveCounterattack(*Target, Target->CounterInput());
                    TestEqual(TEXT("骑乘中死亡"),Rider->Health(),0);
                }
                Equipment.ServerEndBow_Implementation(FGHActionEpoch(*Rider), Request,true,Point);
                TestTrue(TEXT("中断后迟到的释放不可发射"),!Rider->IsMounted() &&
                    Rider->SeatRevision()>Epoch && !Equipment.DrawingBow() &&
                    Shots==Equipment.BowShots() && Before==Inventory->ArrowCount());
            }
            Run->Ready = 0.;
            if (++Run->Step<6) return false;
            UE_LOG(LogTemp,Display,TEXT("ServerArchery OK riders=2 forced=2 down=2 wall=1 range=1"));
            return true;
        }));
        return true;
    }, GH::PlanetTests::EStage::NetworkArchery);
}
#endif
