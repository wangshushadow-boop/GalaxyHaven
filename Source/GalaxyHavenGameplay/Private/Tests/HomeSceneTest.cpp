#include "Planet/GHHomeScene.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Building/GHBlockMaterial.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBuildingDebris.h"
#include "Building/GHConstruction.h"
#include "Building/GHBuildValidation.h"
#include "Building/GHModuleGround.h"
#include "Building/GHRigidPlacement.h"
#include "Building/GHModuleDamage.h"
#include "Building/GHPartShape.h"
#include "Combat/GHArrow.h"
#include "Combat/GHArrowTicks.h"
#include "Components/CapsuleComponent.h"
#include "Debug/GHDebug.h"
#include "Galaxy/GalaxyMap.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/Engine.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHInventoryGameMode.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHCharacterRecord.h"
#include "Players/GHPlayerSession.h"
#include "Building/GHBuildingSync.h"
#include "Planet/GHHomeLayout.h"
#include "Planet/GHLandform.h"
#include "Planet/GHWildBeast.h"
#include "Planet/GHRegionPresence.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPlanetChecks.h"

namespace GH::Building
{
    static bool VerifyReservedDelivery(FAutomationTestBase& Test, UGHInventoryComponent& Bag, AGHGroundItem& Parcel)
    {
        using namespace GH::Inventory;
        // 使用独立快照，保持实际玩家的版本与地上物不变。
        auto* Chest = Bag.GetWorld()->SpawnActor<AGHStorageChest>(Parcel.GetActorLocation(), Parcel.GetActorRotation());
        if (!Test.TestNotNull(TEXT("临时私人箱"), Chest)) return false;
        Chest->SetActorEnableCollision(false);
        auto* Probe = NewObject<UGHInventoryComponent>(Bag.GetOwner());
        Probe->SetIsReplicated(false);
        Probe->RegisterComponent();
        ON_SCOPE_EXIT { Probe->DestroyComponent(); Chest->Destroy(); };
        FGHPlayerInventory Saved;
        Saved.Snapshot = Bag.GetSnapshot();
        Saved.Snapshot.Revision = LastRegularVersion - 1;
        Saved.Snapshot.Chest[Stone] = 2;
        Saved.Storage = Chest;
        Probe->RestorePlayer(MoveTemp(Saved));

        TArray<int32> Delivery;
        Delivery.Init(0, MaterialCount());
        Delivery[Stone] = 2;
        Probe->Reservations.BindLambda([&Delivery]
        {
            FGHInventoryReservation Pending;
            Pending.Orders.AddDefaulted_GetRef().Delivery = Delivery;
            return Pending;
        });
        FGHChestPreview View;
        if (!Test.TestTrue(TEXT("占用最后一次腾格机会时，取箱和拾取预览与提交一致"),
            Probe->ChestOption(&View).Available() && !View.Withdraw[Stone] &&
            View.Blocked[false][Stone] == EGHResult::DeliveryBlocked &&
            Probe->PickupOption().Status() == EGHResult::DeliveryBlocked &&
            Probe->PickUp(&Parcel, 2) == EGHResult::DeliveryBlocked && Parcel.Contents.Count == 2 &&
            Probe->GetSnapshot().Revision == LastRegularVersion - 1)) return false;
        const APawn* Pawn = CastChecked<APlayerController>(Bag.GetOwner())->GetPawn();
        const FVector Pos = Parcel.GetActorLocation();
        auto* Further = Bag.GetWorld()->SpawnActor<AGHGroundItem>(
            Pos + (Pos - Pawn->GetActorLocation()).GetSafeNormal(), Parcel.GetActorRotation());
        if (!Test.TestNotNull(TEXT("略远的可拾取包裹"), Further)) return false;
        ON_SCOPE_EXIT { Further->Destroy(); };
        Further->Contents = FGHBagSlot(GH::Pack::MaterialEntries()[Metal], 1, Bag.GetSnapshot().Layout.NextInstance);
        if (!Test.TestTrue(TEXT("不可收取的近处原石不会遮住更远的金属"),
            Probe->PickupOption().Selected<AGHGroundItem>() == Further)) return false;
        Probe->Reservations.Unbind();
        return Test.TestTrue(TEXT("解除交付预留后重新开放取箱和近处拾取"),
            Probe->ChestOption(&View).Available() && View.Withdraw[Stone] > 0 &&
            Probe->PickupOption().Selected<AGHGroundItem>() == &Parcel);
    }

