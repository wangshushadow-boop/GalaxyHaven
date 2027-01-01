#include "Combat/GHMeleeContact.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHAbilities.h"
#include "AbilitySystemComponent.h"
#include "Combat/GHTrainingBeast.h"
#include "Combat/GHWeaponProfiles.h"
#include "Components/BoxComponent.h"
#include "Data/GHItemRows.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Players/GHPlayerSession.h"
#include "Misc/AutomationTest.h"
#include "Tests/GHPlanetTestStage.h"
#include "Tests/GHCombatTargetProbe.h"
#include "Combat/GHArrow.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHWildBeast.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMeleeContactTest, "GalaxyHaven.Server.MeleeContact",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHMeleeContactTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
        {
            World = Context.World();
            break;
        }
    if (!TestNotNull(TEXT("需要专用服世界"), World)) return false;

    using namespace GH::Melee;
    using GH::Pack::EEntry;
    using R = EGHMissReason;
    FWeaponProfiles Profiles;
    const auto MakeRow = [](const TCHAR* Key, const TCHAR* Reach, const TCHAR* Angle, const TCHAR* Offset)
    {
        FGHWeaponRow Row;
        Row.Key = Key;
        Row.ReachCm = Reach;
        Row.HalfAngleDeg = Angle;
        Row.OffsetMs = Offset;
        return Row;
    };
    const auto Build = [&](TArray<FGHWeaponRow> Rows) { return BuildWeaponProfiles(Rows, Profiles); };
    const auto Short = MakeRow(TEXT("Short"), TEXT("30"), TEXT("5"), TEXT("-80"));
    const auto Long = MakeRow(TEXT("Long"), TEXT("280"), TEXT("85"), TEXT("130"));
    const auto Standard = MakeRow(TEXT("Standard"), TEXT("Melee.SwordReachCm"), TEXT("Melee.SwordHalfAngleDeg"),
        TEXT("Melee.SwordOffsetMs"));
    if (!TestTrue(TEXT("攻击几何和接触偏移接受边界值及对应调参键"),
        Build({Short, Long, Standard}).IsEmpty()))
        return false;
    const int32 Version = Profiles.Version;
    for (const auto& Invalid : {Short,
        MakeRow(TEXT("Other"), TEXT("Melee.FistReachCm"), TEXT("55"), TEXT("10")),
        MakeRow(TEXT("Other"), TEXT("281"), TEXT("55"), TEXT("10")),
        MakeRow(TEXT("Other"), TEXT("160"), TEXT("-1"), TEXT("10")),
        MakeRow(TEXT("Other"), TEXT("160"), TEXT("55"), TEXT("0.5")),
        MakeRow(TEXT("Other"), TEXT("160"), TEXT("55"), TEXT("131")),
        MakeRow(TEXT("Other"), TEXT("160"), TEXT("55"), TEXT("")),
        MakeRow(TEXT("Other"), TEXT("160"), TEXT("55"), TEXT("5ms"))})
    {
        TestTrue(TEXT("重复、越界和错误参数绑定不覆盖有效攻击表"),
            !Build({Short, Invalid}).IsEmpty() &&
            Profiles.Version == Version && Profiles.Rows.Num() == 3);
    }
    FGHMeleeRules Fist, Sword;
    if (!TestTrue(TEXT("默认拳剑读取配置，未登记的攻击不可用"),
        Fist.Read(World, EEntry::Empty) && Sword.Read(World, EEntry::Sword) &&
        !HasWeaponProfile(TEXT("UnknownProfile")) && Sword.Shape.HalfAngleDeg == 55. &&
        Sword.Window(0, 1) == FIntPoint(90, 145))) return false;
    TestTrue(TEXT("五种接触窗口和三档打断资格"),
        Fist.Window(0, 1) == FIntPoint(90, 145) && Fist.Window(0, 2) == Fist.Window(0, 1) &&
        Fist.Window(0, 3) == FIntPoint(115, 170) && Fist.Window(1, 0) == FIntPoint(135, 210) &&
        Fist.Window(2, 0) == FIntPoint(170, 250) && Fist.Window(3, 0) == FIntPoint(200, 300) &&
        !Fist.Control(0, 1).bInterrupt && Fist.Control(0, 3).bInterrupt && !Fist.Control(1, 0).bInterrupt &&
        Fist.Control(2, 0).bInterrupt && Fist.Control(3, 0).bInterrupt);

    const auto Coordinates = GH::Planet::FrameFor(World);
    for (const FVector& Up : {FVector::UpVector, FVector::ForwardVector, -FVector::UpVector})
    {
        const FVector Center = Coordinates.ToWorld(Up * 300.);
        TestTrue(TEXT("当前星球的重力和战斗方向相反"), Coordinates.GravityAt(Center).Equals(-Up) &&
            Coordinates.UpAt(Center).Equals(Up) && Coordinates.ToLocal(Center).Equals(Up * 300.));
        const FVector Dir = FVector::RightVector;
        const auto Check = [&](const FGHMeleeShape& Shape, double Distance, double Height, double Angle)
        {
            const FVector Target = Center + Up * Height + Dir.RotateAngleAxis(Angle, Up) * Distance;
            return Probe(Shape, Center, Up, Dir, Target, Shape.WildRadiusCm);
        };
        TestTrue(TEXT("相对球面高度、角度、距离的边界与外侧"),
            Check(Fist.Shape, 170., 100., 0.).Reason == R::None &&
            Check(Fist.Shape, 171., 99., 0.).Reason == R::Range &&
            Check(Fist.Shape, 169., -101., 0.).Reason == R::Height &&
            Check(Fist.Shape, 169., 99., 38.).Reason == R::None &&
            Check(Fist.Shape, 169., 99., -39.).Reason == R::Angle &&
            Check(Fist.Shape, 169., 99., 180.).Reason == R::Angle);
        const auto Edge = Check(Sword.Shape, 230., 0., 0.);
        TestTrue(TEXT("回看保留出手形状、贴身角度和完整碰撞半径"),
            Edge.Sector.Equals(FVector(185.,55.,45.)) && Check(Sword.Shape, 10., 0., 90.).Sector.Equals(FVector(185.,100.,45.)));
        TestTrue(TEXT("剑贴身覆盖两侧，背后、远侧和过高的目标仍在范围外"),
            Check(Sword.Shape, 85., 0., 90.).Reason == R::None &&
            Check(Sword.Shape, 85., 0., -90.).Reason == R::None &&
            Check(Sword.Shape, 85., 0., 180.).Reason == R::Angle &&
            Check(Sword.Shape, 170., 0., 70.).Reason == R::Angle &&
            Check(Sword.Shape, 85., 101., 0.).Reason == R::Height);
        TestTrue(TEXT("剑身更长，半径只计算一次，重叠和无效方向分别处理"),
            Edge.Reason == R::None && Edge.Point.Equals(Center + Dir * 185.) && Edge.Normal.Equals(-Dir) &&
            Check(Sword.Shape, 231., 0., 0.).Reason == R::Range &&
            Check(Sword.Shape, 0., 0., 0.).Normal.Equals(-Dir) &&
            Probe(Fist.Shape, Center, Up, FVector::ZeroVector, Center, 45.).Reason == R::Invalid);
    }

    // 固定服务器时钟，模拟真实角色和兽在两次组件更新间移动。双方都走 Press / Release。
    return GH::PlanetTests::OnStage(*this, *World, [this, World](AGHHomeScene*, FVector Origin)
    {
        const FVector NearPoint = Origin + FVector(160., 0., 0.);
        auto* First = World->SpawnActor<APlayerController>();
        auto* Second = World->SpawnActor<APlayerController>();
        auto* Left = World->SpawnActor<AGHExplorerCharacter>(Origin, FRotator::ZeroRotator);
        auto* Right = World->SpawnActor<AGHExplorerCharacter>(Origin + FVector(320., 0., 0.), FRotator(0., 180., 0.));
        auto* Beast = World->SpawnActor<AGHWildBeast>(NearPoint, FRotator::ZeroRotator);
        auto* Stage = World->SpawnActor<AActor>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Beast)) Beast->Destroy();
            if (IsValid(Left)) Left->Destroy();
            if (IsValid(Right)) Right->Destroy();
            if (IsValid(First)) First->Destroy();
            if (IsValid(Second)) Second->Destroy();
            if (IsValid(Stage)) Stage->Destroy();
        };
        if (!TestTrue(TEXT("创建两端与野怪"), First && Second && Left && Right && Beast && Stage)) return false;
        auto* Session = NewObject<UGHPlayerSession>(First);
        Session->RegisterComponent();
        Session->RestorePlayer({});
        auto* PeerSession = NewObject<UGHPlayerSession>(Second);
        PeerSession->RegisterComponent();
        PeerSession->RestorePlayer({});
        First->Possess(Left);
        Second->Possess(Right);
        First->SetControlRotation(FRotator::ZeroRotator);
        Second->SetControlRotation(FRotator(0., 180., 0.));
        auto& Moves = Left->Actions();
        auto& Peer = Right->Actions();
        First->SetControlRotation(FRotator(0.,180.,0.));
        TestTrue(TEXT("自由视角反向观察，空手仍往身体正前方出拳"),
            GH::Melee::Facing(*Left,FVector::UpVector).Equals(FVector::ForwardVector));
        Left->SetAiming(true);
        TestTrue(TEXT("索敌后跟随同步的目标朝向"),
            GH::Melee::Facing(*Left,FVector::UpVector).Equals(-FVector::ForwardVector));
        Left->SetAiming(false);
        First->SetControlRotation(FRotator::ZeroRotator);
        // 空挥不能在松键时偷换目标，即使一只存活的兽就在面前，也不安排伤害检测。
        TestTrue(TEXT("空挥不能补选身前野怪"), Moves.Press(30, nullptr) &&
            !Moves.Release(30, Beast->Encounter(), Beast) && Moves.HeldMs() < 0);
        TestTrue(TEXT("目标丢失不能被降为正常空挥"), Moves.Press(31, Beast) &&
            !Moves.Release(31, 0, nullptr) && Moves.HeldMs() < 0);
        TestTrue(TEXT("空挥发布首击且不产生接触事件"), Moves.Press(32, nullptr) &&
            Moves.Release(32, 0, nullptr) && !Moves.Release(32, 0, nullptr) && Moves.View().ActiveCombo() == 1 &&
            !Moves.Active.Instance && !Moves.IsComponentTickEnabled() && !Moves.ImpactSequence && Beast->Health() == 80);
        Moves.Clear();
        const int64 Time = Moves.Now();
        const auto Start = [&](UGHActions& Action, int32 Id)
        {
            Action.Clear();
            return Action.Press(Id, Beast) && Action.Release(Id, Beast->Encounter(), Beast);
        };
        if (!TestTrue(TEXT("松键只起招，重复松键不重开"),
            Start(Moves, 1) && Beast->Health() == 80 && !Moves.Release(1, Beast->Encounter(), Beast) &&
            Moves.Active.Instance && Moves.IsComponentTickEnabled())) return false;
        const int32 Instance = Moves.Active.Instance;
        Moves.AdvanceMelee(Time + 90);
        TestTrue(TEXT("左端无交集，下一次按压修改序号而不吞旧招"),
            Beast->Health() == 80 && Moves.Press(2, Beast) && Moves.Authoritative.Serial != Instance &&
            Moves.Authoritative.Instance == Instance && Moves.CancelPress(2) && Moves.IsComponentTickEnabled());
        Moves.AdvanceMelee(Time + 91);
        Moves.AdvanceMelee(Time + 145);
        TestTrue(TEXT("第一有效毫秒命中一次后停止轮询"),
            Beast->Health() == 60 && Moves.ImpactSequence == 1 && !Moves.Active.Instance && !Moves.IsComponentTickEnabled());

        if (!TestTrue(TEXT("准备窗口内遮挡"), Start(Moves, 3))) return false;
        auto* Wall = NewObject<UBoxComponent>(Stage);
        Wall->InitBoxExtent(FVector(10., 80., 100.));
        Wall->SetWorldLocation(Origin + FVector(80., 0., 0.));
        Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Wall->SetCollisionResponseToAllChannels(ECR_Block);
        Wall->RegisterComponent();
        Moves.AdvanceMelee(Time + 101);
        TestTrue(TEXT("遮挡不消耗窗口"), Moves.Active.Instance && Beast->Health() == 60);
        Wall->DestroyComponent();
        Moves.AdvanceMelee(Time + 120);
        TestTrue(TEXT("窗口内移除遮挡后命中"), !Moves.Active.Instance && Beast->Health() == 40);

        if (!TestTrue(TEXT("准备前摇后撤"), Start(Moves, 4))) return false;
        Beast->SetActorLocation(Origin + FVector(210., 0., 0.));
        Moves.AdvanceMelee(Time + 145);
        Beast->SetActorLocation(NearPoint);
        Moves.AdvanceMelee(Time + 220);
        TestTrue(TEXT("窗口已闭，退避后重进不补伤"), !Moves.Active.Instance &&
            Moves.ImpactSequence == 3 && Beast->Health() == 40);
        if (!TestTrue(TEXT("准备失效攻击"), Start(Moves, 5))) return false;
        ++Moves.Active.Encounter;
        Moves.AdvanceMelee(Time + 160);
        TestTrue(TEXT("目标代次不符不补伤"), !Moves.Active.Instance && Beast->Health() == 40);
        if (!TestTrue(TEXT("准备左端打断"), Start(Moves, 6))) return false;
        Moves.AdvanceMelee(Time + 90, true);
        TestTrue(TEXT("恰在左端打断无交集"), !Moves.Active.Instance && Beast->Health() == 40);

        if (!TestTrue(TEXT("准备整窗跨帧"), Start(Moves, 7))) return false;
        Moves.AdvanceMelee(Time + 89);
        Moves.AdvanceMelee(Time + 500);
        TestTrue(TEXT("低帧跨过整个动作仍命中一次"), !Moves.Active.Instance && Beast->Health() == 20);
        if (!TestTrue(TEXT("两人抢最后一击"), Start(Moves, 8) && Start(Peer, 1))) return false;
        Moves.AdvanceMelee(Time + 100);
        Peer.AdvanceMelee(Time + 100);
        TestTrue(TEXT("先到者击败，后到者取消，生命不溢出"),
            Beast->Health() == 0 && Beast->Phase() == EGHWildPhase::Down &&
            !Moves.Active.Instance && !Peer.Active.Instance && Moves.ImpactSequence == 7 && Peer.ImpactSequence == 1);
        // 旧剑击在生效前换装不能借用拳击或新武器的判定，也不能留下迟到的命中。
        auto* Training = World->SpawnActor<AGHTrainingBeast>(NearPoint, FRotator::ZeroRotator);
        if (!TestNotNull(TEXT("准备换装和重入夹具"), Training)) return false;
        auto* Practice = World->SpawnActor<AGHFieldStation>();
        ON_SCOPE_EXIT
        {
            if (IsValid(Training)) Training->Destroy();
            if (IsValid(Practice)) Practice->Destroy();
        };
        if (!TestNotNull(TEXT("训练目标所属营地"), Practice)) return false;
        Practice->Beast = Training;
        Session->EnterCamp(*Practice);
        auto* Bag = NewObject<UGHInventoryComponent>(First);
        Bag->RegisterComponent();
        Bag->RestorePlayer({});
        const int32 InventoryRevision = Bag->GetSnapshot().Revision;
        Moves.Clear();
        First->SetControlRotation(FRotator(0.,180.,0.));
        if (!TestTrue(TEXT("真实背包已装剑"), Left->Hands().SetHeldEntry(EEntry::Sword) &&
            Moves.Press(9, Training) && Moves.Release(9, Training->Encounter(), Training) &&
            Moves.AuthorityFrame().bSword && Moves.AuthorityFrame().StrikeDirection.Equals(Left->GetActorForwardVector())))
            return false;
        Moves.SetSwordGuard(true, Moves.Life());
        if (!TestTrue(TEXT("缓存格挡不打断本刀，换装清除缓存"), Moves.Active.Instance &&
            Moves.AuthorityFrame().bGuardQueued && Left->Hands().SetHeldEntry(EEntry::Empty) &&
            !Moves.AuthorityFrame().bGuardQueued && !Moves.IsComponentTickEnabled())) return false;
        First->SetControlRotation(FRotator::ZeroRotator);
        Moves.AdvanceMelee(Time + 200);
        TestTrue(TEXT("武器变化废弃原攻击且不改变背包"), Training->Health() == 120 &&
            !Moves.Active.Instance && Moves.ImpactSequence == 8 && Bag->GetSnapshot().Revision == InventoryRevision);

        Session->Journal.Camp = nullptr;
        // 没有预选目标的剑击也要扫描至接触窗结束，完整收招时才消费右键。
        for (const bool bHeavy : {false, true})
        {
            Moves.Clear();
            auto& Blade = Moves.Authoritative;
            if (!TestTrue(TEXT("准备持剑空挥"), Left->Hands().SetHeldEntry(EEntry::Sword) &&
                Moves.Press(60,nullptr))) return false;
            if (bHeavy) Blade.PressedMs = Time - 310;
            if (!TestTrue(TEXT("空挥出刀"), Moves.Release(60,0,nullptr) &&
                Blade.Motion == (bHeavy ? EGHMotion::Heavy : EGHMotion::Strike))) return false;
            const int32 Attack = Blade.Instance;
            const int64 Parry = Moves.NextSwordParryMs;
            Moves.SetSwordGuard(true, Moves.Life());
            TestTrue(TEXT("攻击中只缓存格挡，不提前招架"), Blade.bGuardQueued && Blade.Instance == Attack &&
                Moves.NextSwordParryMs == Parry && Moves.IsComponentTickEnabled());
            Moves.SetSwordGuard(false, Moves.Life());
            TestTrue(TEXT("提前松开取消格挡，保留挥剑检测"), !Moves.View().bHasBuffer && Blade.Instance == Attack &&
                Moves.Active.Instance == Attack && Moves.IsComponentTickEnabled());
            Moves.SetSwordGuard(true, Moves.Life());
            Blade.StartedMs = Time - Blade.DurationMs + 1;
            Moves.TickMelee();
            TestTrue(TEXT("收招前一毫秒仍为原攻击"), Blade.bGuardQueued && Blade.Instance == Attack);
            --Blade.StartedMs;
            Moves.TickMelee();
            TestTrue(TEXT("收招立即格挡，举剑时才开始计时"), Blade.Motion == EGHMotion::Guard &&
                Blade.bSword && Blade.StartedMs == Time && !Moves.View().bHasBuffer && !Moves.IsComponentTickEnabled());
            Moves.SetSwordGuard(false, Moves.Life());
            TestTrue(TEXT("松键结束格挡"), Moves.Current() == EGHMotion::Idle);
            if (!TestTrue(TEXT("再次攻击并缓存下一刀"), Moves.Press(61,nullptr) && Moves.Release(61,0,nullptr) &&
                Moves.Press(62,nullptr) && Moves.Release(62,0,nullptr) && Blade.QueuedId == 62)) return false;
            Moves.SetSwordGuard(true, Moves.Life());
            TestTrue(TEXT("格挡优先于未出手的连击"), Blade.bGuardQueued && !Blade.QueuedId && !Moves.Press(63,nullptr));
            Moves.InterruptForEvade();
            TestTrue(TEXT("闪避清除等待中的格挡"), Moves.Current() == EGHMotion::Idle &&
                !Moves.View().bHasBuffer && !Moves.IsComponentTickEnabled());
            Left->Hands().SetHeldEntry(EEntry::Empty);
        }

        for (const int32 Gap : {779,780,5000})
        {
            Moves.Clear();
            if (!TestTrue(TEXT("空挥重击首刀按下"), Left->Hands().SetHeldEntry(EEntry::Sword) &&
                Moves.Press(50,nullptr))) return false;
            auto& Blade = Moves.Authoritative;
            Blade.PressedMs = Time - 310;
            if (!TestTrue(TEXT("空挥重击首刀松开"), Moves.Release(50,0,nullptr) && Blade.Combo == 1)) return false;
            Blade.StartedMs = Time - Gap;
            if (!TestTrue(TEXT("接招按下"), Moves.Press(51,nullptr))) return false;
            Blade.PressedMs = Blade.StartedMs + 200;
            const uint8 Step = Gap < Blade.ComboCloseMs ? 2 : 1;
            TestTrue(TEXT("松手过窗回到重击首刀，蓄力预览和实际出招一致"),
                Moves.View().Frame.Combo == Step && Moves.Release(51,0,nullptr) &&
                Blade.Motion == EGHMotion::Heavy && Blade.Combo == Step && !Moves.Release(51,0,nullptr));
            Moves.Clear();
            Left->Hands().SetHeldEntry(EEntry::Empty);
        }

        if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        {
            Session->EnterCamp(*Practice);
            ON_SCOPE_EXIT { Session->Journal.Camp = nullptr; };
            constexpr uint8 Variant = 128;
            auto& Hands = Left->Hands();
            Moves.Clear();
            if (!TestTrue(TEXT("原剑按压后切换同类变体"), Hands.SetHeldEntry(EEntry::Sword) &&
                Moves.Press(40, Training) && Hands.SetHeldEntry(EEntry(Variant)) &&
                Hands.HeldItem() == EGHHeldItem::Sword && Hands.HeldEntry() == Variant &&
                !Moves.AuthorityFrame().PressId)) return false;
            TestTrue(TEXT("头盔不能占用手持位"), !Hands.SetHeldEntry(EEntry::Helmet) &&
                Hands.HeldEntry() == Variant && Bag->GetSnapshot().Revision == InventoryRevision);
            if (!TestTrue(TEXT("旧剑松键不能消耗新按压"), Moves.Press(41, Training) &&
                !Moves.Release(40, Training->Encounter(), Training) && Moves.AuthorityFrame().PressId == 41 &&
                Moves.Release(41, Training->Encounter(), Training))) return false;
            const auto& Frame = Moves.AuthorityFrame();
            TestTrue(TEXT("变体轻击按配置锁定攻击身份、形状和窗口"), Frame.WeaponEntry == Variant &&
                Frame.Combo == 1 && Frame.BeginMs == 110 && Frame.EndMs == 230 &&
                Moves.Active.Shape.ReachCm == 150. && Moves.Active.Shape.HalfAngleDeg == 40.);
            // 权威侧强制换装，模拟两次接触更新之间又切回同一把剑。
            if (!TestTrue(TEXT("变体前摇时切回原剑再换回变体"), Hands.SetHeldEntry(EEntry::Sword) &&
                Hands.SetHeldEntry(EEntry(Variant)))) return false;
            Moves.AdvanceMelee(Time + 150);
            TestTrue(TEXT("同类换装使旧攻击失效且不重写快照"), Training->Health() == 120 &&
                !Moves.Active.Instance && Moves.ImpactSequence == 9 && Frame.WeaponEntry == Variant && Frame.BeginMs == 110);
            Moves.Authoritative.StartedMs = Time - 470;
            TestTrue(TEXT("新剑不沿用旧剑连段和窗口"), Hands.SetHeldEntry(EEntry::Sword) && Moves.Press(42, nullptr) &&
                Moves.Release(42, 0, nullptr) && Frame.Combo == 1 && Frame.BeginMs == 90 &&
                Frame.WeaponEntry == uint8(EEntry::Sword));
            Moves.Clear();
            Hands.SetHeldEntry(EEntry::Empty);
        }

        // 正式剑防走普通反击，不依赖练习报告。只移动动作起点，世界时钟保持不变。
        auto* System = Left->GetAbilitySystemComponent();
        FGameplayEffectQuery Riposte;
        Riposte.EffectDefinition = UGHRiposte::StaticClass();
        const auto Counter = [&](const AGHBeast& Attacker, int32 Age)
        {
            Moves.Clear();
            Moves.NextSwordParryMs = Time;
            Moves.SetSwordGuard(true, Moves.Life());
            Moves.Authoritative.StartedMs = Time - Age;
            Left->ReceiveCounterattack(Attacker, Attacker.CounterInput());
            Moves.SetSwordGuard(false, Moves.Life());
        };
        if (!TestTrue(TEXT("正式剑防准备"), Left->Hands().SetHeldEntry(EEntry::Sword))) return false;
        const int32 Energy = Left->Stamina();
        Counter(*Training, 100);
        TestTrue(TEXT("第100毫秒为格挡，无反击机会"), System->GetActiveEffects(Riposte).IsEmpty() &&
            Left->Stamina() == Energy - 10 && Left->Health() < 100);
        const int32 Wounded = Left->Health();
        Counter(*Training, 99);
        auto Effects = System->GetActiveEffects(Riposte);
        if (!TestTrue(TEXT("第99毫秒招架，松防保留机会"), Effects.Num() == 1 && Left->Health() == Wounded)) return false;
        System->ModifyActiveEffectStartTime(Effects[0], -2.f);
        Counter(*Training, 0);
        Effects = System->GetActiveEffects(Riposte);
        const auto* Refreshed = Effects.Num() == 1 ? System->GetActiveGameplayEffect(Effects[0]) : nullptr;
        if (!TestTrue(TEXT("连续招架刷新同一层至3秒"), Refreshed && Refreshed->Spec.GetStackCount() == 1 &&
            FMath::IsNearlyEqual(Refreshed->GetTimeRemaining(World->GetTimeSeconds()), 3.f))) return false;
        TestTrue(TEXT("取消和拒绝按压不消费机会"), Moves.Press(70,nullptr) && Moves.CancelPress(70) &&
            !Moves.Release(70,0,nullptr) && System->GetActiveEffects(Riposte).Num() == 1);
        if (!TestTrue(TEXT("挥空也在出手时消费一次"), Moves.Press(71,nullptr) && Moves.Release(71,0,nullptr) &&
            Moves.Active.Power == 30 && System->GetActiveEffects(Riposte).IsEmpty())) return false;
        Moves.AdvanceMelee(Time + 250);
        TestTrue(TEXT("空挥结束不返还机会"), !Left->RiposteReady() && !Moves.Active.Instance);
        Counter(*Training, 0);
        if (!TestTrue(TEXT("反击起招后立即闪避"), Moves.Press(73,nullptr) && Moves.Release(73,0,nullptr) &&
            Moves.Active.Power == 30)) return false;
        Moves.InterruptForEvade();
        TestTrue(TEXT("前摇被打断不返还机会"), !Moves.Active.Instance && System->GetActiveEffects(Riposte).IsEmpty());
        // 只移动夹具中的起点，模拟本帧到期、GAS 尚未清除标签的瞬间。
        const auto ExpireRiposte = [&]
        {
            const auto Handles = System->GetActiveEffects(Riposte);
            if (Handles.Num() != 1) return false;
            auto* Effect = const_cast<FActiveGameplayEffect*>(System->GetActiveGameplayEffect(Handles[0]));
            if (!Effect) return false;
            Effect->StartWorldTime = World->GetTimeSeconds() - Effect->GetDuration();
            return !Left->RiposteReady() && System->GetActiveGameplayEffect(Handles[0]);
        };
        Counter(*Training, 0);
        if (!TestTrue(TEXT("持有机会时按下"), Left->RiposteReady() && Moves.Press(72,nullptr))) return false;
        TestTrue(TEXT("出手时已到期，效果尚未清除也不提示或加成"), ExpireRiposte() &&
            Moves.Release(72,0,nullptr) && Moves.Active.Power == 20);
        Counter(*Training, 0);
        if (!TestTrue(TEXT("换装移除反击机会"), Left->Hands().SetHeldEntry(EEntry::Empty) &&
            System->GetActiveEffects(Riposte).IsEmpty())) return false;

        Session->EnterCamp(*Practice);
        const int64 ImpactsBeforeDeath = Moves.ImpactSequence;
        int32 Deaths = 0, Contributions = 0;
        const auto Handle = AGHTrainingBeast::Defeated.AddLambda([&](AGHTrainingBeast& Target,
            const TArray<FGHActorAuthority>& Participants)
        {
            if (&Target != Training) return;
            ++Deaths;
            Contributions += Participants.Num();
            // 模拟击败监听器立即推进并清理角色动作，提交完成后不能写回旧状态。
            Moves.AdvanceMelee(Time + 650);
            Moves.Clear();
        });
        ON_SCOPE_EXIT { AGHTrainingBeast::Defeated.Remove(Handle); };
        for (int32 Id : {10, 11})
        {
            Moves.Clear();
            if (!TestTrue(TEXT("准备满蓄击败"), Moves.Press(Id,Training))) return false;
            Moves.Authoritative.PressedMs = Time - 1200;
            if (!TestTrue(TEXT("满蓄出手"), Moves.Release(Id,Training->Encounter(),Training))) return false;
            Moves.AdvanceMelee(Time + 250);
        }
        TestTrue(TEXT("击败广播重入不重复应用，不复活旧动作"), Deaths == 1 && Contributions == 1 &&
            Training->Health() == 0 && Moves.ImpactSequence == ImpactsBeforeDeath + 2 && Moves.Current() == EGHMotion::Idle &&
            !Moves.Active.Instance && !Moves.IsComponentTickEnabled());

        if (!TestTrue(TEXT("准备持剑横扫"), Left->Hands().SetHeldEntry(EEntry::Sword))) return false;
        {
            auto* Camp = World->SpawnActor<AGHFieldStation>(Origin - FVector(800,0,0), FRotator::ZeroRotator);
            auto* Sparring = World->SpawnActor<AGHTrainingBeast>(NearPoint, FRotator::ZeroRotator);
            ON_SCOPE_EXIT
            {
                Session->Journal.Camp = nullptr;
                if (IsValid(Sparring)) Sparring->Destroy();
                if (IsValid(Camp)) Camp->Destroy();
            };
            if (!TestTrue(TEXT("建立营地训练兽"), Camp && Sparring)) return false;
            Session->Journal.Camp = Camp;
            Camp->Beast = Sparring;
            for (const bool bSelected : {false, true})
            {
                Moves.Clear();
                const int32 Id = bSelected ? 78 : 77;
                auto* Aim = bSelected ? Sparring : nullptr;
                const int64 Before = Moves.ImpactSequence;
                if (!TestTrue(TEXT("起招后在同一训练兽实体上换种"), Moves.Press(Id, Aim) &&
                    Moves.Release(Id, Aim ? Aim->Encounter() : 0, Aim) && Moves.Active.Instance &&
                    Sparring->ChangeMonster(bSelected ? GH::Monsters::DefaultMonster : 6002))) return false;
                Moves.AdvanceMelee(Time + 250);
                TestTrue(TEXT("有无预选目标都不能跨代命中"), Sparring->Health() == Sparring->HealthLimit() &&
                    Moves.ImpactSequence == Before && !Moves.Active.Instance);
            }
            Moves.Clear();
            Sparring->SetActorLocation(Origin + FVector(400,0,0));
            if (!TestTrue(TEXT("换种后重新出刀"), Moves.Press(79,nullptr) && Moves.Release(79,0,nullptr))) return false;
            Moves.AdvanceMelee(Time + 100);
            Sparring->SetActorLocation(NearPoint);
            Moves.AdvanceMelee(Time + 250);
            TestTrue(TEXT("同代训练兽中途进入剑路仍可命中"), Sparring->Health() == Sparring->HealthLimit() - 20);
            // 模拟第一刀之后获得机会，排队时有效，真正出队时刚好过期。
            GH::Combat::GrantRiposte(*Left, FGHGuardRules{});
            if (!TestTrue(TEXT("预输入不消费反击机会"), Moves.Press(74,nullptr) && Moves.Release(74,0,nullptr) &&
                Moves.AuthorityFrame().QueuedId == 74 && Left->RiposteReady())) return false;
            if (!TestTrue(TEXT("出队前反击机会到期"), ExpireRiposte())) return false;
            const int32 SecondPower = Moves.Queued.Rules.TapPower(2);
            Moves.AdvanceMeleeInputs(Moves.Queued.ReadyMs);
            TestTrue(TEXT("出队按连段原威力起招"), Moves.AuthorityFrame().OriginPress == 74 &&
                Moves.AuthorityFrame().Combo == 2 && Moves.Active.Power == SecondPower);
            GH::Combat::ClearRiposte(*Left);
            Moves.Clear();
            if (!TestTrue(TEXT("断线前已按下攻击"), Moves.Press(80, nullptr))) return false;
            FGHSessionSnapshot Saved;
            Session->ReleasePlayer(Saved);
            Moves.AdvanceMeleeInputs(Time);
            TestTrue(TEXT("会话交还后旧角色不能保留该次攻击"), !Moves.AuthorityFrame().PressId &&
                !Moves.Release(80, 0, nullptr));
            Session->RestorePlayer(MoveTemp(Saved));
            Moves.Clear();
            const auto Rebind = [&]
            {
                Session->ReleasePlayer(Saved);
                Session->RestorePlayer(MoveTemp(Saved));
            };
            if (!TestTrue(TEXT("同一角色发起一次持剑连击"), Moves.Press(81, nullptr) && Moves.Release(81, 0, nullptr) &&
                Moves.Press(82, nullptr) && Moves.Release(82, 0, nullptr) && Moves.Authoritative.QueuedId == 82)) return false;
            const int32 BeforeRebind = Sparring->Health();
            Rebind();
            Moves.AdvanceMelee(Time + Moves.Authoritative.EndMs);
            Moves.AdvanceMeleeInputs(Moves.Queued.ReadyMs);
            TestTrue(TEXT("重绑后旧刀不能命中，缓存不能出手"), Sparring->Health() == BeforeRebind &&
                !Moves.Active.Instance && !Moves.Authoritative.QueuedId && Moves.Authoritative.OriginPress == 81);
            Moves.Clear();
            if (!TestTrue(TEXT("新会话可以正常出刀"), Moves.Press(83, nullptr) && Moves.Release(83, 0, nullptr))) return false;
            Moves.SetSwordGuard(true, Moves.Life());
            if (!TestTrue(TEXT("收招前缓存防御"), Moves.Authoritative.bGuardQueued)) return false;
            Rebind();
            Moves.Authoritative.StartedMs -= Moves.Authoritative.DurationMs;
            Moves.TickMelee();
            TestTrue(TEXT("原角色重绑后不执行旧格挡"), !Moves.Authoritative.bGuardQueued &&
                Moves.Current() == EGHMotion::Idle && !Moves.IsComponentTickEnabled());
            Moves.Clear();
        }

        {
            auto* Probe = World->SpawnActor<AGHCombatTargetProbe>(Origin + FVector(85,0,0), FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("创建独立战斗目标"), Probe)) return false;
            ON_SCOPE_EXIT { Probe->Destroy(); };
            const FGHTargetScope Scope(*Left);
            const auto Ray = [&]()
            {
                double Distance = 0.;
                FHitResult Surface;
                return GH::Archery::TraceShot(FGHArrowSource(*Left), Scope, Origin, FVector::ForwardVector,
                    110., 20., Distance, Surface);
            };
            TestTrue(TEXT("普通对象与玩家不参与战斗目标查询"),
                !GH::Combat::Eligible(Stage,*Left) && !GH::Combat::Eligible(Right,*Left));
            Probe->bAllowed = false;
            TestFalse(TEXT("专服拒绝未获准的目标按压"), Moves.Press(85,Probe));
            TestTrue(TEXT("目标拒绝准入时近远程均不命中"), SelectTarget(*Left)!=Probe && Ray()!=Probe);
            Probe->bAllowed = true;
            if (!TestTrue(TEXT("非兽目标可被选中、射线命中并进入剑击窗口"),
                SelectTarget(*Left)==Probe && Ray()==Probe && Moves.Press(85,nullptr) && Moves.Release(85,0,nullptr)))
                return false;
            Moves.AdvanceMelee(Time+150);
            Moves.AdvanceMelee(Time+250);
            TestTrue(TEXT("非兽目标一刀仅受击一次"), Probe->Health()==100);
            Moves.Clear();
            // 同一射线模拟区块恢复，箭未推进过。全程飞行需 1 秒，宽限内补查，超时直接回收。
            for (double Age : {3.01, 2.99})
            {
                auto* Arrow = World->SpawnActor<AGHArrow>(Origin, FRotator::ZeroRotator);
                if (!TestNotNull(TEXT("创建待补查箭矢"), Arrow)) return false;
                Arrow->Source = FGHArrowSource(*Left);
                Arrow->Scope = Scope;
                Arrow->Origin = Origin;
                Arrow->Range = Arrow->Speed = 1024.f;
                Arrow->Radius = 20.f;
                Arrow->StaySeconds = .35f;
                Arrow->Power = 7;
                Arrow->Fired = World->GetTimeSeconds() - Age;
                Arrow->Tick(.01f);
                if (Age > 3.)
                    TestTrue(TEXT("超时恢复不能补发伤害"), !IsValid(Arrow) && Probe->Health() == 100);
                else
                    TestTrue(TEXT("短暂延迟仍补查全段"), IsValid(Arrow) && Arrow->Stopped() && Probe->Health() == 93);
                if (IsValid(Arrow)) Arrow->Destroy();
            }
            Probe->bResetOnSettle = true;
            TestTrue(TEXT("射线命中后目标换代不继承旧命中"), Ray()!=Probe && Probe->Encounter()==2);
            Probe->Hp = 0;
            TestTrue(TEXT("倒地后停止参与索敌"), !GH::Combat::Eligible(Probe,*Left) && SelectTarget(*Left)!=Probe);
        }

        // 按下时不提交目标。侧方、正前方同时中刀，第三只在原接触窗结束后才走进来。
        TArray<AGHWildBeast*> Group;
        ON_SCOPE_EXIT { for (auto* Target : Group) if (IsValid(Target)) Target->Destroy(); };
        for (const FVector Offset : {FVector(0,85,0),FVector(130,-50,0),FVector(400,0,0),FVector(155,65,0)})
        {
            auto* Target = World->SpawnActor<AGHWildBeast>(Origin+Offset,FRotator::ZeroRotator);
            if (!TestNotNull(TEXT("准备群体剑击"),Target)) return false;
            Group.Add(Target);
        }
        auto* Cover = NewObject<UBoxComponent>(Stage);
        Cover->InitBoxExtent(FVector(5,16,100));
        Cover->SetWorldLocation(Origin+FVector(75,31,0));
        Cover->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Cover->SetCollisionResponseToAllChannels(ECR_Block);
        Cover->RegisterComponent();
        const int64 BeforeSweep = Moves.ImpactSequence;
        if (!TestTrue(TEXT("无目标出刀也建立接触窗"),Moves.Press(80,nullptr) && Moves.Release(80,0,nullptr) &&
            Moves.AuthorityFrame().EndMs==210 && Moves.Active.Instance)) return false;
        Moves.AdvanceMelee(Time+100);
        TestTrue(TEXT("同一步命中两只，遮挡与远处不扣血"),Group[0]->Health()==60 && Group[1]->Health()==60 &&
            Group[2]->Health()==80 && Group[3]->Health()==80 && Moves.ImpactSequence==BeforeSweep+2);
        Group[0]->SetActorLocation(Origin+FVector(400,0,0));
        Moves.AdvanceMelee(Time+150);
        Group[0]->SetActorLocation(Origin+FVector(0,85,0));
        Group[2]->SetActorLocation(Origin+FVector(165,0,0));
        Moves.AdvanceMelee(Time+185);
        Moves.AdvanceMelee(Time+240);
        TestTrue(TEXT("同刀重进不重复伤害，晚入窗仍命中，墙后始终安全"),
            Group[0]->Health()==60 && Group[1]->Health()==60 && Group[2]->Health()==60 && Group[3]->Health()==80 &&
            Moves.ImpactSequence==BeforeSweep+3 && !Moves.Active.Instance);
        Cover->DestroyComponent();
        Moves.Clear();
        if (!TestTrue(TEXT("起下一刀重击"),Moves.Press(81,nullptr))) return false;
        Moves.Authoritative.PressedMs = Time-310;
        if (!TestTrue(TEXT("重击独立接触窗"),Moves.Release(81,0,nullptr) && Moves.AuthorityFrame().EndMs==285)) return false;
        Moves.AdvanceMelee(Time+500);
        TestTrue(TEXT("跨帧重击重新命中全组，每只一次"),Moves.ImpactSequence==BeforeSweep+7 &&
            Group[0]->Health()<60 && Group[1]->Health()<60 && Group[2]->Health()<60 && Group[3]->Health()<80 &&
            !Moves.Active.Instance);
        // 只在测试目录启用练习剑。用同一次真实剑击检查两目标的独立取整和致命一击归属。
        if (FParse::Param(FCommandLine::Get(), TEXT("GHItemVariantTest")))
        {
            Moves.Clear();
            if (!TestTrue(TEXT("换回吸血剑"), Left->Hands().SetHeldEntry(EEntry(128)))) return false;
            for (int32 I = 0; I < Group.Num(); ++I)
                Group[I]->SetActorLocation(Origin + FVector(130, I < 2 ? I * 30 : 400, 0));
            const auto ReduceTo = [&](AGHWildBeast& Target, int32 Hp)
            {
                Target.RangedHit(*Right, Target.GetActorLocation(), Target.Health()-Hp, 1,
                    EGHImpactSource::Arrow, FVector::ForwardVector, false);
            };
            ReduceTo(*Group[0], 4);
            ReduceTo(*Group[1], 4);
            System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 80);
            if (!TestTrue(TEXT("普通剑击准备"), Moves.Press(82,nullptr) && Moves.Release(82,0,nullptr) &&
                Moves.Active.Power == 20 && Moves.Active.DrainBp == 2000)) return false;
            Moves.Active.DrainBp = 10001;
            Moves.AdvanceMelee(Time+150);
            TestTrue(TEXT("无效吸血率不扣血、不回血、不占用本刀命中机会"), Moves.Active.HitTargets.IsEmpty() &&
                Group[0]->Health() == 4 && Group[1]->Health() == 4 && Left->Health() == 80);
            Moves.Active.DrainBp = 2000;
            Moves.AdvanceMelee(Time+250);
            TestTrue(TEXT("两个目标各扣4，分别取整都不回血"), !Group[0]->Health() && !Group[1]->Health() &&
                Left->Health() == 80);
            for (int32 I : {2,3}) Group[I]->SetActorLocation(Origin + FVector(130, (I-2)*30, 0));
            ReduceTo(*Group[2], 12);
            const int32 FourthHp = Group[3]->Health();
            Counter(*Group[2], 99);
            const int64 Before = Moves.ImpactSequence;
            if (!TestTrue(TEXT("强化吸血剑真正起招"), Moves.Press(83,nullptr) && Moves.Release(83,0,nullptr) &&
                Moves.Active.Power == 30 && !Moves.Release(83,0,nullptr))) return false;
            Moves.AdvanceMelee(Time+150);
            Moves.AdvanceMelee(Time+250);
            TestTrue(TEXT("同刀两目标共享强化，实扣12和30仅回2和6"), !Group[2]->Health() &&
                Group[3]->Health() == FourthHp - 30 && Left->Health() == 88 && Moves.ImpactSequence == Before+2);
            System->SetNumericAttributeBase(UGHVitals::GetHealthAttribute(), 99);
            Moves.Clear();
            if (!TestTrue(TEXT("机会消费后首刀恢复原威力"), Moves.Press(84,nullptr) && Moves.Release(84,0,nullptr) &&
                Moves.Active.Power == 20)) return false;
            Moves.AdvanceMelee(Time+250);
            TestTrue(TEXT("致命吸血不超过生命上限"), Left->Health() == 100 && Group[3]->Health() == 0);
        }
        GH::Combat::GrantRiposte(*Left, FGHGuardRules{});
        TestTrue(TEXT("失去控制前有反击机会"), Left->RiposteReady());
        First->UnPossess();
        TestFalse(TEXT("失去控制清除机会"), Left->RiposteReady());
        return true;
    });
}
#endif
