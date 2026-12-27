#include "Inventory/GHItemCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Components/MeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHMeleeApproach.h"
#include "Tests/GHPoseReady.h"

namespace GH::ItemVariantTest
{
    using Pack::EEntry;
    constexpr EEntry Practice = EEntry(128);
    constexpr EEntry Helmet = EEntry(129);
    enum class EStep { Meet, Wear, Variant, Press, Swap, Second, Late, Cancel, Return,
        Camp, Approach, Strike, Drain, Replay, Guard, Lower, Riposte, Stale };

    struct FRun
    {
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        FAutomationTestBase& Test;
        PoseTests::FReadyPair Pair;
        MeleeTests::FApproach Approach;
        double Started = FPlatformTime::Seconds();
        EStep Step = EStep::Meet;
        int32 Pending = 0, First = 0, Second = 0, Version = 0, BagVersion = 0, HelmetIndex = INDEX_NONE;
        uint64 HelmetInstance = 0;
        int32 Wounded = 0;
        int32 GuardPress = 0;
        bool bDriver = false;

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("ItemVariant %s 操作端=%d 阶段=%d 请求=%d 受击后生命=%d 距离=%.1f"),
                Reason, bDriver, int32(Step), Pending, Wounded, Approach.Distance));
            return true;
        }

        bool Finish()
        {
            UE_LOG(LogTemp, Display, TEXT("NetworkItemVariant OK driver=%d entry=128 window=110-230 healed=4+6 version=%d"),
                bDriver, Version);
            return true;
        }

        static bool Blade(const AGHPlanetCharacter& Pawn, EEntry Entry)
        {
            const auto* Model = Pawn.FindComponentByTag<UMeshComponent>(TEXT("KnightSword"));
            const bool bPractice = Entry == Practice;
            return Pawn.Hands().HeldEntry() == uint8(Entry) && Pawn.HeldItem() == EGHHeldItem::Sword &&
                Model && Model->IsVisible() && Model->GetAttachSocketName() == TEXT("hand_r") &&
                Model->ComponentHasTag(bPractice ? TEXT("WeaponVisual_PracticeSword") : TEXT("WeaponVisual_KnightSword")) &&
                FMath::IsNearlyEqual(Model->GetRelativeScale3D().X, 1.32 * (bPractice ? .82 : 1.), .001);
        }

        static bool IsStrike(const FGHActionFrame& Frame)
        {
            return Frame.Motion == EGHMotion::Strike && Frame.bSword && Frame.WeaponEntry == uint8(Practice) &&
                Frame.Combo == 1 && Frame.BeginMs == 110 && Frame.EndMs == 230;
        }

        bool Strike(UGHJourney& Journey, EStep Next)
        {
            First = Journey.Send(EGHAction::Charge);
            Pending = Journey.Send(EGHAction::ReleaseCharge, First);
            if (!First || !Pending) return Fail(TEXT("练习剑轻击未发出"));
            Step = Next;
            return false;
        }

        // 观察端用不同工具确认已看到每次手持变化，避免依赖两条网络通道的到达顺序。
        bool Observe(AGHPlanetCharacter& Local, const AGHPlanetCharacter& Peer)
        {
            if (Step == EStep::Variant && Blade(Peer, Practice))
            {
                Local.Hands().EquipEntry(EEntry::Bow);
                Step = EStep::Swap;
            }
            else if (Step == EStep::Swap && Blade(Peer, EEntry::Sword))
            {
                Local.Hands().EquipEntry(EEntry::Fill);
                Step = EStep::Return;
            }
            else if (Step == EStep::Return && Blade(Peer, Practice))
            {
                Local.Hands().EquipEntry(EEntry::Tunnel);
                Step = EStep::Strike;
            }
            else if (Step == EStep::Strike && IsStrike(Peer.Actions().AuthorityFrame()) && Peer.Health() < 100)
            {
                // 操作端等到旁观者看到实际受伤后才出第二刀，防止生命复制合并两次变化。
                Wounded = Peer.Health();
                Local.Hands().EquipEntry(EEntry::Empty);
                Step = EStep::Drain;
            }
            else if (Step == EStep::Drain && Peer.Health() == Wounded + 4 &&
                Peer.Actions().AuthorityFrame().Motion == EGHMotion::Guard) Step = EStep::Riposte;
            else if (Step == EStep::Riposte && Peer.Health() == Wounded + 10 &&
                IsStrike(Peer.Actions().AuthorityFrame())) return Finish();
            return false;
        }

        bool Tick()
        {
            if (FPlatformTime::Seconds() - Started > 60.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Journey = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Game || !Local || !Journey || !Bag || !Local->GetPlayerState() || World->GetNetMode() != NM_Client ||
                !Game->Catalogs().ItemVersion() || !Bag->GetSnapshot().Revision) return false;
            AGHPlanetCharacter* Peer = nullptr;
            for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                if (Other->GetLocalRole() == ROLE_SimulatedProxy && Other->GetPlayerState()) { Peer = Other; break; }
            if (!Peer) return false;
            const auto& Layout = Bag->GetSnapshot().Layout;
            if (Step == EStep::Meet)
            {
                Version = Pack::ItemCatalogVersion();
                if (Version != Game->Catalogs().ItemVersion() || !Layout.Has(Practice) || !Layout.Has(Helmet))
                    return Fail(TEXT("目录版本或初始物品不一致"));
                bDriver = Local->GetPlayerState()->GetPlayerId() < Peer->GetPlayerState()->GetPlayerId();
                if (!Local->GetCharacterMovement()->IsMovingOnGround() || !Pair.Ready(*Local, *Peer, bDriver)) return false;
                BagVersion = Layout.Version;
                if (!bDriver) { Step = EStep::Variant; return false; }
                HelmetIndex = Layout.Slots.IndexOfByPredicate([](const auto& Cell) { return Cell.Item() == Helmet; });
                if (!Layout.IsBagSlot(HelmetIndex)) return Fail(TEXT("头盔不在普通背包"));
                HelmetInstance = Layout.Slots[HelmetIndex].InstanceId;
                // 同一版本先投错槽再投正确槽，只有拒绝未改变状态时第二个请求才能成功。
                Bag->ServerMove(HelmetIndex, Pack::WearSlot(EEntry::Armor), 1, BagVersion);
                Bag->ServerMove(HelmetIndex, Pack::WearSlot(EEntry::Helmet), 1, BagVersion);
                Step = EStep::Wear;
                return false;
            }
            if (!bDriver)
            {
                if (Layout.Version != BagVersion) return Fail(TEXT("旁观者背包被修改"));
                return Observe(*Local, *Peer);
            }

            const auto& Reply = Journey->Last();
            if (Reply.Id < Pending) return false;
            const auto* Camp = Journey->State().Camp.Get();
            const auto* Beast = IsValid(Camp) ? Camp->Beast.Get() : nullptr;
            auto& Moves = Local->Actions();
            if (Step >= EStep::Strike && Step <= EStep::Riposte &&
                (!IsValid(Beast) || Beast->Encounter() != 1 || Beast->Counterattacks() > 2 || Peer->Health() != 100))
                return Fail(TEXT("训练兽换代、额外反击或旁观者受伤"));
            if ((Step == EStep::Strike || Step == EStep::Drain || Step == EStep::Riposte) &&
                (Reply.Result != EGHResult::Success || !IsStrike(Reply.Motion) || Reply.Motion.OriginPress != First))
                return Fail(TEXT("实际出手身份或窗口错误"));
            switch (Step)
            {
            case EStep::Wear:
                if (Layout.Version == BagVersion || Peer->HeldItem() != EGHHeldItem::Empty) return false;
                if (Layout.Version != BagVersion + 1 || !HelmetInstance ||
                    Layout.Slots[Pack::Cells].InstanceId != HelmetInstance || Layout.Slots[HelmetIndex].Item() != EEntry::Helmet)
                    return Fail(TEXT("错误槽位被接受或替换丢失实例"));
                Local->Hands().EquipEntry(Practice);
                Step = EStep::Variant;
                break;
            case EStep::Variant:
                if (Peer->HeldItem() != EGHHeldItem::Bow || !Blade(*Local, Practice)) return false;
                Pending = First = Journey->Send(EGHAction::Charge);
                Step = EStep::Press;
                break;
            case EStep::Press:
                if (!First || Reply.Motion.PressId != First) return Fail(TEXT("练习剑按压未建立"));
                Local->Hands().EquipEntry(EEntry::Sword);
                Step = EStep::Swap;
                break;
            case EStep::Swap:
                if (Peer->HeldItem() != EGHHeldItem::Shovel || !Blade(*Local, EEntry::Sword)) return false;
                Pending = Second = Journey->Send(EGHAction::Charge);
                Step = EStep::Second;
                break;
            case EStep::Second:
                if (!Second || Reply.Motion.PressId != Second) return Fail(TEXT("换剑未取消旧按压"));
                Pending = Journey->Send(EGHAction::ReleaseCharge, First);
                Step = EStep::Late;
                break;
            case EStep::Late:
                if (Reply.Result != EGHResult::NotReady || Reply.Motion.PressId != Second || Reply.Motion.OriginPress)
                    return Fail(TEXT("迟到松键干扰了新剑"));
                Pending = Journey->Send(EGHAction::CancelCharge, Second);
                Step = EStep::Cancel;
                break;
            case EStep::Cancel:
                if (Reply.Result != EGHResult::Success || Reply.Motion.PressId) return Fail(TEXT("取消新剑按压失败"));
                Local->Hands().EquipEntry(Practice);
                Step = EStep::Return;
                break;
            case EStep::Return:
                if (Peer->HeldItem() != EGHHeldItem::Drill || !Blade(*Local, Practice)) return false;
                Pending = Journey->Send(EGHAction::Open);
                Step = EStep::Camp;
                break;
            case EStep::Camp:
                if (Reply.Result != EGHResult::Success) return Fail(TEXT("打开营地失败"));
                if (!IsValid(Camp) || Journey->State().Revision < Reply.Revision) return false;
                Pending = Journey->Send(EGHAction::Hunt);
                Step = EStep::Approach;
                break;
            case EStep::Approach:
                if (Reply.Result != EGHResult::Success) return Fail(TEXT("召唤训练兽失败"));
                if (!IsValid(Beast) || !Approach.Ready(*Local, *Beast)) return false;
                if (Local->Health() != 100 || Beast->Health() != 120) return Fail(TEXT("开战生命不符"));
                return Strike(*Journey, EStep::Strike);
            case EStep::Strike:
                if (Beast->Counterattacks() != 1 || Beast->Health() != 100 || Local->Health() == 100 ||
                    Peer->HeldItem() != EGHHeldItem::Empty) return false;
                Wounded = Local->Health();
                if (Wounded != 100 - (Local->Hands().HasArmor() ? 10 : 12)) return Fail(TEXT("首次反击伤害错误"));
                return Strike(*Journey, EStep::Drain);
            case EStep::Drain:
                if (Beast->Health() != 80 || Local->Health() != Wounded + 4) return false;
                // 趁仍缺血重放第二刀，避免满血封顶掩盖重复吸血。
                Journey->ServerAct(Journey->LastRequest());
                Step = EStep::Replay;
                break;
            case EStep::Replay:
                if (!Reply.bReplay) return false;
                if (Reply.Result != EGHResult::Success || Beast->Health() != 80 || Local->Health() != Wounded + 4)
                    return Fail(TEXT("重放改变吸血结果"));
                // 收招期允许排队举剑。
                GuardPress = Journey->BeginSwordGuard(*Local);
                Step = EStep::Guard;
                break;
            case EStep::Guard:
                if (Moves.AuthorityFrame().Motion != EGHMotion::Guard) return false;
                if (Moves.AuthorityFrame().ParryMs != 4000) return Fail(TEXT("未启用本场专用招架窗"));
                if (Beast->Counterattacks() != 2) return false;
                Journey->EndSwordGuard(*Local, GuardPress, Moves.Life(), Local->Hands().HeldEntry());
                Step = EStep::Lower;
                break;
            case EStep::Lower:
                if (Moves.AuthorityFrame().Motion != EGHMotion::Idle) return false;
                if (Local->Health() != Wounded + 4 || Beast->Health() != 80)
                    return Fail(TEXT("重放或持剑招架改变生命"));
                return Strike(*Journey, EStep::Riposte);
            case EStep::Riposte:
            {
                if (Beast->Health() != 50 || Local->Health() != Wounded + 10) return false;
                auto Stale = Journey->LastRequest();
                Stale.Action = EGHAction::Charge;
                Stale.Motion.ChargeId = 0;
                Stale.Motion.PressEntry = uint8(EEntry::Sword);
                Pending = ++Stale.Id;
                Journey->ServerAct(Stale);
                Step = EStep::Stale;
                break;
            }
            case EStep::Stale:
                if (Reply.Result != EGHResult::Stale || Reply.Motion.PressId || Reply.Motion.QueuedId)
                    return Fail(TEXT("旧剑按压被用于新剑"));
                return Finish();
            default: return Fail(TEXT("未知阶段"));
            }
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHItemVariantNetworkTest, "GalaxyHaven.Network.ItemVariant",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHItemVariantNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::ItemVariantTest::FRun>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