    static bool VerifyPickupRace(FAutomationTestBase& Test, UGHInventoryComponent& Bag, AGHGroundItem& Parcel)
    {
        auto* World = Bag.GetWorld();
        auto* Peer = World->SpawnActor<AGHInventoryPlayerController>();
        if (!Test.TestNotNull(TEXT("第二名拾取者"), Peer)) return false;
        ON_SCOPE_EXIT { Peer->Destroy(); };
        auto* Other = Peer->FindComponentByClass<UGHInventoryComponent>();
        Other->RestorePlayer({});
        Peer->FindComponentByClass<UGHPlayerSession>()->RestorePlayer({});
        const auto* Pawn = CastChecked<APlayerController>(Bag.GetOwner())->GetPawn();
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Visitor = World->SpawnActor<AGHExplorerCharacter>(
            Parcel.GetActorLocation() + Pawn->GetActorUpVector() * 100., Pawn->GetActorRotation(), Spawn);
        if (!Test.TestNotNull(TEXT("包裹旁的另一名角色"), Visitor)) return false;
        ON_SCOPE_EXIT { Visitor->Destroy(); };
        Visitor->SetActorEnableCollision(false);
        Peer->Possess(Visitor);
        if (!Test.TestTrue(TEXT("两名玩家选中同一个包裹"),
            Bag.PickupOption().Selected<AGHGroundItem>() == &Parcel &&
            Other->PickupOption().Selected<AGHGroundItem>() == &Parcel)) return false;

        const auto Before = Other->GetSnapshot();
        const auto Reservations = Bag.Reservations;
        ON_SCOPE_EXIT { Bag.Reservations = Reservations; };
        EGHResult Rival = EGHResult::Invalid;
        Bag.Reservations.BindLambda([&]
        {
            Rival = Other->PickUp(&Parcel, 2);
            return FGHInventoryReservation{};
        });
        return Test.TestTrue(TEXT("争抢、重入和重放只允许一次部分拾取"),
            Bag.PickUp(&Parcel, 2) == EGHResult::Success && Rival == EGHResult::Stale &&
            IsValid(&Parcel) && Parcel.Contents.Count == 1 &&
            Other->PickUp(&Parcel, 2) == EGHResult::Stale &&
            FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Other->GetSnapshot(), 0));
    }

    static bool VerifyMaterialExchange(FAutomationTestBase& Test, UGHInventoryComponent& Bag)
    {
        using namespace GH::Inventory;
        const auto& Stock = Bag.GetSnapshot();
        const auto& Layout = Stock.Layout;
        const int32 Limit = Stock.Limit(Stone);
        const auto AddStone = [&](int32 Count)
        {
            FAmounts Delta{};
            Delta[Stone] = Count;
            FText Error;
            const auto Author = FGHActorAuthority::From(Bag.GetOwner());
            return Bag.ApplyMaterials(Delta, Stock.Revision, Error, EGrant::Materials, [&]{ return Author.Player() != nullptr; });
        };
        const int32 First = Layout.FreeSlot();
        if (!Test.TestTrue(TEXT("准备一堆满额原石"), First != INDEX_NONE && !Stock.Quantity(Stone) && AddStone(Limit))) return false;
        const int32 Middle = Layout.FreeSlot();
        const auto MoveIntent = FGHActorIntent::From(Bag.GetOwner());
        Bag.ServerMove(MoveIntent, First,Middle,2,Layout.Version);
        const int32 Last = Layout.FreeSlot();
        Bag.ServerMove(MoveIntent, First,Last,1,Layout.Version);
        if (!Test.TestTrue(TEXT("拆成三堆"), Middle > First && Last > Middle &&
            Layout.Slots[Middle].Count == 2 && Layout.Slots[Last].Count == 1)) return false;
        auto* World = Bag.GetWorld();
        const int32 Before = Layout.Version;
        const uint64 StackId = Layout.Slots[Middle].InstanceId;
        auto* Controller = CastChecked<APlayerController>(Bag.GetOwner());
        auto* Pawn = Controller->GetPawn<AGHPlanetCharacter>();
        const auto Rebind = [&] { Controller->UnPossess(); Controller->Possess(Pawn); };
        const auto InterruptDrop = [&](TFunctionRef<void()> Interrupt)
        {
            TWeakObjectPtr<AActor> Pending;
            const auto Hook = World->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateLambda(
                [&](AActor* Actor)
                {
                    if (!Actor->IsA<AGHGroundItem>()) return;
                    Pending = Actor;
                    Interrupt();
                }));
            Bag.ServerDrop(FGHActorIntent(*Pawn), Middle, 2, Before, false);
            World->RemoveOnActorPreSpawnInitialization(Hook);
            return !Pending.IsExplicitlyNull() && !Pending.IsValid() && Stock.Quantity(Stone) == Limit;
        };
        const FGHActorIntent Original(*Pawn);
        if (!Test.TestTrue(TEXT("丢包生成中重控同一角色，撤销实体"), InterruptDrop(Rebind) && !Original.Matches(*Pawn))) return false;
        const FGHActorAuthority Author(*Pawn);
        if (!Test.TestTrue(TEXT("丢包生成时同角色重新绑定会话，撤销实体且不扣包裹"),
            InterruptDrop([&]
            {
                auto* Session = Author.BoundSession();
                FGHSessionSnapshot Saved;
                Session->ReleasePlayer(Saved);
                Session->RestorePlayer(MoveTemp(Saved));
            }) && !Author.Actor.Resolve(Controller) && !Author.Player() && Author.Actor.Life == Pawn->Actions().Life() &&
            FGHActorAuthority(*Pawn).Player() == Pawn)) return false;
        Bag.ServerDrop(Original, Middle, 2, Before, true);
        Bag.ServerDrop(Author.Actor, Middle, 2, Before, true);
        if (!Test.TestTrue(TEXT("旧丢弃请求不能扣料"), Layout.Version == Before && Stock.Quantity(Stone) == Limit)) return false;
        if (!Test.TestTrue(TEXT("延迟生成时布局改变，撤销包裹且保留移堆结果"),
            InterruptDrop([&] { Bag.ServerMove(FGHActorIntent::From(Bag.GetOwner()), Middle, Last, 1, Before); }) && Layout.Version == Before + 1 &&
            Layout.Slots[Middle].Count == 1 && Layout.Slots[Last].Count == 2)) return false;
        Bag.ServerMove(FGHActorIntent::From(Bag.GetOwner()), Last, Middle, 1, Layout.Version);
        auto Expected = Layout.Slots;
        Expected[Middle] = {};
        const int32 Revision = Stock.Revision, Version = Layout.Version;
        Bag.ServerDrop(FGHActorIntent::From(Bag.GetOwner()), Middle,2,Version,false);
        const auto Option = Bag.PickupOption();
        auto* Parcel = Option.Selected<AGHGroundItem>();
        if (!Test.TestTrue(TEXT("只丢中间堆，两侧数量和实例不变"), Layout.Slots == Expected &&
            Stock.Quantity(Stone) == Limit-2 && Stock.Revision == Revision+1 && Layout.Version == Version+1 &&
            Parcel && Parcel->Contents.Count == 2 && Parcel->Contents.InstanceId == StackId)) return false;
        const auto Reservations = Bag.Reservations;
        Bag.Reservations.BindLambda([&] { Rebind(); return FGHInventoryReservation{}; });
        const auto Interrupted = Bag.PickUp(Parcel, 2);
        const bool bCredited = AddStone(1);
        Bag.Reservations = Reservations;
        if (!Test.TestTrue(TEXT("拾取和材料结算前换控，库存和包裹均不变"), !bCredited && Interrupted == EGHResult::Stale &&
            Stock.Revision == Revision + 1 && IsValid(Parcel) && Parcel->Contents.Count == 2)) return false;
        if (!VerifyReservedDelivery(Test, Bag, *Parcel)) return false;
        const FVector Origin = Parcel->GetActorLocation();
        Bag.Reservations.BindLambda([&]
        {
            Parcel->SetActorLocation(Origin + FVector(0.,0.,100000.));
            return FGHInventoryReservation{};
        });
        const auto Moved = Bag.PickUp(Parcel, 2);
        Bag.Reservations = Reservations;
        if (!Test.TestTrue(TEXT("预留回调移远包裹，原请求和重新查询均拒绝"),
            Moved == EGHResult::Stale && Bag.PickUp(Parcel, 2) == EGHResult::TooFar &&
            Parcel->Contents.Count == 2 && Stock.Revision == Revision+1)) return false;
        Parcel->SetActorLocation(Origin);
        {
            const auto Write = FGHCharacterRecord::Write;
            const auto Save = AGHInventoryPlayerController::Persist;
            ON_SCOPE_EXIT { FGHCharacterRecord::Write = Write; AGHInventoryPlayerController::Persist = Save; };
            FGHCharacterRecord::Write.BindLambda([](uint32, int32, FGHCharacterRecord){ return false; });
            bool bTried = false;
            AGHInventoryPlayerController::Persist.BindLambda([&](AGHInventoryPlayerController&,
                const FGHInventorySnapshot& Next, const FGHJournal&, bool)
            {
                bTried = Next.Quantity(Stone) == Limit && Stock.Quantity(Stone) == Limit-2 && Parcel->Contents.Count == 2;
                return false;
            });
            if (!Test.TestTrue(TEXT("落库失败不发布库存和地上物变更"),
                Bag.PickUp(Parcel, 2) == EGHResult::Blocked && bTried && Stock.Revision == Revision+1 &&
                Layout.Version == Version+1 && Stock.Quantity(Stone) == Limit-2 && Parcel->Contents.Count == 2)) return false;
        }
        if (!AddStone(1) || !VerifyPickupRace(Test, Bag, *Parcel)) return false;
        if (!Test.TestTrue(TEXT("只拾取一份，满包提示与执行一致且不扣余量"),
            Stock.Quantity(Stone) == Limit && Bag.PickupOption().Status() == EGHResult::NoRoom &&
            Bag.PickUp(Parcel, 1) == EGHResult::NoRoom && Parcel->Contents.Count == 1 &&
            Stock.Revision == Revision+3 && Layout.Version == Version+3)) return false;
        return Test.TestTrue(TEXT("腾出空间后旧请求不再收取余量，新请求拾完后原提示失效"), AddStone(-1) &&
            Bag.PickUp(Parcel, 2) == EGHResult::Stale && Parcel->Contents.Count == 1 &&
            Bag.PickUp(Parcel, 1) == EGHResult::Success && !IsValid(Parcel) && Option.Status() == EGHResult::Stale &&
            Bag.PickUp(Parcel, 1) == EGHResult::Stale && Stock.Quantity(Stone) == Limit && AddStone(-Limit));
    }

    // 从平台外侧瞄准悬臂的唯一地脚。拆除和单发击毁都会先暂存同一组脱落件。
    static bool InterruptCollapse(FAutomationTestBase& Test, UGHBuildingState& Buildings, int32 Index,
        UGHInventoryComponent& Bag, APlayerController& Peer, TFunctionRef<bool()> EquipGun)
    {
        auto* World = Buildings.GetWorld();
        auto* Tuning = World->GetSubsystem<UGHDebugTuning>();
        auto* Owner = CastChecked<APlayerController>(Bag.GetOwner());
        auto* Pawn = Owner->GetPawn<AGHPlanetCharacter>();
        if (!Test.TestTrue(TEXT("试射者和参数已就绪"), Pawn && Tuning)) return false;
        const auto Target = Buildings.Pieces()[Index];
        const int32 Revision = Buildings.Revision();
        const auto Before = Bag.GetSnapshot();
        const FVector Aim = Target.Pose().GetUnitAxis(EAxis::Y);
        const FVector Eye = Target.Pose().GetLocation() - Aim * 180.;
        Pawn->SetActorLocation(Eye - Pawn->GetActorUpVector() * 50., false, nullptr, ETeleportType::TeleportPhysics);
        const double Damage = Tuning->Baseline(EGHParam::ShotDamage);
        ON_SCOPE_EXIT { Tuning->SetBaseline(EGHParam::ShotDamage, Damage); };
        Tuning->SetBaseline(EGHParam::ShotDamage, Block::MaxHP(Target.Spec.Material, World) + Block::DamageReduction(Target.Spec.Material));
        enum class EInterrupt { Repossess, Rebind, Replace };
        for (auto Mode : {EInterrupt::Repossess, EInterrupt::Rebind, EInterrupt::Replace})
        {
            const bool bShoot = Mode != EInterrupt::Repossess;
            const FGHActorAuthority Original(*Pawn);
            FGHBuildRequest Request;
            FPiece Preview;
            auto& Build = *Pawn->Construction();
            if (bShoot && !Test.TestTrue(TEXT("试射枪已就绪"), EquipGun())) return false;
            const auto Status = bShoot ? Build.PreviewBlock(Eye, Aim, Block::ETool::Shoot, Preview, Request) :
                Build.PreviewDismantle(Eye, Aim, Preview, Request);
            if (!Test.TestTrue(TEXT("命中承重地脚"), Status == EPlacement::Ready && Request.TargetId == Target.Id)) return false;
            auto* Next = Mode == EInterrupt::Replace ? &Peer : Owner;
            TWeakObjectPtr<AActor> Pending;
            const auto Hook = World->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateLambda(
                [&](AActor* Actor)
                {
                    if (!Actor->IsA<AGHBuildingDebris>() || !Pending.IsExplicitlyNull()) return;
                    Pending = Actor;
                    if (Mode == EInterrupt::Rebind)
                    {
                        auto* Session = Owner->FindComponentByClass<UGHPlayerSession>();
                        FGHSessionSnapshot Saved;
                        Session->ReleasePlayer(Saved);
                        Session->RestorePlayer(MoveTemp(Saved));
                        return;
                    }
                    Owner->UnPossess();
                    Next->Possess(Pawn);
                }));
            int32 Piece = 0;
            const auto Result = UGHConstructionComponent::BuildAuthority.Execute(Original, Request, Piece);
            World->RemoveOnActorPreSpawnInitialization(Hook);
            const bool bRolledBack = Result && *Result == EPlacement::Stale && !Piece && !Pending.IsExplicitlyNull() &&
                !Pending.IsValid() && !Original.Player() && Next->GetPawn() == Pawn &&
                !Original.Actor.Matches(*Pawn) && Original.Actor.Life == Pawn->Actions().Life() &&
                Buildings.Revision() == Revision && Buildings.Pieces()[Index].Body == Target.Body && Target.Body.IsValid() &&
                FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Before, &Bag.GetSnapshot(), 0);
            const bool bReady = !bShoot || EquipGun();
            if (Next != Owner) Owner->Possess(Pawn);
            if (!Test.TestTrue(Mode == EInterrupt::Rebind ? TEXT("击毁时仅重绑会话也撤销残件和冷却") :
                bShoot ? TEXT("击毁中换人撤销残件，新操作者不继承冷却") :
                TEXT("拆除中同人重控不返料、不发布残件"), bRolledBack && bReady)) return false;
        }
        return true;
    }

    // 两名玩家各自以同一份旧目标报价，按服务器实际处理顺序串行提交。
    static bool VerifyStockDismantle(FAutomationTestBase& Test, AGHGalaxyGameState& State,
        UGHInventoryComponent& First, int32 Index, TFunctionRef<bool()> EquipGun)
    {
        using namespace GH::Inventory;
        const FPiece Target = State.Planet().Structures().Pieces()[Index];
        FConstructionCost Quote;
        if (!Test.TestTrue(TEXT("完整石方块拆除只返一份原石"),Target.Fixed() && Target.Body.IsValid() &&
            Quote.Refund(Target) && Quote.Returns[Stone] == GH::Stock::UnitsPerItem)) return false;
        auto* Peer = State.GetWorld()->SpawnActor<AGHInventoryPlayerController>();
        if (!Test.TestNotNull(TEXT("第二名玩家拥有独立库存"),Peer)) return false;
        ON_SCOPE_EXIT { Peer->Destroy(); };
        auto* Second = Peer->FindComponentByClass<UGHInventoryComponent>();
        if (!Test.TestNotNull(TEXT("第二名玩家背包"),Second)) return false;
        Second->RestorePlayer({});
        Peer->FindComponentByClass<UGHPlayerSession>()->RestorePlayer({});
        const auto A = First.GetSnapshot(), B = Second->GetSnapshot();
        auto& Buildings = State.Planet().Structures();
        const int32 Revision = Buildings.Revision();
        const auto Old = FGHActorIntent::From(First.GetOwner());
        if (!InterruptCollapse(Test, Buildings, Index, First, *Peer, EquipGun)) return false;
        const auto Builder = FGHActorIntent::From(First.GetOwner());
        auto* Other = State.GetWorld()->SpawnActor<AGHExplorerCharacter>(
            Target.Pose().GetLocation() + Target.Pose().GetUnitAxis(EAxis::Z) * 500., FRotator::ZeroRotator);
        if (!Test.TestNotNull(TEXT("第二名施工者"), Other)) return false;
        ON_SCOPE_EXIT { Other->Destroy(); };
        Peer->Possess(Other);
        const FGHActorIntent Guest(*Other);
        if (!Test.TestTrue(TEXT("换控后双方各自有有效授权"), Builder.Resolve(First.GetOwner()) &&
            Guest.Resolve(Peer) && !Old.Resolve(First.GetOwner()))) return false;
        const auto PayFirst = [&]{ return Builder.Resolve(First.GetOwner()) != nullptr; };
        const auto PaySecond = [&]{ return Guest.Resolve(Peer) != nullptr; };
        const auto Remove = [&](TFunctionRef<bool()> Charge)
        {
            return Buildings.Dismantle(Target, Charge) == EPlacement::Ready;
        };
        auto Full = B;
        Full.bFreeTerrain = false;
        FAmounts Fill{};
        Fill[Stone] = Full.MaterialLimit - Full.Quantity(Stone);
        if (!Test.TestTrue(TEXT("填满原石"),!Fill[Stone] || Full.PlanMaterials(Fill) == EChange::Success)) return false;
        const auto Before = Full;
        FGHStockPayment Payment, Pending;
        bool bTried = false;
        if (!Test.TestTrue(TEXT("返料装不下时原件、碰撞和仓库全不变"),
            !Remove([&]{
                bTried = true;
                return Payment.Prepare(Full,Quote) == EChange::Success && Payment.Apply(Full);
            }) &&
            bTried && FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Full,&Before,0) &&
            State.Planet().Structures().Revision() == Revision && State.Planet().Structures().Pieces()[Index].Fixed() &&
            State.Planet().Structures().Pieces()[Index].Body == Target.Body && Target.Body.IsValid())) return false;
        if (!Test.TestTrue(TEXT("两名玩家预留返料，尚未写回库存"),
            First.PrepareConstruction(Quote,&Payment) == EChange::Success &&
            Second->PrepareConstruction(Quote,&Pending) == EChange::Success &&
            !Second->CommitConstruction(MoveTemp(Payment), PaySecond) &&
            !First.CommitConstruction(MoveTemp(Payment), [&]{ return Old.Resolve(First.GetOwner()) != nullptr; }) &&
            First.GetSnapshot().Revision == A.Revision && Second->GetSnapshot().Revision == B.Revision)) return false;
        if (!Test.TestTrue(TEXT("首个请求拆下原件并只结算一次"),
            Remove([&]{ return First.CommitConstruction(MoveTemp(Payment), PayFirst); }) &&
            State.Planet().Structures().Revision() == Revision+1 && State.Planet().Structures().Pieces()[Index].bRemoved &&
            First.GetSnapshot().Revision == A.Revision+1 && First.GetSnapshot().Stock == A.Stock &&
            First.GetSnapshot().Quantity(Stone) == A.Quantity(Stone)+1)) return false;
        int32 Attempts = 0;
        if (!Test.TestTrue(TEXT("另一名玩家的在途请求和首名重放都不能再次返料"),
            !Remove([&]{ ++Attempts; return Second->CommitConstruction(MoveTemp(Pending), PaySecond); }) &&
            !Remove([&]{ ++Attempts; return false; }) &&
            !Attempts && State.Planet().Structures().Revision() == Revision+1 && First.GetSnapshot().Revision == A.Revision+1 &&
            FGHInventorySnapshot::StaticStruct()->CompareScriptStruct(&Second->GetSnapshot(),&B,0))) return false;
        Second->ServerMove(Guest, GH::Pack::FirstBuildSlot,GH::Pack::FirstBuildSlot+1,1,B.Layout.Version);
        const auto Original = B.Layout.Materials();
        if (!Test.TestTrue(TEXT("仅改格位也使旧返料候选失效"),
            Second->GetSnapshot().Layout.Version == B.Layout.Version+1 &&
            !Second->CommitConstruction(MoveTemp(Pending), PaySecond) &&
            Second->GetSnapshot().Revision == B.Revision && Original &&
            Second->GetSnapshot().Layout.Materials() == Original)) return false;
        UE_LOG(LogTemp,Display,TEXT("ServerStockDismantle OK full=0 players=2 success=1 stones=1 replay=0"));
        return true;
    }

    // 两处试验平台只提供真实地表和障碍碰撞，退出本次家园时随场景销毁。
    // 所有落件、扣费都用角色和专服的原入口，测试不直接写结构表。
    static bool VerifyStockBatch(FAutomationTestBase& Test,AGHGalaxyGameState& State,AGHPlanetCharacter& Pawn,
        UGHInventoryComponent& Bag, TFunctionRef<bool()> EquipGun)
    {
        GH::Inventory::FAmounts Materials{};
        Materials[GH::Inventory::Stone] = 70;
        FText Error;
        if (!Test.TestTrue(TEXT("备齐批量试验原料"),
            Bag.ApplyMaterials(Materials,Bag.GetSnapshot().Revision,Error))) return false;
        auto Supply = Bag.GetSnapshot();
        const int32 Slot = GH::Stock::Index(2,EGHShape::Cube);
        const auto BeforeCraft = Bag.GetSnapshot();
        if (!Test.TestTrue(TEXT("批量加工七十块方材"),Supply.PlanStockCraft(2,EGHShape::Cube,70) == GH::Inventory::EChange::Success)) return false;
        auto Duplicate = Supply;
        int32 Commits = 0;
        if (!Test.TestTrue(TEXT("同一笔加工重复确认只能提交一次"),
            Bag.CommitSnapshot(MoveTemp(Supply),BeforeCraft.Revision,BeforeCraft.Layout.Version, [&] { ++Commits; }) == EGHResult::Success &&
            Bag.CommitSnapshot(MoveTemp(Duplicate),BeforeCraft.Revision,BeforeCraft.Layout.Version, [&] { ++Commits; }) == EGHResult::Stale &&
            Commits == 1 && Bag.GetSnapshot().Revision == BeforeCraft.Revision+1 &&
            Bag.GetSnapshot().Quantity(GH::Inventory::Stone) == BeforeCraft.Quantity(GH::Inventory::Stone)-70 &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==70)) return false;
        const auto Up = Pawn.GetActorUpVector();
        const auto OriginalLocation = Pawn.GetActorLocation();
        // 此处仍在上一次挖填并恢复过残件的星球。整套试验平台和角色一起移到上方净空，
        // 避免天然坡面或附近残件在平台之前截住建造射线。所有操作在同一帧内完成。
        if (!Test.TestTrue(TEXT("角色移入批量试验区"),Pawn.SetActorLocation(OriginalLocation+Up*1000.,
            false,nullptr,ETeleportType::TeleportPhysics))) return false;
        ON_SCOPE_EXIT { Pawn.SetActorLocation(OriginalLocation,false,nullptr,ETeleportType::TeleportPhysics); };
        const auto Frame = FRotationMatrix::MakeFromZX(Up,
            FMath::Abs(Up.Z)<.99 ? FVector::UpVector : FVector::ForwardVector).ToQuat();
        FVector Origin;
        FTransform DragPlane = FTransform::Identity;
        const auto Box = [&](FVector Center,FVector Extent,bool bGround)
        {
            auto* Shape = NewObject<UBoxComponent>(State.Planet().Scene());
            Shape->SetMobility(EComponentMobility::Static);
            Shape->InitBoxExtent(Extent);
            Shape->SetWorldTransform(FTransform(DragPlane.GetRotation(),DragPlane.TransformPosition(Center)));
            Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Shape->SetCollisionObjectType(bGround ? ECC_WorldStatic : ECC_WorldDynamic);
            Shape->SetCollisionResponseToAllChannels(ECR_Block);
            if (bGround) Shape->ComponentTags.Add(TEXT("HomeSurface"));
            else Shape->SetCollisionResponseToChannel(ECC_Visibility,ECR_Ignore);
            Shape->SetGenerateOverlapEvents(false);
            Shape->RegisterComponent();
            return Shape;
        };
        const auto Platform = [&](double Range)
        {
            Origin = Pawn.GetActorLocation()+Frame.GetAxisX()*Range+Up*20.;
            DragPlane = FTransform(Module::SurfaceFrame(GH::Planet::FrameFor(Pawn.GetWorld()).UpAt(Origin), FQuat::Identity),Origin);
            Box(FVector(90.,90.,-5.),FVector(130.,130.,5.),true);
            // 按首击的真实命中点和方材局部轴构造末端射线，与玩家拖动使用同一个放置平面。
            FGHBuildRequest Intent,Actual;
            Intent.Eye = Origin+Up*200.;
            Intent.Aim = -Up;
            Intent.Spec.Shape = EGHShape::Cube;
            Intent.Spec.Material = 2;
            FConstructionPlan Plan;
            const auto Status = Pawn.Construction()->PreviewStock(Intent,Plan,Actual);
            if (!Test.TestTrue(FString::Printf(TEXT("平台首击 状态=%d 偏离=%.3fcm"),int32(Status),
                FVector::Dist(Origin,Actual.Hit)),Status==EPlacement::Ready && Plan.Added.Num()==1 &&
                Plan.Added[0].GroundModule() && Actual.Hit.Equals(Origin,.1))) return false;
            DragPlane = FTransform(Plan.Added[0].Pose().GetRotation(),Actual.Hit);
            return true;
        };
        const auto Count = [&](EGHBuildPattern Pattern,int32 Width,int32 Depth,int32 Layers,int32 Added,
            int32 Skipped,int32 Shortage,bool bCommit)
        {
            FGHBuildRequest Intent,Actual;
            Intent.Eye = Origin+Up*200.;
            Intent.Aim = -Up;
            const auto End = DragPlane.TransformPosition(FVector((Width-1)*20.,(Depth-1)*20.,0.));
            Intent.Drag = {Intent.Eye,(End-Intent.Eye).GetSafeNormal()};
            Intent.Pattern = Pattern;
            Intent.Layers = Layers;
            Intent.Spec.Shape = EGHShape::Cube;
            Intent.Spec.Material = 2;
            const int32 Before = Bag.GetSnapshot().StockCount(2,EGHShape::Cube);
            const int32 InventoryVersion = Bag.GetSnapshot().Revision;
            const int32 Revision = State.Planet().Structures().Revision();
            const int32 Size = State.Planet().Structures().Pieces().Num();
            FConstructionPlan Plan;
            const auto Status = Pawn.Construction()->PreviewStock(Intent,Plan,Actual);
            const FString Case = FString::Printf(TEXT("%d×%d×%d 状态=%d 末格=(%d,%d) 实装=%d 跳过=%d 缺料=%d"),
                Width,Depth,Layers,int32(Status),Actual.EndOffset.X,Actual.EndOffset.Y,
                Plan.Added.Num(),Plan.SkippedCount,Plan.Shortage);
            if (!Test.TestTrue(Case,Status==EPlacement::Ready && Actual.EndOffset==FIntPoint(Width-1,Depth-1) &&
                !Plan.bRisk && Plan.Added.Num()==Added &&
                Plan.SkippedCount==Skipped && Plan.Skipped.Num()==Skipped && Plan.Shortage==Shortage &&
                Plan.Cost.Required(Slot)==Added)) return false;
            if (!Test.TestTrue(TEXT("仅预览、取消均不改世界及余额"),State.Planet().Structures().Revision()==Revision &&
                State.Planet().Structures().Pieces().Num()==Size && Bag.GetSnapshot().Revision==InventoryVersion &&
                Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==Before)) return false;
            if (!bCommit) return true;
            int32 First = 0;
            const auto Receipt = UGHConstructionComponent::BuildAuthority.Execute(FGHActorAuthority(Pawn), Actual, First);
            if (!Test.TestTrue(TEXT("专服只为成功落位的方材结算"),Receipt && *Receipt==EPlacement::Ready && First>0 &&
                State.Planet().Structures().Revision()==Revision+1 && State.Planet().Structures().Pieces().Num()==Size+Added &&
                Bag.GetSnapshot().Revision==InventoryVersion+1 &&
                Bag.GetSnapshot().StockCount(2,EGHShape::Cube)==Before-Added)) return false;
            for (int32 I=Size; I<Size+Added; ++I)
            {
                const auto& P = State.Planet().Structures().Pieces()[I];
                if (!Test.TestTrue(TEXT("成功件的身份、接地和碰撞都已发布"),
                    P.Id==First+I-Size && P.Fixed() && P.GroundModule() && P.Contacts && P.Body.IsValid() &&
                    P.Pose().Equals(Plan.Added[I-Size].Pose(),.01))) return false;
            }
            return true;
        };
        if (!Platform(480.)) return false;
        const int32 FootIndex = State.Planet().Structures().Pieces().Num();
        if (!Count(EGHBuildPattern::Line,5,1,1,5,0,0,false) ||
            !Count(EGHBuildPattern::Plane,3,4,1,12,0,0,false) ||
            !Count(EGHBuildPattern::Volume,2,2,3,12,0,0,false)) return false;
        Box(FVector(20.,0.,10.),FVector(3.),false);
        Box(FVector(40.,60.,10.),FVector(3.),false);
        // 缺一个地脚时上层可沿侧面受力。单列中间被挡时，上方两格才是孤岛。
        if (!Count(EGHBuildPattern::Volume,2,2,3,11,1,0,false)) return false;
        auto* Gap = Box(FVector(0.,0.,30.),FVector(3.),false);
        const bool bSkippedIsland = Count(EGHBuildPattern::Volume,1,1,4,1,3,0,false);
        Gap->DestroyComponent();
        if (!bSkippedIsland || !Count(EGHBuildPattern::Plane,3,4,1,10,2,0,true)) return false;
        if (!Platform(-650.)) return false;
        if (!Count(EGHBuildPattern::Plane,10,10,1,60,0,40,true)) return false;
        UE_LOG(LogTemp,Display,TEXT("ServerStockBatch OK line=5 plane=12 volume=12 skipped=2 blockedPaid=10 unsupported=2 shortage=40 shortagePaid=60 cancel=0"));

        // 首格对齐平台角上的地脚，沿负 X 伸出，避免相邻石块成为第二个支点。
        Materials[GH::Inventory::Stone] = 40;
        if (!Test.TestTrue(TEXT("备齐悬臂用石材"),
            Bag.ApplyMaterials(Materials,Bag.GetSnapshot().Revision,Error))) return false;
        Supply = Bag.GetSnapshot();
        if (!Test.TestTrue(TEXT("批量加工两根四米石方"),Supply.PlanStockCraft(2,EGHShape::Rod4,2) == GH::Inventory::EChange::Success &&
            Bag.CommitSnapshot(MoveTemp(Supply),Bag.GetSnapshot().Revision,Bag.GetSnapshot().Layout.Version, [] {}) == EGHResult::Success &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Rod4)==2)) return false;
        FGHBuildRequest Intent,Actual;
        const auto& Foot = State.Planet().Structures().Pieces()[FootIndex];
        const int32 FootId = Foot.Id;
        Intent.Eye = Foot.Pose().TransformPosition(FVector(0.,0.,180.));
        Intent.Aim = -Foot.Pose().GetUnitAxis(EAxis::Z);
        Intent.Spec.Material = 2;
        Intent.Spec.Shape = EGHShape::Rod4;
        // 旋转编号已改为面×转角。Turns=0 让四米杆沿台外伸出，只落在角上地脚。
        Intent.Turns = 0;
        FConstructionPlan Plan;
        if (!Test.TestTrue(TEXT("同一支点先试放单根，未超载"),
            Pawn.Construction()->PreviewStock(Intent,Plan,Actual)==EPlacement::Ready && Actual.TargetId==FootId &&
            !Plan.bRisk && Plan.Added.Num()==1 && Plan.Added[0].HostId==FootId &&
            Plan.Added[0].SupportCount()==1)) return false;
        Intent.Pattern = EGHBuildPattern::Volume;
        Intent.Drag = {Intent.Eye,Intent.Aim};
        Intent.Layers = 2;
        const int32 Version = State.Planet().Structures().Revision();
        const int32 StockRevision = Bag.GetSnapshot().Revision;
        const int32 Start = State.Planet().Structures().Pieces().Num();
        if (!Test.TestTrue(TEXT("默认承载下两根叠放可施工，试算不扣料"),
            Pawn.Construction()->PreviewStock(Intent,Plan,Actual)==EPlacement::Ready && !Plan.bRisk && !Plan.Problem &&
            Plan.Added.Num()==2 && Plan.Cost.Required(GH::Stock::Index(2,EGHShape::Rod4))==2 &&
            State.Planet().Structures().Revision()==Version && StockRevision==Bag.GetSnapshot().Revision)) return false;
        int32 Problem = 0;
        if (!Test.TestTrue(TEXT("降低承载后同一方案被拒，构件与库存不变"),
            Validation::CheckBatch({Foot},Plan.Added,FLoadRules(.01),Problem)==EPlacement::Overload && Problem &&
            State.Planet().Structures().Pieces().Num()==Start && State.Planet().Structures().Revision()==Version &&
            Bag.GetSnapshot().Revision==StockRevision && Bag.GetSnapshot().StockCount(2,EGHShape::Rod4)==2)) return false;
        int32 First = 0;
        const auto Placed = UGHConstructionComponent::BuildAuthority.Execute(FGHActorAuthority(Pawn), Actual, First);
        if (!Test.TestTrue(TEXT("正常施工只发布一次，按两根实扣"),
            Placed && *Placed==EPlacement::Ready &&
            First==Plan.Added[0].Id && State.Planet().Structures().Revision()==Version+1 &&
            State.Planet().Structures().Pieces().Num()==Start+2 && Bag.GetSnapshot().Revision==StockRevision+1 &&
            Bag.GetSnapshot().StockCount(2,EGHShape::Rod4)==0)) return false;
        const auto& Parts = State.Planet().Structures().Pieces();
        int32 Replay = 0;
        const auto Repeated = UGHConstructionComponent::BuildAuthority.Execute(FGHActorAuthority(Pawn), Actual, Replay);
        if (!Test.TestTrue(TEXT("重放施工请求不能再扣费或创建残件"),
            Repeated && *Repeated!=EPlacement::Ready &&
            !Replay && State.Planet().Structures().Revision()==Version+1 && Bag.GetSnapshot().Revision==StockRevision+1 &&
            Parts[Start].Fixed() && Parts[Start+1].Fixed() && !State.Planet().Scene()->FindDebris(First))) return false;
        if (!VerifyStockDismantle(Test,State,Bag,FootIndex,EquipGun)) return false;
        const auto* Group = State.Planet().Scene()->FindDebris(First);
        return Test.TestTrue(TEXT("拆除唯一支点后两根横梁一起进入物理场景"),
            Parts[Start].GroupId==First && Parts[Start+1].GroupId==First &&
            Group && Group->IsActiveGroup() && Group->GetMembers().Num()==2);
    }
}

