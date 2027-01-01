#include "Action/GHActions.h"
#include "Combat/GHRangedWeapons.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include <gametools/combat/magazine.hpp>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugCombatTest, "GalaxyHaven.Debug.CombatRules",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHDebugCombatTest::RunTest(const FString&)
{
    using P = EGHParam;
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    auto* Store = World->GetSubsystem<UGHDebugTuning>();
    if (TestNotNull(TEXT("本局调参"), Store))
    {
        FGHDebugBatch Batch;
        const auto Apply = [&](TArray<FGHDebugChange> Changes)
        {
            Batch.Base = Store->Revision(Changes[0].Id());
            Batch.Changes = MoveTemp(Changes);
            return Store->Apply(Batch,false);
        };
        const int32 BowVersion = Store->Revision(P::BowPower);
        TestEqual(TEXT("专服拒绝本机握弓参数"),Apply({{P::BowGripY,3.5}}).Status,FString(TEXT("Denied")));
        TestEqual(TEXT("握弓位置保持默认"),Store->Get(P::BowGripY),Store->Baseline(P::BowGripY));
        TestFalse(TEXT("按下时与实时骑射参数不能混批"),Apply({{P::BowPower,28},{P::BowYaw,60}}).Ok());
        TestFalse(TEXT("非法箭速整批拒绝"),Apply({{P::BowPower,28},{P::BowSpeed,0}}).Ok());
        TestEqual(TEXT("拒绝不改弓箭伤害"),Store->Get(P::BowPower),Store->Baseline(P::BowPower));
        TestEqual(TEXT("拒绝不升弓箭版本"),Store->Revision(P::BowPower),BowVersion);
        TestTrue(TEXT("同步调整骑射半角"),Apply({{P::BowYaw,60},{P::BowPitch,40}}).Ok());
        TestEqual(TEXT("骑射半角立即生效"),Store->Get(P::BowYaw),60.);
        TestTrue(TEXT("恢复骑射半角"),Apply({{P::BowYaw,0,true},{P::BowPitch,0,true}}).Ok());
        TestEqual(TEXT("恢复骑射基线"),Store->Get(P::BowYaw),Store->Baseline(P::BowYaw));

        using GH::Pack::EEntry;
        const auto Entry = [](const TCHAR* Key)
        {
            const auto* Item = GH::Pack::FindItem(Key);
            return Item ? Item->Entry : EEntry::Empty;
        };
        const auto RifleEntry = Entry(TEXT("Rifle"));
        const auto* Rifle = GH::Pack::FindRanged(RifleEntry);
        const auto* Pistol = GH::Pack::FindRanged(Entry(TEXT("Pistol")));
        const auto* LongPistol = GH::Pack::FindRanged(Entry(TEXT("LongPistol")));
        const auto* Bow = GH::Pack::FindRanged(EEntry::Bow);
        auto* Owner = World->SpawnActor<AGHExplorerCharacter>();
        if (TestTrue(TEXT("武器目录与测试角色齐备"), Rifle && Pistol && LongPistol && Bow && Owner &&
            Rifle->MagazineIndex >= 0 && Rifle->MagazineIndex < GH::Pack::MagazineCount()))
        {
            auto& Equipment = Owner->Hands();
            auto& Ranged = *Owner->Ranged();
            Equipment.State.Entry = uint8(RifleEntry);
            Equipment.OnRep_State({});
            TestTrue(TEXT("仅同步步枪编号即可确定手持动作"), Equipment.HeldItem() == EGHHeldItem::Firearm);
            const int32 GunVersion = Store->Revision(Rifle->Capacity.Key);
            TestFalse(TEXT("容量超过耗弹计数上限时拒绝"),Apply({{Rifle->Capacity.Key,256}}).Ok());
            TestEqual(TEXT("拒绝不升枪械版本"),Store->Revision(Rifle->Capacity.Key),GunVersion);
            FGHAmmunition Ammo;
            TestEqual(TEXT("弹匣未同步前禁止射击"), Ranged.ReadMagazine(Rifle,Ammo).rounds(), 0);
            Ammo.Spent.Init(0, GH::Pack::MagazineCount());
            Ammo.Spent[Rifle->MagazineIndex] = 3;
            TestTrue(TEXT("不同物品的耗弹独立"), Ranged.ReadMagazine(Pistol,Ammo).spent == 0 &&
                Ranged.ReadMagazine(LongPistol,Ammo).spent == 0);
            TestTrue(TEXT("缩容至已用量以下仍保留耗弹数"),Apply({{Rifle->Capacity.Key,2}}).Ok() &&
                Ranged.ReadMagazine(Rifle,Ammo).rounds() == 0 && Apply({{Rifle->Capacity.Key,255}}).Ok() &&
                Ranged.ReadMagazine(Rifle,Ammo).rounds() == 252);
            TestTrue(TEXT("只调步枪的命中参数"),Apply({{Rifle->RangeCm.Key,2700},{Rifle->RadiusCm.Key,38},{Rifle->HeightCm.Key,24}}).Ok() &&
                Ranged.ShotOrigin().Equals(Owner->GetActorLocation()+Owner->GetActorUpVector()*24.) &&
                Store->Get(Bow->RangeCm.Key) == Bow->RangeCm.Get(nullptr) &&
                Store->Get(Pistol->RadiusCm.Key) == Pistol->RadiusCm.Get(nullptr) &&
                Store->Get(LongPistol->HeightCm.Key) == LongPistol->HeightCm.Get(nullptr));
            Ranged.StartFirearm(*Rifle,FVector::ForwardVector,false);
            const float Interval = Ranged.GunDuration();
            TestEqual(TEXT("无世界读取同一射速基线"),Interval,float(Rifle->IntervalMs.Get(nullptr)*.001));
            TestTrue(TEXT("修改步枪射速和伤害"),Apply({{Rifle->IntervalMs.Key,250},{Rifle->Damage.Key,37}}).Ok());
            TestEqual(TEXT("当前射击保持原时间间隔"),Ranged.GunDuration(),Interval);
            Ranged.StartFirearm(*Rifle,FVector::ForwardVector,false);
            TestEqual(TEXT("下次开火采用新间隔"),Ranged.GunDuration(),.25f);
            Ranged.StartFirearm(*Rifle,FVector::ForwardVector,true);
            const float Reload = Ranged.GunDuration();
            TestTrue(TEXT("修改步枪装填时间"),Apply({{Rifle->ReloadMs.Key,4100}}).Ok());
            TestEqual(TEXT("在途装填保持原时长"),Ranged.GunDuration(),Reload);
            Ranged.StartFirearm(*Rifle,FVector::ForwardVector,true);
            TestEqual(TEXT("下次装填采用新时长"),Ranged.GunDuration(),4.1f);
        }

        const int32 Before = Store->Revision(P::FullMs);
        TestFalse(TEXT("只改末尾追加的近战键也校验"),Apply({{P::TapContactEndMs,90}}).Ok());
        TestFalse(TEXT("剑起点必须为正"),Apply({{P::SwordOffsetMs,-80},{P::TapContactBeginMs,80}}).Ok());
        TestFalse(TEXT("普攻接触不能晚于接段"),Apply({{P::ComboOpenMs,169}}).Ok());
        TestFalse(TEXT("缩短蓄力收招不得截掉剑窗"),Apply({{P::HeavyDurationMs,365},{P::SwordOffsetMs,70}}).Ok());
        TestEqual(TEXT("拒绝后保留旧窗口"),Store->Get(P::TapContactEndMs),145.);
        TestFalse(TEXT("分档不能重合"),Apply({{P::LightMs,600},{P::FullMs,1600}}).Ok());
        TestFalse(TEXT("连段须在收招前开放"),Apply({{P::ComboOpenMs,450}}).Ok());
        TestEqual(TEXT("拒绝不改时长"),Store->Get(P::FullMs),1200.);
        TestEqual(TEXT("拒绝不升版"),Store->Revision(P::FullMs),Before);
        TestTrue(TEXT("成组调整时间"),Apply({{P::LightMs,250},{P::HeavyMs,700},{P::FullMs,1500}}).Ok());
        FGHChargeTiming Timing;
        Timing.LightMs = int32(Store->Get(P::LightMs));
        Timing.HeavyMs = int32(Store->Get(P::HeavyMs));
        Timing.FullMs = int32(Store->Get(P::FullMs));
        using GH::Melee::EStage;
        TestTrue(TEXT("按调整后的边界分档"),Timing.Stage(249) == EStage::Tap &&
            Timing.Stage(250) == EStage::Light && Timing.Stage(699) == EStage::Light &&
            Timing.Stage(700) == EStage::Heavy && Timing.Stage(1499) == EStage::Heavy &&
            Timing.Stage(1500) == EStage::Full && Timing.Stage(3500) == EStage::Full);
        TestFalse(TEXT("窗口交叠拒绝"),Apply({{P::Power,25},{P::FirstEndMs,241}}).Ok());
        TestFalse(TEXT("招架超出举盾时长"),Apply({{P::ParryMs,601}}).Ok());
        const auto Guard = FGHGuardRules::Read(World);
        const auto Swing = FGHMultiHitRules::Read(World);
        TestTrue(TEXT("反击倍率可关闭"),Apply({{P::RiposteBp,0}}).Ok() &&
            Guard.RiposteBp == 5000 && FGHGuardRules::Read(World).RiposteBp == 0);
        TestTrue(TEXT("恢复反击倍率"),Apply({{P::RiposteBp,0,true}}).Ok());
        TestTrue(TEXT("下一招生效"),Apply({{P::Power,25}}).Ok());
        TestEqual(TEXT("当前攻击仍按旧快照"),Swing.Power,20);
        TestEqual(TEXT("新动作读取本局覆盖"),FGHMultiHitRules::Read(World).Power,25);
        TestEqual(TEXT("类默认值不变"),GetDefault<UGHTrainingRules>()->MultiHit.Power,20);
        TestTrue(TEXT("恢复配置"),Apply({{P::Power,0,true}}).Ok());
        TestEqual(TEXT("恢复本局配置"),FGHMultiHitRules::Read(World).Power,20);
        const double Power = GH::Debug::Read(nullptr, P::CounterPower);
        Store->SetBaseline(P::CounterPower, Power + 1.);
        TestEqual(TEXT("训练服不能反写怪物表的反击力"),Store->Baseline(P::CounterPower),Power);
        TestTrue(TEXT("本局覆盖生效"),Apply({{P::CounterPower,Power == 7. ? 8. : 7.}}).Ok());
        TestEqual(TEXT("新预警按世界读取反击力"),FGHCounterInput::Training(World, nullptr).Power,Power == 7. ? 8 : 7);
        TestTrue(TEXT("撤下反击力覆盖"),Apply({{P::CounterPower,0,true}}).Ok());
        TestEqual(TEXT("恢复到业务表基线"),FGHCounterInput::Training(World, nullptr).Power,int32(Power));
    }
    World->DestroyWorld(false);
    return true;
}
#endif