namespace GH::Planet
{
    // 独立专服用例可在重开后继续改造现场。比较两个岔口之间沿原山口和穿山平硐的折线长度。
    static bool CheckPassage(FAutomationTestBase& Test, AGHGalaxyGameState& State)
    {
        auto& Home = State.Planet();
        const auto& G = State.GetChart().Generation;
        FHomeLayout Layout;
        FGHPlanetTemplateRow Config;
        const auto Seed = Galaxy::Sample(G.TerrainSeed, "candidate/" + std::to_string(G.Candidate));
        if (!Test.TestTrue(TEXT("重建山口和两条平硐"), Data::ReadPlanetTemplate(G.TemplateId, Config).IsEmpty() &&
            Layout.Build(Seed, FLandform(Seed, Home.Terrain()->Radius(), Config), Config))) return false;
        const auto Center = [&](int32 I)
        {
            const FVector Floor = Layout.AditFloor[I];
            return Floor + Floor.GetSafeNormal() * 1.3;
        };
        const FVector A = Center(0), B = Center(1), Aim = (B - A).GetSafeNormal();
        const FQuat Pose = FQuat::FindBetweenNormals(FVector::UpVector, (A + B).GetSafeNormal());
        const auto Capsule = GetDefault<AGHPlanetCharacter>()->GetCapsuleComponent()->GetCollisionShape();
        const auto Blocked = [&]
        {
            return State.GetWorld()->SweepTestByObjectType(State.Planet().Frame().ToWorld(A), State.Planet().Frame().ToWorld(B),
                Pose, FCollisionObjectQueryParams(ECC_WorldStatic), Capsule);
        };
        const FVector Mid = (A + B) * .5;
        const auto Cut = Home.Terrain()->PlanBrush(ETool::Tunnel, Mid - Aim * (.5 * Config.WallThicknessM), Aim, 0);
        if (!Test.TestTrue(TEXT("穿山前岩壁阻挡，钻通后角色胶囊可通过"), Blocked() &&
            !Home.CommitBrush(Cut, [] { return true; }).IsEmpty() && !Blocked())) return false;
        const auto& Trail = Layout.Trail;
        double Over = 0.;
        for (int32 I = 2; I < Trail.Num() - 1; ++I) Over += FVector::Dist(Trail[I-1], Trail[I]);
        const double Through = FVector::Dist(Trail[1], A) + FVector::Dist(A, B) + FVector::Dist(B, Trail[Trail.Num()-2]);
        UE_LOG(LogTemp, Display, TEXT("Home passage pass_m=%.2f shortcut_m=%.2f"), Over, Through);
        const auto Fill = Home.Terrain()->PlanBrush(ETool::Fill, Mid, -Aim, 0);
        return Test.TestTrue(TEXT("近路更短，原地回填后重新阻挡胶囊"), Through < Over &&
            !Home.CommitBrush(Fill, [] { return true; }).IsEmpty() && Blocked());
    }

    // 施工留在两端入场订阅内。岩柱选在台地侧面，避开落点、地基和断根树。
    static FVector PillarBase(const FHomeTerrain& Field)
    {
        const auto& Sites = Field.Landmarks();
        const FVector Side = (Sites.Landing[1] - Sites.Landing[0]).GetSafeNormal();
        const auto* Tree = Checks::ReopenTree(Field);
        const double Offset = Tree && (Tree->RootM - Sites.Plateau).Dot(Side) > 0. ? -16. : 16.;
        const FVector Axis = (Sites.Plateau + Side * Offset).GetSafeNormal();
        return Axis * (Field.Radius() + Field.SurfaceHeight(Axis));
    }

    static bool PrepareCollapse(FAutomationTestBase& Test, UGHPlanetInstance& Home)
    {
        const auto Field = Home.Terrain();
        const auto Edit = [&](ETool Tool, FVector Point, FVector Direction)
        {
            return !Home.CommitBrush(Field->PlanBrush(Tool, Point, Direction, 0), [] { return true; }).IsEmpty();
        };
        const auto* Tree = Checks::ReopenTree(*Field);
        if (!Test.TestTrue(TEXT("可断根的树具有真实碰撞"), Tree && Home.Scene()->IsTreeActive(Tree->Id))) return false;
        if (!Test.TestTrue(TEXT("挖空树根自动清除树木"), !Field->TreeRemoved(Tree->Id) &&
            Edit(ETool::Dig, Tree->RootM, -Tree->RootM.GetSafeNormal()) && Field->TreeRemoved(Tree->Id))) return false;
        const FVector Base = PillarBase(*Field), Axis = Base.GetSafeNormal();
        for (int32 I = 0; I <= 10; I += 2)
            if (!Test.TestTrue(TEXT("逐段填筑岩柱"), Edit(ETool::Fill, Base + Axis * I, Axis))) return false;
        const int32 Old = Home.Scene()->GetRocks().Num();
        return Test.TestTrue(TEXT("切断岩柱后释放落石"), Edit(ETool::Tunnel, Base + Axis * 6., -Axis) &&
            Home.Scene()->GetRocks().Num() > Old);
    }
}

struct FGHBuildingFireTest
{
    static bool Enabled()
    {
        FString Floor;
        return FParse::Value(FCommandLine::Get(), TEXT("GHFireFloor="), Floor) && Floor == TEXT("1");
    }

    static bool Check(FAutomationTestBase& Test, UGHBuildingState& State, AGHHomeScene& Scene, AGHPlanetCharacter& Walker)
    {
        using namespace GH::Building;
        using EKind = FGHArrowEffect::EKind;
        const FGHArrowEffect Fire{EKind::Fire, 9, 4000, 1000};
        const FGHArrowSource Source(Walker);
        auto& World = *State.GetWorld();
        const auto& Parts = State.Pieces();
        const auto Pose = Parts[0].Pose();
        const auto Start = Pose.TransformPosition(FVector(-18., 0., 7.));
        const auto Direction = Pose.GetUnitAxis(EAxis::X);
        auto* Beast = World.SpawnActor<AGHWildBeast>(Start + Direction * 36., FRotator::ZeroRotator);
        if (!Test.TestTrue(TEXT("墙后放置活兽"), IsValid(Beast) && Beast->Health() > 0)) return false;
        ON_SCOPE_EXIT { Beast->Destroy(); };
        double Distance = 0.;
        FHitResult Hit;
        const auto Trace = [&] { return GH::Archery::TraceShot(Source, {}, Start, Direction, 45., 2., Distance, Hit); };
        const int32 Revision = State.Revision();
        const auto Idle = [&] { return State.Burns.IsEmpty() && !World.GetTimerManager().TimerExists(State.BurnTimer); };
        if (!Test.TestTrue(TEXT("首个箭面是下层木墙，墙后兽未命中"),
            !Trace() && Hit.IsValidBlockingHit() && Hit.GetComponent() == Parts[0].Body.Get())) return false;
        State.Ignite(Hit, {}, Fire);
        State.Ignite(Hit, Source, {EKind::Poison, 3, 3000, 1000});
        auto Forged = Hit;
        Forged.ImpactPoint = Pose.GetLocation();
        State.Ignite(Forged, Source, Fire);
        if (!Test.TestTrue(TEXT("无射手、非火箭和伪造接触不点燃"), Idle() && State.Revision() == Revision)) return false;
        State.Ignite(Hit, Source, Fire);
        if (!Enabled()) return Test.TestTrue(TEXT("未授权地基不点燃"), Idle() && State.Revision() == Revision);

        const int64 Now = GH::Archery::TimeMs(World);
        if (!Test.TestTrue(TEXT("授权木墙点燃一次并启动计时器，命中时不扣损"),
            Now >= 4000 && State.Burns.Num() == 1 && World.GetTimerManager().TimerExists(State.BurnTimer) &&
            State.Burns[0].NextMs == Now + 1000 && State.Burns[0].EndMs == Now + 4000 &&
            !Parts[0].ModuleDamage && State.Revision() == Revision)) return false;
        auto Denied = Parts[0];
        Denied.Spec.Material = Block::Stone;
        Test.TestFalse(TEXT("石墙拒绝燃烧"), State.CanBurn(Denied, Source, Fire.Power));
        Denied = Parts[0];
        ++Denied.FloorId;
        Test.TestFalse(TEXT("其他地基拒绝燃烧"), State.CanBurn(Denied, Source, Fire.Power));

        auto* Peer = World.SpawnActor<AGHInventoryPlayerController>();
        if (!Test.TestNotNull(TEXT("第二名射手的控制器"), Peer)) return false;
        auto& Session = *Peer->FindComponentByClass<UGHPlayerSession>();
        ON_SCOPE_EXIT
        {
            FGHSessionSnapshot Discard;
            Session.ReleasePlayer(Discard);
            Peer->Destroy();
        };
        Peer->FindComponentByClass<UGHInventoryComponent>()->RestorePlayer({});
        Session.RestorePlayer({});
        auto* Archer = Scene.Land(*Peer);
        if (!Test.TestNotNull(TEXT("第二名射手降落"), Archer)) return false;
        // 同帧平移整条时间轴，保留真实专服世界和碰撞。每次推进均经过生产的周期结算。
        const auto Elapse = [&](int64 Delta)
        {
            auto& Burn = State.Burns[0];
            Burn.StartMs -= Delta;
            Burn.NextMs -= Delta;
            Burn.EndMs -= Delta;
            State.LastBurnAdvanceMs = -1;
        };
        const auto Instance = State.Burns[0].Instance;
        Elapse(1000);
        State.Ignite(Hit, FGHArrowSource(*Archer), Fire);
        if (!Test.TestTrue(TEXT("同刻第二名射手只续期，首跳、来源和实例不变"),
            State.Burns.Num() == 1 && State.Burns[0].Instance == Instance && State.Burns[0].Source == Source &&
            State.Burns[0].Stacks == 1 && State.Burns[0].NextMs == Now && State.Burns[0].EndMs == Now + 4000 &&
            State.Revision() == Revision && !Parts[0].ModuleDamage)) return false;

        const auto Repair = [&]
        {
            FPiece Repaired;
            FConstructionCost Cost;
            const auto Timer = State.BurnTimer;
            return PlanModuleRepair(Parts[0], &Repaired, Cost, &World) == EPlacement::Ready &&
                State.CommitConstruction({.Updated = MakeArrayView(&Repaired, 1)}, [] { return true; }) == GH::Building::EPlacement::Ready &&
                Parts[0].Body.Get() == Hit.GetComponent() && !Parts[0].ModuleDamage &&
                Idle() && !World.GetTimerManager().TimerExists(Timer);
        };
        TArray<double> Samples;
        for (int32 I = 0; I < 21; ++I)
        {
            if (I) State.Ignite(Hit, Source, Fire);
            if (!Test.TestTrue(TEXT("修复后能重新点燃"), State.Burns.Num() == 1)) return false;
            Elapse(I ? 1001 : 1);
            const int32 Before = State.Revision();
            const double Begin = FPlatformTime::Seconds();
            const bool bAdvanced = GH::Combat::PrepareSight(World);
            Samples.Add((FPlatformTime::Seconds() - Begin) * 1.e6);
            if (!Test.TestTrue(TEXT("首跳扣除木材减伤且同毫秒视线不重复扣损"),
                bAdvanced && !GH::Combat::PrepareSight(World) && State.Revision() == Before + 1 &&
                Parts[0].ModuleDamage == 7 && !Parts[1].ModuleDamage && State.Burns.Num() == 1)) return false;
            if (!Test.TestTrue(TEXT("修复复用原碰撞并撤销旧火和计时器"), Repair())) return false;
        }
        Samples.Sort();
        UE_LOG(LogTemp, Display, TEXT("BuildingFire single tick parts=2 n=21 median_us=%.2f p95_us=%.2f active=1 interval_ms=%d timers_after=%d"),
            Samples[10], Samples[19], Fire.IntervalMs, int32(World.GetTimerManager().TimerExists(State.BurnTimer)));

        State.Ignite(Hit, Source, {EKind::Fire, 3, 4000, 1000});
        if (!Test.TestTrue(TEXT("低威力火箭也可有效点燃"), State.Burns.Num() == 1)) return false;
        Elapse(4000);
        const int32 Expiry = State.Revision();
        State.WakeBurns();
        if (!Test.TestTrue(TEXT("到期同刻只补前三跳并解除计时器"),
            State.Revision() == Expiry + 3 && Parts[0].ModuleDamage == 3 && Idle() && Repair())) return false;
        for (const int64 Elapsed : {1000, 1001})
        {
            const FGHArrowSource Previous(*Archer);
            State.Ignite(Hit, Previous, Fire);
            if (!Test.TestTrue(TEXT("换绑前点燃木墙"), State.Burns.Num() == 1)) return false;
            Elapse(Elapsed);
            FGHSessionSnapshot Saved;
            Session.ReleasePlayer(Saved);
            Session.RestorePlayer(MoveTemp(Saved));
            State.WakeBurns();
            if (!Test.TestTrue(TEXT("换绑只结算更早的火伤，同刻和后续跳点失效"),
                !Previous.Get() && Idle() && Parts[0].ModuleDamage == (Elapsed == 1000 ? 0 : 7) &&
                (Elapsed == 1000 || Repair()))) return false;
        }
        const FGHArrowSource PeerSource(*Archer);
        State.Ignite(Hit, PeerSource, Fire);
        if (!Test.TestTrue(TEXT("第二名射手单独点燃"), State.Burns.Num() == 1)) return false;
        Elapse(1001);
        Peer->UnPossess();
        State.Ignite(Hit, PeerSource, Fire);
        if (!Test.TestTrue(TEXT("失控前结清上一跳，旧射手不能续火"),
            !PeerSource.Get() && Parts[0].ModuleDamage == 7 && Idle() && Repair())) return false;

        // 上层即使恰好触坡，也只保留下层一个支点。
        auto Upper = Parts[1];
        Upper.Contacts = 0;
        if (!Test.TestTrue(TEXT("上层只靠下层木墙支撑"),
            State.CommitConstruction({.Updated = MakeArrayView(&Upper, 1)}, [] { return true; }) == GH::Building::EPlacement::Ready && Parts[1].Fixed())) return false;
        TArray<FPiece> Rebuild{Parts[0], Parts[1]};
        State.Ignite(Hit, Source, Fire);
        if (!Test.TestTrue(TEXT("重新点燃支点"), State.Burns.Num() == 1)) return false;
        Elapse(3000);
        const int32 Before = State.Revision();
        State.AdvanceBurns();
        if (!Test.TestTrue(TEXT("跨帧补算只提交严格早于当前毫秒的两跳"),
            State.Revision() == Before + 2 && Parts[0].ModuleDamage == 14 && State.Burns.Num() == 1)) return false;
        {
            TGuardValue<bool> Fail(State.bFailDebrisSpawn, true);
            Elapse(1);
            State.WakeBurns();
            if (!Test.TestTrue(TEXT("脱落提交失败不发版本，不扣损，不遗留燃烧"),
                State.Revision() == Before + 2 && Parts[0].ModuleDamage == 14 && Parts[1].Fixed() &&
                !Scene.FindDebris(Upper.Id) && Idle())) return false;
        }
        State.Ignite(Hit, Source, Fire);
        if (!Test.TestTrue(TEXT("失败后新命中可再次点燃"), State.Burns.Num() == 1)) return false;
        Elapse(4000);
        if (!Test.TestTrue(TEXT("下一箭先结清旧火，墙毁后才命中原来被挡的兽"),
            Trace() == Beast && !Hit.bBlockingHit && Parts[0].bRemoved && Idle())) return false;
        const auto* Group = Scene.FindDebris(Upper.Id);
        State.AdvanceBurns();
        if (!Test.TestTrue(TEXT("最后支点烧毁只脱落一次，残件标记来源"),
            State.Revision() == Before + 3 && Group && Group->FromFire() && Group->GetMembers().Num() == 1 &&
            Parts[1].GroupId == Upper.Id && State.Dismantle(Parts[1], [] { return true; }) == GH::Building::EPlacement::Ready)) return false;

        // 复原原址给后续挖地测试，使用新编号，拒绝沿用旧地基的点燃权限。
        for (auto& Part : Rebuild)
        {
            Part.Body.Reset();
            Part.Id += 2;
            Part.FloorId += 2;
            if (Part.HostId) Part.HostId += 2;
        }
        if (!Test.TestTrue(TEXT("原址重建两件木材"), State.CommitConstruction({MoveTemp(Rebuild)}, [] { return true; }) == GH::Building::EPlacement::Ready &&
            Parts.Num() == 4 && Parts[2].Fixed() && Parts[3].Fixed() && !Trace() && Hit.GetComponent() == Parts[2].Body.Get()))
            return false;
        State.Ignite(Hit, Source, Fire);
        return Test.TestTrue(TEXT("换件不继承燃烧或旧地基授权"), Idle() && !Parts[2].ModuleDamage);
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHHomeSceneTest, "GalaxyHaven.Server.HomeScene",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHHomeSceneTest::RunTest(const FString&)
{
    using namespace GH::Planet;
    if (!IsRunningDedicatedServer()) return true;
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
    {
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    }
    if (!TestNotNull(TEXT("需要独立服务端世界"), World)) return false;
    auto* State = World->GetGameState<AGHGalaxyGameState>();
    if (!TestNotNull(TEXT("存在权威游戏状态"), State) ||
        !TestNull(TEXT("不占用已有家园"), State->Planet().Scene())) return false;
    const auto& Generation = State->GetChart().Generation;
    TestTrue(TEXT("提供共享星球参数"), Generation.PlanetId == TEXT("H1") && Generation.DiameterM == 200);
    TestEqual(TEXT("公共星图含独立轨道战区"), State->GetChart().Planets.Num(), 26);

    if (!TestTrue(TEXT("服务端有地形数据"), State->Planet().HomeTerrain.IsValid())) return false;
    const auto FreshTerrain = FHomeTerrain::Create(Generation);
    if (!TestTrue(TEXT("按本局描述重建天然地形"), FreshTerrain.IsValid())) return false;
    const auto SavedTerrain = State->Planet().HomeTerrain;
    const auto SavedPieces = MoveTemp(State->Planet().Structures().HomePieces);
    const auto SavedBuildings = MoveTemp(State->Planet().Structures().Buildings);
    const auto SavedGrid = MoveTemp(State->Planet().Structures().BuildingGrid);
    const auto SavedChunks = MoveTemp(State->Planet().Structures().BuildChunks);
    const auto SavedHistory = MakeShared<TArray<TMap<int32,FGHPlacedPart>>>();
    for (auto& Delta : State->Planet().Structures().BuildHistory) SavedHistory->Add(MoveTemp(Delta));
    const int32 SavedRevision = State->Planet().Structures().BuildRevision;
    const int32 SavedTerrainRevision = State->Planet().TerrainRevision;
    const auto SavedGroundChunks = MoveTemp(State->Planet().GroundChunks);
    const auto SavedGroundHistory = MoveTemp(State->Planet().GroundHistory);
    const auto SavedStructureHistory = MoveTemp(State->Planet().StructureHistory);
    const bool bSavedOpen = State->Planet().bOpenedBefore;
    State->Planet().Structures().BuildRevision = State->Planet().TerrainRevision = 0;
    const auto Restore = [State, SavedTerrain, SavedPieces, SavedBuildings, SavedHistory, SavedRevision,
        SavedTerrainRevision, SavedGroundHistory, SavedStructureHistory, bSavedOpen, SavedGrid, SavedChunks, SavedGroundChunks]
    {
        State->Planet().Close();
        State->Planet().bOpenedBefore = bSavedOpen;
        State->Planet().HomeTerrain = SavedTerrain;
        State->Planet().Structures().HomePieces = SavedPieces;
        State->Planet().Structures().Buildings = SavedBuildings;
        State->Planet().Structures().BuildingGrid = SavedGrid;
        State->Planet().Structures().BuildChunks = SavedChunks;
        for (int32 I = 0; I < SavedHistory->Num(); ++I) State->Planet().Structures().BuildHistory[I] = MoveTemp((*SavedHistory)[I]);
        State->Planet().Structures().BuildRevision = SavedRevision;
        State->Planet().TerrainRevision = SavedTerrainRevision;
        State->Planet().GroundChunks = SavedGroundChunks;
        State->Planet().GroundHistory = SavedGroundHistory;
        State->Planet().StructureHistory = SavedStructureHistory;
        return true;
    };
    State->Planet().bOpenedBefore = false;
    State->Planet().HomeTerrain = FreshTerrain;

    // 未生成完就离开。迟到的异步结果不能覆盖重新打开的场景。
    TWeakObjectPtr<AGHHomeScene> First = State->Planet().Open();
    State->Planet().Close();
    TestFalse(TEXT("取消首次生成"), First.IsValid());
    auto* Scene = State->Planet().Open();
    if (!TestNotNull(TEXT("无界面创建家园"), Scene))
    {
        Restore();
        return false;
    }
    TestTrue(TEXT("重复打开复用当前场景"), Scene == State->Planet().Open());
    struct FVisit
    {
        TWeakObjectPtr<AGHInventoryPlayerController> FailedPlayer;
        TWeakObjectPtr<AGHFieldStation> Service, Port;
        TWeakObjectPtr<AGHBuildingDebris> OldGroup;
        TWeakObjectPtr<UGHRegionPresence> Presence;
        TArray<EGHRegionState> Events;
        FDelegateHandle Ready;
        double Start = FPlatformTime::Seconds();
        bool bRestored = false;
    };
    auto Visit = MakeShared<FVisit>();
    // 无连接的测试控制器不会收到客户端回执。首次进入和重开后都要确认当前玩家的落地区订阅。
    const auto ConfirmLanding = [this](AGHHomeScene& Home, AGHInventoryPlayerController& Player)
    {
        auto* Subscription = Player.FindComponentByClass<UGHBuildingSync>();
        const auto Focus = Home.LandingCenter(Player);
        if (!TestTrue(TEXT("测试控制器持有落地区订阅"), Subscription && Focus &&
            Home.SetLandingRegion(Player, 1, *Focus) &&
            Home.NetworkRange(Player, {}, {}, Subscription->Active.Keys,
                Subscription->Active.Groups, Subscription->Active.Rocks))) return false;
        Subscription->bReady = true;
        return true;
    };
    const auto RunVisit = [this, State, Visit, ConfirmLanding](bool bMissingBag)
    {
        auto* Scene = State->Planet().Open();
        if (!TestNotNull(TEXT("进入家园"), Scene)) return true;
        if (!bMissingBag && FGHBuildingFireTest::Enabled() && GH::Archery::TimeMs(*State->GetWorld()) < 4000 &&
            FPlatformTime::Seconds() - Visit->Start < 40) return false;
        if (Scene->IsLoading() && FPlatformTime::Seconds() - Visit->Start < 40) return false;
        auto& VisitWorld = *State->GetWorld();
        if (!TestTrue(TEXT("无客户端时地形碰撞与公共站点就绪"), Scene->IsReady() && AGHFieldStation::Ready(VisitWorld)))
        {
            State->Planet().Close();
            return true;
        }
        if (bMissingBag)
        {
            Visit->Service = AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Service);
            Visit->Port = AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Port);
        }
        else
        {
            // 先等树根与岩柱周围的实际碰撞就绪，再同帧施工。
            const auto Field = State->Planet().Terrain();
            const FVector Base = PillarBase(*Field);
            const FVector Foot = State->Planet().Frame().ToWorld(Base);
            bool bLoaded = Scene->EnsureMovement(Foot, Foot + Base.GetSafeNormal() * 1000., 1600.);
            if (const auto* Tree = Checks::ReopenTree(*Field))
            {
                const FVector Root = State->Planet().Frame().ToWorld(Tree->RootM);
                bLoaded &= Scene->EnsureMovement(Root, Root, 1200.);
            }
            if (!bLoaded && FPlatformTime::Seconds() - Visit->Start < 40.) return false;
            TestTrue(TEXT("空服重开复用两座固定站点"),
                Visit->Service.Get() == AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Service) &&
                Visit->Port.Get() == AGHFieldStation::StationAt(VisitWorld, EGHStationSite::Port));
            if (!TestTrue(TEXT("树根和岩柱区域可施工"), bLoaded))
            {
                State->Planet().Close();
                return true;
            }
        }
        auto* Player = State->GetWorld()->SpawnActor<AGHInventoryPlayerController>();
        ON_SCOPE_EXIT
        {
            State->Planet().Close();
            TestNull(TEXT("退出后释放当前场景"), State->Planet().Scene());
            if (IsValid(Player))
            {
                TestNull(TEXT("退出后解除控制"), Player->GetPawn());
                Player->Destroy();
            }
        };
        if (!TestNotNull(TEXT("创建测试控制器"), Player)) return true;
        Player->FindComponentByClass<UGHInventoryComponent>()->RestorePlayer({});
        Player->FindComponentByClass<UGHPlayerSession>()->RestorePlayer({});
        auto* Walker = Scene->Land(*Player);
        if (TestNotNull(TEXT("无界面降落"), Walker))
        {
            if (bMissingBag)
            {
                // 用被拒的真实请求占用序号，无需修改起始场景。重绑前后的首号相同。
                auto& Build = *Walker->Construction();
                auto& Tool = *Walker->TerrainTool();
                const auto Submit = [&](const FGHActionEpoch& Epoch)
                {
                    Build.ServerBuild_Implementation(Epoch, {}, 1);
                    Tool.ServerEditTerrain_Implementation(Epoch, {}, 1);
                };
                const FGHActionEpoch Previous(*Walker);
                Submit(Previous);
                if (!TestTrue(TEXT("建造与地形各自记录首次请求"), Build.History.Receipts.Contains(1) &&
                    Build.History.Last == 1 && Tool.History.Last == 1 && Tool.History.Receipts.Contains(1))) return true;
                Tool.ServerEditTerrain_Implementation(Previous, {}, 2);
                Tool.LastReply = {};
                Tool.ClientBrushResult_Implementation(Previous, {false, INVTEXT("第一笔回执"), 1});
                if (!TestTrue(TEXT("长按时在途的后续操作不应吞掉首笔反馈"),
                    Tool.History.Last == 2 && Tool.GetTerrainReply().Operation == 1)) return true;
                const double Until = VisitWorld.GetTimeSeconds() + 5.;
                Build.NextBlockShot = Tool.NextEditTime = Until;
                const auto VerifyReset = [&](const FGHActionEpoch& Old)
                {
                    const FGHActionEpoch Current(*Walker);
                    Submit(Old);
                    Submit({Current.Control, Current.Life - 1});
                    Build.ServerQueryBuild_Implementation(Old, 1);
                    if (!TestTrue(TEXT("旧施工不能占号或恢复钻切笔画"), Old.Control != Current.Control &&
                        Old.Life == Current.Life && Player->GetPawn() == Walker && !Build.History.Last &&
                        Build.History.Receipts.IsEmpty() && !Tool.History.Last && Tool.History.Receipts.IsEmpty() &&
                        !Tool.LastCut.Id && !Tool.GetTerrainReply().Operation && !Build.GetBuildReply().Operation)) return false;
                    Submit(Current);
                    // 本地控制器可同步收到回执，模拟新请求仍在途时旧回执先到。
                    Build.LastBuildReply = {};
                    Tool.LastReply = {};
                    Walker->ShowToolFeedback(true, FText::GetEmpty(), 0.);
                    Tool.ClientBrushResult_Implementation(Old, {false, INVTEXT("旧笔刷回执"), 1});
                    Build.ClientBuildResult_Implementation(Old, 1, 7, 1, uint8(GH::Building::EPlacement::Ready),
                        true, EGHBuildAction::Place, 1);
                    return TestTrue(TEXT("新控制期复用首号，保留冷却并拒绝同号旧回执"),
                        Build.History.Last == 1 && Build.History.Receipts.Contains(1) &&
                        Tool.History.Last == 1 && Tool.History.Receipts.Contains(1) &&
                        !Build.GetBuildReply().Operation && !Tool.GetTerrainReply().Operation && !Walker->WasToolRejected() &&
                        Build.NextBlockShot == Until && Tool.NextEditTime == Until);
                };
                Tool.LastCut.Id = 7;
                Player->UnPossess();
                Player->Possess(Walker);
                if (!VerifyReset(Previous)) return true;
                Tool.LastCut.Id = 7;
                const FGHActionEpoch BeforeRestore(*Walker);
                FGHSessionSnapshot Snapshot;
                auto* Session = Player->FindComponentByClass<UGHPlayerSession>();
                Session->ReleasePlayer(Snapshot);
                Session->RestorePlayer(MoveTemp(Snapshot));
                if (!VerifyReset(BeforeRestore)) return true;
                const FGHActionEpoch Rebound(*Walker);
                auto* Next = VisitWorld.SpawnActor<AGHInventoryPlayerController>();
                if (!TestNotNull(TEXT("新施工者"), Next)) return true;
                Player->UnPossess();
                Next->Possess(Walker);
                Submit(Rebound);
                TestTrue(TEXT("新施工者不继承前任的冷却和请求"), Walker->GetController() == Next &&
                    !Build.NextBlockShot && !Tool.NextEditTime && !Build.History.Last && !Tool.History.Last);
                Next->UnPossess();
                Player->Possess(Walker);
                Next->Destroy();
                Visit->FailedPlayer = Player;
                auto* Component = Player->FindComponentByClass<UGHInventoryComponent>();
                if (!TestNotNull(TEXT("注入前存在库存"), Component)) return true;
                Component->DestroyComponent();
            }
            auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
            if (bMissingBag) TestNull(TEXT("模拟库存组件缺失"), Bag);
            else TestNotNull(TEXT("角色具有独立库存"), Bag);
            if (!Bag) return true;
            TestTrue(TEXT("控制权只交接一次"), Player->GetPawn() == Walker && Scene->Land(*Player) == Walker);
            if (!ConfirmLanding(*Scene, *Player)) return true;
            if (!GH::Building::VerifyMaterialExchange(*this,*Bag)) return true;
            const FVector Up = Walker->GetActorUpVector();
            const FVector Eye = Walker->GetActorLocation() + Up * 45;
            const FVector Aim = (Walker->GetActorForwardVector() * 3 - Up).GetSafeNormal();
            // 视图未绑定任何表现回调，构件的生成和移除也必须立即更新碰撞。
            using namespace GH::Building;
            auto Supply = Bag->GetSnapshot();
            const int32 Initial = Supply.StockCount(1,EGHShape::Cube);
            if (!TestTrue(TEXT("用开局木材加工两块方材"), Supply.PlanStockCraft(1,EGHShape::Cube,2) == GH::Inventory::EChange::Success &&
                Bag->CommitSnapshot(MoveTemp(Supply),Bag->GetSnapshot().Revision,Bag->GetSnapshot().Layout.Version, [] {}) == EGHResult::Success)) return true;
            FGHActorIntent StaleStock(*Walker);
            --StaleStock.Life;
            const auto StockRevision = Bag->GetSnapshot().Revision;
            Bag->ServerDropStock(StaleStock, 1, EGHShape::Cube, 1, StockRevision);
            if (!TestTrue(TEXT("前一生命不能投放当前方材"), Bag->GetSnapshot().Revision == StockRevision &&
                Bag->GetSnapshot().StockCount(1, EGHShape::Cube) == Initial + 2)) return true;
            FHitResult Before, After;
            const auto& Brush = UGHTerrainToolComponent::TestBrush;
            if (!TestTrue(TEXT("地形裁决已注册"), Brush.IsBound())) return true;
            const auto Edit = [&](ETool ToolType, FVector Origin, FVector Direction, const FVector* Expected = nullptr)
            {
                FText Feedback;
                return Brush.Execute(FGHActorAuthority(*Walker), ToolType, Origin, Direction, Expected, Feedback);
            };
            TestTrue(TEXT("远端伪造视点无效"), !Edit(ETool::Dig, Eye + Up * 3000, Aim));
            if (TestTrue(TEXT("服务端独立命中地表"), Walker->TerrainTool()->TraceBrush(ETool::Dig, Eye, Aim, Before) == GH::Interaction::ESiteResult::Ready))
            {
                FHitResult FillHit;
                FVector FillAim = Aim;
                bool bCanFill = false;
                for (int32 Angle = 180; Angle < 540 && !bCanFill; Angle += 30)
                {
                    FillAim = Aim.RotateAngleAxis(Angle, Up);
                    bCanFill = Walker->TerrainTool()->TraceBrush(ETool::Fill, Eye, FillAim, FillHit) == GH::Interaction::ESiteResult::Ready;
                }
                TestTrue(TEXT("找到附近无人时可以填充的施工点"), bCanFill);
                using namespace GH::Inventory;
                const auto& Stock = Bag->GetSnapshot();
                TestTrue(TEXT("普通服初始没有填土材料"), Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0);
                const int32 PaidRevision = Stock.Revision;
                FAmounts Full{};
                Full[Soil] = DefaultLimit(Soil);
                FText Error;
                TestTrue(TEXT("准备满背包"), Bag->ApplyMaterials(Full, PaidRevision, Error));
                TestTrue(TEXT("满背包拒绝整次挖掘"), !Edit(ETool::Dig, Eye, Aim) &&
                    State->Planet().HomeTerrain->GetChanges().IsEmpty() && Stock.Revision == PaidRevision + 1 && Stock.Quantity(Stone) == 0);
                Full[Soil] *= -1;
                TestFalse(TEXT("拒绝过期扣料请求"), Bag->ApplyMaterials(Full, PaidRevision, Error));
                TestTrue(TEXT("归还测试材料"), Bag->ApplyMaterials(Full, PaidRevision + 1, Error));
                FActorSpawnParameters Spawn;
                Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                const FVector Beside = FillHit.ImpactPoint + Up * 120 + Up.Cross(FillAim).GetSafeNormal() * 150;
                auto* Visitor = State->GetWorld()->SpawnActor<AGHExplorerCharacter>(Beside, Walker->GetActorRotation(), Spawn);
                if (TestNotNull(TEXT("在施工点旁加入另一名角色"), Visitor))
                {
                    TestTrue(TEXT("填土不能覆盖其他角色"), Walker->TerrainTool()->TraceBrush(ETool::Fill, Eye, FillAim, FillHit) == GH::Interaction::ESiteResult::Overlap &&
                        !Edit(ETool::Fill, Eye, FillAim));
                    Visitor->Destroy();
                }
                const FVector Stale = Before.ImpactPoint + Aim * 80;
                TestTrue(TEXT("过期命中不会挖到后面的洞壁"), !Edit(ETool::Dig, Eye, Aim, &Stale));
                TestTrue(TEXT("拒绝未知工具且地形不变"), !Edit(static_cast<ETool>(255), Eye, Aim) &&
                    State->Planet().HomeTerrain->GetChanges().IsEmpty());
                const auto Revision = Stock.Revision;
                TestTrue(TEXT("普通服零材料也能填土，且不改动背包"),
                    Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0 &&
                    Edit(ETool::Fill, Eye, FillAim) &&
                    Stock.Revision == Revision && Stock.Quantity(Soil) == 0 && Stock.Quantity(Stone) == 0);
                TestTrue(TEXT("挖掘产生脏块"), Edit(ETool::Dig, Eye, Aim));
                TestTrue(TEXT("挖掘成功后采集到泥土"), Stock.Revision == PaidRevision + 3 && Stock.Quantity(Soil) > 0);
                const auto Result = Walker->TerrainTool()->TraceBrush(ETool::Dig, Eye, Aim, After);
                TestTrue(TEXT("同帧碰撞反映挖掘结果"), Result == GH::Interaction::ESiteResult::Miss || After.Distance > Before.Distance + 100);
            }
            FGHBuildRequest Input, Quote;
            Input.Eye = Eye;
            Input.Spec.Material = 1;
            Input.Spec.Shape = EGHShape::Cube;
            FConstructionPlan Plan;
            int32 Id = 0;
            const auto& Authority = UGHConstructionComponent::BuildAuthority;
            if (!TestTrue(TEXT("权威入口已注册"), Authority.IsBound())) return true;
            const auto Build = [&](const FGHBuildRequest& Request, int32& PieceId)
            {
                const auto Decision = Authority.Execute(FGHActorAuthority(*Walker), Request, PieceId);
                TestTrue(TEXT("施工应返回明确裁决"), Decision.IsSet());
                return Decision ? *Decision : EPlacement::Invalid;
            };
            for (int32 Angle = 0; Angle < 360 && !Id; Angle += 15)
            {
                Input.Aim = Aim.RotateAngleAxis(Angle,Up);
                if (Walker->Construction()->PreviewStock(Input,Plan,Quote)!=EPlacement::Ready) continue;
                auto Forged = Quote;
                Forged.Kind = uint8(EPart::None);
                int32 FakeId = 0;
                TestTrue(TEXT("篡改构件类型被拒且未计费"),Build(Forged,FakeId)!=EPlacement::Ready &&
                    !FakeId && State->Planet().Structures().HomePieces.IsEmpty() && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+2);
                if (!TestTrue(TEXT("单件预览应只有一个落位"),Plan.Added.Num()==1)) return true;
                // 两根合法平端方材必须能进入碰撞暂存阶段，避免在规格校验时就提前返回。
                auto Low = Plan.Added[0];
                auto High = Low;
                Low.Spec.Shape = EGHShape::Rod1;
                Low.Spec.EndCm = 80.;
                Low.LocalCm.Z = 40;
                High.Id = Low.Id+1;
                High.Spec.Shape = EGHShape::Rod1;
                High.Contacts = 0;
                High.Spec.EndCm = 80.;
                High.LocalCm.Z = 120;
                High.HostId = Low.Id;
                TArray<FPiece> Trial{Low,High};
                const auto Baseline = State->Planet().Structures().BuildRevision;
                const auto BagVersion = Bag->GetSnapshot().Revision;
                auto Invalid = Trial;
                Invalid[1].Spec.StartCm = Invalid[1].Spec.EndCm;
                TestFalse(TEXT("批量中有零长度方材时整笔拒绝"),
                    State->Planet().Structures().CommitConstruction({Invalid},[]{ return true; }) == GH::Building::EPlacement::Ready);
                for (const bool bFailShape : {true,false})
                {
                    TGuardValue<int32> Failure(Scene->FailBlueprintPart,bFailShape ? 1 : INDEX_NONE);
                    bool bCostCalled = false;
                    const auto Pay = [&]()
                    {
                        bCostCalled = true;
                        TInlineComponentArray<UGHBuildingBox*> Staged;
                        Scene->GetComponents(Staged);
                        TestTrue(TEXT("扣费前两件实体碰撞已就绪且尚未响应射线"),
                            Staged.Num()==2 && Staged[0]->GetBodySetup() && Staged[1]->GetBodySetup() &&
                            Staged[0]->GetBodySetup()->AggGeom.BoxElems.Num()==1 &&
                            Staged[1]->GetBodySetup()->AggGeom.BoxElems.Num()==1 &&
                            Staged[0]->GetCollisionResponseToChannel(ECC_Visibility)==ECR_Ignore &&
                            Staged[1]->GetCollisionResponseToChannel(ECC_Visibility)==ECR_Ignore);
                        // 直接查询暂存碰撞，两根 80 cm 方材的端面均距各自中心 40 cm。
                        for (auto* Box : Staged)
                        {
                            FHitResult Cut;
                            const auto Transform = Box->GetComponentTransform();
                            const double Sign = Transform.GetLocation().Equals(Low.Pose().GetLocation(),.01) ? 1. : -1.;
                            const auto From = Transform.TransformPosition(FVector(-8.*Sign,0.,55.*Sign));
                            const auto To = Transform.TransformPosition(FVector(-8.*Sign,0.,25.*Sign));
                            TestTrue(TEXT("射线命中真实平端"),Box->LineTraceComponent(Cut,From,To,
                                FCollisionQueryParams(SCENE_QUERY_STAT(StockEnd),false)) &&
                                FMath::IsNearlyEqual(Cut.Distance,15.,.25));
                        }
                        return false;
                    };
                    const bool bApplied = State->Planet().Structures().CommitConstruction({Trial},Pay) == GH::Building::EPlacement::Ready;
                    TInlineComponentArray<UGHBuildingBox*> Remains;
                    Scene->GetComponents(Remains);
                    if (!TestTrue(bFailShape ? TEXT("创建第二件失败回滚第一件且不扣款") :
                        TEXT("拒付后没有残留碰撞、版本或余额变化"),!bApplied && bCostCalled != bFailShape &&
                        Remains.IsEmpty() && State->Planet().Structures().HomePieces.IsEmpty() && State->Planet().Structures().BuildRevision==Baseline &&
                        Bag->GetSnapshot().Revision==BagVersion && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+2)) return true;
                }
                // 测试星没有正式家园的授权。仅在查询预留时启用正式规则，验证暂存结束后仍会复查。
                const auto Reservations = Bag->Reservations;
                const auto Role = State->Planet().Role();
                Bag->Reservations.BindLambda([&]
                {
                    State->Planet().SiteRole = EGHPlanetRole::Home;
                    return FGHInventoryReservation{};
                });
                const auto Denied = Build(Quote, Id);
                Bag->Reservations = Reservations;
                const bool bChecked = State->Planet().Role() == EGHPlanetRole::Home;
                State->Planet().SiteRole = Role;
                TInlineComponentArray<UGHBuildingBox*> Remains;
                Scene->GetComponents(Remains);
                if (!TestTrue(TEXT("付款预留时失去建造权，不扣料且销毁已暂存碰撞"),
                    bChecked && Denied == EPlacement::Stale && !Id && Remains.IsEmpty() &&
                    State->Planet().Structures().Revision() == Baseline && Bag->GetSnapshot().Revision == BagVersion)) return true;
                if (Build(Quote,Id)!=EPlacement::Ready) Id=0;
            }
            if (!TestTrue(TEXT("实扣一根且立即有碰撞"),Id && State->Planet().Structures().HomePieces.Num()==1 &&
                State->Planet().Structures().HomePieces[0].Body.IsValid() && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+1)) return true;
            int32 Second = 0;
            TestTrue(TEXT("重放不能再扣一次"),Build(Quote,Second)!=EPlacement::Ready &&
                !Second && Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial+1);
            // 斜射线瞄准顶面。射向中心容易先命中侧面，使第二件恰与起伏地表相交。
            const auto FirstPose = State->Planet().Structures().HomePieces[0].Pose();
            const auto Top = FirstPose.TransformPosition(FVector(0.,0.,10.));
            Input.Eye = FirstPose.TransformPosition(FVector(-40.,0.,110.));
            Input.Aim = (Top-Input.Eye).GetSafeNormal();
            if (!TestTrue(TEXT("沿首件顶面添加第二件"),Walker->Construction()->PreviewStock(Input,Plan,Quote)==EPlacement::Ready &&
                Quote.TargetId == Id && Build(Quote,Second)==EPlacement::Ready && Second>Id &&
                Bag->GetSnapshot().StockCount(1,EGHShape::Cube)==Initial &&
                State->Planet().Structures().HomePieces[1].Pose().GetLocation().Equals(FirstPose.TransformPosition(FVector(0.,0.,20.)),.01)))
                return true;
            if (!FGHBuildingFireTest::Check(*this, State->Planet().Structures(), *Scene, *Walker)) return true;
            auto& Buildings = State->Planet().Structures();
            const auto& SceneParts = Buildings.HomePieces;
            const int32 InitialCount = SceneParts.Num();
            const int32 Floor = InitialCount - 2;
            Id = SceneParts[Floor].Id;
            const int32 BeforeHit = Buildings.Revision();
            auto Refinished = SceneParts[Floor];
            Refinished.Spec.Finish ^= 1;
            bool bPaymentAttempted = false;
            const auto RefinishResult = Buildings.CommitConstruction({.Updated = MakeArrayView(&Refinished, 1)},
                [&]{ bPaymentAttempted = true; return false; });
            if (!TestTrue(TEXT("同编号改饰面在扣费前拒绝，版本不变"),
                RefinishResult == EPlacement::Stale && !bPaymentAttempted && Buildings.Revision() == BeforeHit)) return true;
            if (!TestTrue(TEXT("只击伤上层，保留两件及其连接"),
                Buildings.HitModules(Floor + 1, SceneParts[Floor + 1].Pose().GetLocation(), 9, 0., [] { return true; }) == EPlacement::Ready &&
                Buildings.Revision() == BeforeHit + 1 && SceneParts[Floor + 1].Fixed() &&
                SceneParts[Floor + 1].ModuleDamage > 0 && !SceneParts[Floor].ModuleDamage)) return true;
            const int32 Damage = SceneParts[Floor + 1].ModuleDamage;
            // 挖填后的坡面也可能碰到上层。模拟整段地面移除，逐件清掉所有实际地锚。
            FStructureEdit LostGround;
            for (int32 I = Floor; I < InitialCount; ++I)
                if (SceneParts[I].Contacts) LostGround.Add(I,SceneParts[I]).Contacts = 0;
            const auto OldBody = State->Planet().Structures().HomePieces[Floor].Body;
            const int32 OldRevision = State->Planet().Structures().BuildRevision;
            for (bool bFailSpawn : {true, false})
            {
                TGuardValue<bool> SpawnFailure(State->Planet().Structures().bFailDebrisSpawn, bFailSpawn);
                bool bCostCalled = false;
                const bool bApplied = State->Planet().Structures().ResolveSupports(LostGround, {}, nullptr,
                    [&] { bCostCalled = true; return false; }) == GH::Building::EPlacement::Ready;
                TestTrue(bFailSpawn ? TEXT("残件创建失败不触发扣料") : TEXT("扣料失败销毁暂存残件"),
                    !bApplied && bCostCalled != bFailSpawn && State->Planet().Structures().BuildRevision == OldRevision &&
                    !Scene->FindDebris(Id) && State->Planet().Structures().HomePieces.Num() == InitialCount &&
                    State->Planet().Structures().HomePieces[Floor].Fixed() && State->Planet().Structures().HomePieces[Floor].Contacts &&
                    OldBody.IsValid() && State->Planet().Structures().HomePieces[Floor].Body == OldBody);
            }
            // 成功路径必须从实际地形施工触发，不能直接改地锚绕开脏块和支撑复核。
            const auto Dig = State->Planet().Terrain()->PlanBrush(FTerrainBrush(ETool::Dig, 5),
                State->Planet().Frame().ToLocal(FirstPose.GetLocation()), -Up, 0);
            if (!TestTrue(TEXT("挖空地基后复核支撑并移交两根方材"),
                !State->Planet().CommitBrush(Dig, [] { return true; }).IsEmpty() &&
                State->Planet().Structures().FootingsReady() && State->Planet().Structures().BuildRevision == OldRevision + 1)) return true;
            auto* Group = Scene->FindDebris(Id);
            if (!TestTrue(TEXT("形成一组双成员残件"), Group && Group->GetMembers().Num() == 2)) return true;
            if (!PrepareCollapse(*this, State->Planet())) return true;
            Visit->OldGroup = Group;
            auto* Body = CastChecked<UPrimitiveComponent>(Group->GetRootComponent());
            // 在挖坑底部上方恢复运动，避免额外的高处跌落把恢复测试变成撞击断裂测试。
            Group->AddActorWorldOffset(-Up * 150, false, nullptr, ETeleportType::TeleportPhysics);
            Body->SetPhysicsLinearVelocity(Up * 50);
            Body->SetPhysicsAngularVelocityInRadians(Up * .2);
            const auto Pose = Group->GetActorTransform();
            const auto Relative = Group->GetMembers()[1].Relative;
            const auto BuildRev = State->Planet().Structures().BuildRevision;
            const auto TerrainRev = State->Planet().TerrainRevision;
            const auto CRC = Scene->PlateauCRC();
            const auto Edits = Checks::EditDigest(*State->Planet().Terrain());
            // 在线存档不能中断当前模拟。另起无场景的星球组件，从天然地形和空结构恢复。
            TArray<uint8> Data;
            FMemoryWriter Writer(Data, true);
            if (!TestTrue(TEXT("存档期间保留现场碰撞和残件"), State->Planet().SerializeChanges(Writer) &&
                Group->IsActiveGroup() && Scene->IsReady())) return true;
            auto* Loaded = NewObject<UGHPlanetInstance>(State);
            Loaded->BuildingState = NewObject<UGHBuildingState>(State);
            Loaded->HomeTerrain = MakeShared<FHomeTerrain>(State->Planet().Terrain()->GeometrySnapshot(ESurfaceSource::Natural));
            FMemoryReader Reader(Data, true);
            if (!TestTrue(TEXT("运行中禁止覆盖现场"), !State->Planet().SerializeChanges(Reader) && Reader.Tell() == 0))
                return true;
            const auto* Tree = Checks::ReopenTree(*Loaded->Terrain());
            if (!TestTrue(TEXT("存档还原样本、树木、岩块、构件与运动"),
                Loaded->SerializeChanges(Reader) && Reader.AtEnd() && Loaded->Revision() == TerrainRev &&
                Loaded->Structures().Revision() == BuildRev && Loaded->Structures().Grid() &&
                Checks::EditDigest(*Loaded->Terrain()) == Edits && Tree && Loaded->Terrain()->TreeRemoved(Tree->Id) &&
                Loaded->Terrain()->Rocks().Num() == State->Planet().Terrain()->Rocks().Num() &&
                Loaded->Structures().Pieces().Num() == InitialCount && Loaded->Structures().Pieces()[Floor].Motion &&
                Loaded->Structures().Pieces()[Floor].Motion->Pose.Equals(Pose, .01) &&
                Loaded->Structures().Pieces()[Floor].Motion->Velocity.Equals(Up * 50, .01) &&
                Loaded->Structures().Pieces()[Floor + 1].ModuleDamage == Damage)) return true;
            TSet<FIntVector> EditedKeys, SavedPoints;
            for (const auto& Pair : Loaded->GroundChunks) EditedKeys.Add(Pair.Key);
            TArray<int32> SavedTrees;
            TArray<FIntVector> Replaced;
            Loaded->CollectTerrain(EditedKeys, {}, INDEX_NONE, Replaced, SavedPoints, SavedTrees);
            if (!TestTrue(TEXT("新连接可订阅全部存档差量"), Replaced.IsEmpty() && SavedTrees.Contains(Tree->Id) &&
                SavedPoints.Num() == State->Planet().Terrain()->GetChanges().Num())) return true;
            // 两个角色共享同一颗星的写入进度。角色强制离线保存也不应重写静止的现场。
            Loaded->SiteRole = EGHPlanetRole::Home;
            Loaded->MarkSaved();
            TestFalse(TEXT("重登或离星不重写未变的世界"), Loaded->NeedsSave(true));
            ++Loaded->TerrainRevision;
            TestTrue(TEXT("未提交时地形修订仍待保存"), Loaded->NeedsSave(false) && Loaded->NeedsSave(false));
            Loaded->MarkSaved();
            TestFalse(TEXT("同星第二人跳过已提交修订"), Loaded->NeedsSave(false));
            ++Loaded->Structures().BuildRevision;
            TestTrue(TEXT("建筑损伤立即保存"), Loaded->NeedsSave(false));
            Loaded->MarkSaved();
            Loaded->MarkChanged();
            TestTrue(TEXT("设施变化不需要地形修订"), Loaded->NeedsSave(false));
            Loaded->MarkSaved();
            Loaded->MarkMotion();
            TestTrue(TEXT("只移动时合并采样，离星时立即保存"), !Loaded->NeedsSave(false) && Loaded->NeedsSave(true));
            Loaded->NextMotionSave = 0.;
            TestTrue(TEXT("运动采样到期"), Loaded->NeedsSave(false));
            Loaded->MarkSaved();
            TestFalse(TEXT("已保存运动不重写"), Loaded->NeedsSave(true));
            // 在下一次物理积分前核对，避免帧长影响速度和姿态断言。
            Visit->Ready = State->Planet().OnGenerated.AddLambda(
                [this, State, Visit, Id, Pose, Relative, BuildRev, TerrainRev, CRC, Edits, Floor, Damage, Up]
            {
                auto* Reopened = State->Planet().Scene();
                auto* NewGroup = Reopened ? Reopened->FindDebris(Id) : nullptr;
                if (!TestTrue(TEXT("同一组恢复两名成员"), Reopened && Reopened->IsReady() &&
                    NewGroup && NewGroup->IsActiveGroup() && NewGroup->GetMembers().Num() == 2)) return;
                auto* NewBody = CastChecked<UPrimitiveComponent>(NewGroup->GetRootComponent());
                const auto& Parts = State->Planet().Structures().Pieces();
                Visit->bRestored = TestTrue(TEXT("保留地形基线、修改、损伤、版本、刚体、成员和运动"),
                    Parts.IsValidIndex(Floor + 1) && !Parts[Floor].ModuleDamage && Parts[Floor + 1].ModuleDamage == Damage &&
                    Checks::EditDigest(*State->Planet().Terrain()) == Edits &&
                    Reopened->PlateauCRC() == CRC && TerrainRev > 0 && State->Planet().TerrainRevision == TerrainRev &&
                    State->Planet().Structures().BuildRevision == BuildRev && NewBody->IsSimulatingPhysics() &&
                    NewGroup->GetActorTransform().Equals(Pose, .01) && NewGroup->GetMembers()[1].Relative.Equals(Relative) &&
                    NewBody->GetPhysicsLinearVelocity().Equals(Up * 50, .01) &&
                    NewBody->GetPhysicsAngularVelocityInRadians().Equals(Up * .2, .001));
            });
        }
        return true;
    };
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([RunVisit] { return RunVisit(true); }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Visit]
    {
        TestTrue(TEXT("缺库存早退已同时清理控制器和家园"), !Visit->FailedPlayer.IsValid() && !State->Planet().Scene());
        TestFalse(TEXT("关闭现场后站点停止服务"), AGHFieldStation::Ready(*State->GetWorld()));
        GEngine->ForceGarbageCollection(true);
        const auto& Home = State->Planet();
        const FVector Center = Home.Frame().ToWorld(Home.Terrain()->Landmarks().Plateau);
        Visit->Presence = NewObject<UGHRegionPresence>(State);
        Visit->Presence->RegisterComponent();
        Visit->Presence->Watch(FBox::BuildAABB(Center, FVector(50.)), UGHRegionPresence::FChanged::CreateLambda(
            [Visit](EGHRegionState Event) { Visit->Events.Add(Event); }));
        Visit->Start = FPlatformTime::Seconds();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([RunVisit] { return RunVisit(false); }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Visit, Restore, ConfirmLanding]
    {
        if (!State->Planet().Scene())
        {
            TestTrue(TEXT("关闭后旧残件已销毁"), !Visit->OldGroup.IsValid());
            Visit->Start = FPlatformTime::Seconds();
            State->Planet().Open();
            State->Planet().Close(); // 取消生成不得吞掉尚未移交的运动快照。
        }
        auto* Reopened = State->Planet().Open();
        if (Reopened && Reopened->IsLoading() && FPlatformTime::Seconds() - Visit->Start < 40) return false;
        State->Planet().OnGenerated.Remove(Visit->Ready);
        const TArray<EGHRegionState> Expected{EGHRegionState::Deactivated, EGHRegionState::Activated,
            EGHRegionState::Deactivated, EGHRegionState::Restored};
        TestTrue(TEXT("台地订阅只在进入、退出和恢复时各切换一次"),
            Visit->Presence.IsValid() && Visit->Presence->IsPresent() && Visit->Events == Expected);
        if (Visit->Presence.IsValid()) Visit->Presence->DestroyComponent();
        if (TestTrue(TEXT("重开家园就绪"), Reopened && Visit->bRestored && AGHFieldStation::Ready(*State->GetWorld()) &&
            Visit->Service.Get() == AGHFieldStation::StationAt(*State->GetWorld(), EGHStationSite::Service) &&
            Visit->Port.Get() == AGHFieldStation::StationAt(*State->GetWorld(), EGHStationSite::Port)))
        {
            if (!HasAnyErrors() && FParse::Param(FCommandLine::Get(), TEXT("GHKeepReopenedHome")))
            {
                Visit->Start = FPlatformTime::Seconds();
                UE_LOG(LogTemp, Display, TEXT("ServerReopen ready terrain=%d"), State->Planet().Revision());
                return true;
            }
            auto* Visitor = State->GetWorld()->SpawnActor<AGHInventoryPlayerController>();
            if (TestNotNull(TEXT("重开后加入控制器"), Visitor))
            {
                GH::Planet::CheckPassage(*this, *State);
                Visitor->FindComponentByClass<UGHInventoryComponent>()->RestorePlayer({});
                Visitor->FindComponentByClass<UGHPlayerSession>()->RestorePlayer({});
                auto* Walker = Reopened->Land(*Visitor);
                if (TestNotNull(TEXT("重开后新玩家可以降落"), Walker))
                {
                    auto* Bag = Visitor->FindComponentByClass<UGHInventoryComponent>();
                    if (TestNotNull(TEXT("重开后玩家库存存在"),Bag) && ConfirmLanding(*Reopened, *Visitor))
                        TestTrue(TEXT("服务端方材线面体建造"),GH::Building::VerifyStockBatch(*this,*State,*Walker,*Bag,
                            [&]
                            {
                                Walker->Hands().ServerEquip_Implementation(FGHActionEpoch(*Walker),
                                    uint8(GH::Pack::EEntry::Gun), GH::Pack::ItemCatalogVersion(), 1);
                                return Walker->HeldItem() == EGHHeldItem::BlockGun && !Walker->Construction()->NextBlockShot;
                            }));
                }
                State->Planet().Close();
                Visitor->Destroy();
            }
        }
        return Restore();
    }));
    if (FParse::Param(FCommandLine::Get(), TEXT("GHKeepReopenedHome")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Visit]
        {
            if (HasAnyErrors()) return true;
            auto& Home = State->Planet();
            auto* Scene = Home.Scene();
            // 隧道放在台地下方的实体内。持续保留笔刷邻域，不假定任意星球坐标已加载。
            const auto Probe = Checks::TunnelProbe(*Home.Terrain());
            const FVector Center = Home.Frame().ToWorld(FVector(Probe));
            const bool bLoaded = Scene && Scene->EnsureMovement(Center, Center, 900.);
            // 首份快照已发出但未确认时继续施工。旧快照和新挖的隧道都必须在降落前追平。
            for (auto It = State->GetWorld()->GetPlayerControllerIterator(); bLoaded && It; ++It)
            {
                auto* Player = It->Get();
                auto* Sync = Player ? Player->FindComponentByClass<UGHBuildingSync>() : nullptr;
                if (!Sync || !Sync->InFlight()) continue;
                const auto Plan = Home.Terrain()->PlanBrush(ETool::Tunnel, FVector(Probe) - FVector::ForwardVector * 2.,
                    FVector::ForwardVector, 0);
                if (!TestTrue(TEXT("追平期间开挖隧道"), Plan.Cut.Contains(Probe) &&
                    !Home.CommitBrush(Plan, [] { return true; }).IsEmpty() && Home.Terrain()->Density(Probe) > 0.)) return true;
                const auto& Parts = Home.Structures().Pieces();
                if (!TestTrue(TEXT("追平期间保留受损方块"), Parts.Num() == 2 && Parts[1].ModuleDamage > 0)) return true;
                UE_LOG(LogTemp, Display, TEXT("ServerReopen final rev=%d terrain=%d samples=%d surface=%08x rocks=%d damage=%d edits=%08x"),
                    Home.Structures().Revision(), Home.Revision(), Home.Terrain()->GetChanges().Num(),
                    Scene->PlateauCRC(), Scene->GetRocks().Num(), Parts[1].ModuleDamage, Checks::EditDigest(*Home.Terrain()));
                return true;
            }
            if (FPlatformTime::Seconds() - Visit->Start < 90.) return false;
            AddError(bLoaded ? TEXT("未观察到重连客户端的在途快照") : TEXT("隧道施工区未加载"));
            return true;
        }));
    }
    return true;
}
#endif
