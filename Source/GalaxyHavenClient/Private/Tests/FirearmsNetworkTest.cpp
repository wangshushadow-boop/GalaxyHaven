#include "Tests/ArcheryInput.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"
#include "Tests/GHSlateTest.h"
#include "Animation/GHPoseTypes.h"

namespace GH::FirearmTest
{
    using Pack::EEntry;

    struct FRun
    {
        FAutomationTestBase& Test;
        explicit FRun(FAutomationTestBase& InTest) : Test(InTest) {}
        TWeakObjectPtr<AGHPlanetCharacter> Partner;
        enum class EStep { Meet, Camp, Summon, Bag, Select, Raise, Aim, Fire, Fired, BeginReload, Interrupted, EmptyGun, Reload, Next, Done };
        EStep Step = EStep::Meet;
        double Start = FPlatformTime::Seconds(), Wait = 0.;
        bool bDriver = false;
        int32 Index = 0, Seen = 0, Shots = 0, Reloads = 0, InitialAmmo = 0;
        int32 UsedAmmo = 0;

        static constexpr const TCHAR* Names[] = {TEXT("Rifle"),TEXT("Pistol"),TEXT("LongPistol")};
        TArray<EEntry> Guns;
        TSet<FName> Played;

        void OnPose(const AActor& Actor, const Animation::FPoseInput& Input, const Animation::FPoseTrace& Trace)
        {
            const auto* Pawn = Cast<AGHPlanetCharacter>(&Actor);
            if (Pawn && Pawn->IsLocallyControlled() && Input.Item==EGHHeldItem::Firearm && !Trace.Clip.IsNone())
                Played.Add(Trace.Clip);
        }

        bool Fail(const TCHAR* Reason)
        {
            Test.AddError(FString::Printf(TEXT("枪械 %s driver=%d step=%d gun=%d seen=%d shots=%d reload=%d"),
                Reason,bDriver,int32(Step),Index,Seen,Shots,Reloads));
            return true;
        }

        bool Tick()
        {
            using namespace ArcheryInput;
            const double Now = FPlatformTime::Seconds();
            if (Now-Start>65.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Session || !Bag || !Bag->GetSnapshot().Revision ||
                World->GetNetMode()!=NM_Client || Local->GetLocalRole()!=ROLE_AutonomousProxy) return false;
            if (Step == EStep::Meet)
            {
                const auto View = FSlateApplication::Get().GetKeyboardFocusedWidget();
                if (!View || View->GetType()!=TEXT("SGHPlanetView") || !View->HasMouseCapture() ||
                    !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole()!=ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
                    Partner = Other;
                    InitialAmmo = Bag->AmmoCount();
                    if (InitialAmmo < 3) return Fail(TEXT("初始背包缺少通用备弹"));
                    const auto& Layout = Bag->GetSnapshot().Layout;
                    if (!Layout.Has(EEntry::Gun)) return Fail(TEXT("缺少试射枪"));
                    for (const auto* Name : Names)
                    {
                        const auto* Item = Pack::FindItem(Name);
                        if (!Item || Item->Hand!=EGHHeldItem::Firearm || !Layout.Has(Item->Entry))
                            return Fail(TEXT("缺少初始枪械"));
                        Guns.Add(Item->Entry);
                    }
                    if (!Tap(EKeys::J)) return Fail(TEXT("营地未打开"));
                    Step = EStep::Camp;
                    break;
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("搭档离开"));
            auto* Camp = Session->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step == EStep::Camp)
            {
                if (!Tap(EKeys::J)) return Fail(TEXT("营地未关闭"));
                if (bDriver) Session->Send(EGHAction::Hunt);
                else Local->Hands().EquipEntry(EEntry::Tunnel);
                Step = EStep::Summon;
                return false;
            }
            auto* Beast = Camp->Beast.Get();
            if (!IsValid(Beast)) return false;
            auto* Shooter = bDriver ? Local : Peer;
            const auto& Hands = Shooter->Hands();
            auto& Ranged = *Shooter->Ranged();
            auto* Model = Shooter->FindComponentByTag<UStaticMeshComponent>(TEXT("Firearm"));
            if (Hands.HeldItem()==EGHHeldItem::Firearm && Model && Model->IsVisible() && Model->GetStaticMesh())
            {
                const int32 Gun = Guns.IndexOfByKey(EEntry(Hands.HeldEntry()));
                if (Gun == INDEX_NONE || Model->GetStaticMesh()->GetName()!=Names[Gun] ||
                    Model->GetAttachSocketName()!=TEXT("hand_r")) return Fail(TEXT("握点或枪型错误"));
                Seen |= 1<<Gun;
                float Phase;
                FVector Target;
                if (Ranged.GetUse(Phase,Target))
                {
                    if (Ranged.Reloading()) Reloads |= 1<<Gun;
                    else Shots |= 1<<Gun;
                }
            }
            if (Hands.HeldItem()==EGHHeldItem::BlockGun)
            {
                if ((Model && Model->IsVisible()) || Seen!=7 || Shots!=7 || Reloads!=7 ||
                    Bag->AmmoCount()!=InitialAmmo-UsedAmmo ||
                    Beast->Health()!=48 || Bag->ArrowCount()!=30) return Fail(TEXT("切回试射枪后结果不一致"));
                if (bDriver)
                    for (const auto* Name : Names)
                        for (const auto* Action : {TEXT("Aim"),TEXT("Fire"),TEXT("Reload")})
                            if (!Played.Contains(FName(*FString::Printf(TEXT("%s%s"),Name,Action))))
                                return Fail(TEXT("未播放适配动作"));
                UE_LOG(LogTemp,Display,TEXT("NetworkFirearms OK driver=%d guns=3 hp=48"),bDriver);
                return true;
            }
            if (!bDriver || Now<Wait) return false;
            const auto Ammo = Ranged.MagazineView();
            switch (Step)
            {
            case EStep::Summon:
                if (Peer->HeldItem()!=EGHHeldItem::Drill) return false;
                if (!Tap(EKeys::Tab)) return Fail(TEXT("背包未打开"));
                Step = EStep::Bag;
                Wait = Now+.2;
                break;
            case EStep::Bag:
                if (!Index) PoseTests::CaptureFrame(TEXT("Bag"),true);
                Step = EStep::Select;
                break;
            case EStep::Select:
                if (!SlateTests::EquipAndClosePack(FName(*FString::Printf(TEXT("PackEntry%d"),int32(Guns[Index])))))
                    return false;
                if (Hands.HeldEntry()!=uint8(Guns[Index])) return Fail(TEXT("背包换枪失败"));
                Step = EStep::Raise;
                Wait = Now+.25;
                break;
            case EStep::Raise:
                if (!SlateTests::PlanetView()->IsMouseLook()) return Fail(TEXT("手动关包后未恢复环视"));
                // 首枪直接左键，验证从未按下右键也能命中。
                if (Index == 0)
                {
                    if (!Ranged.CanPredictShot()) return false;
                    if (Peer->Ranged()->ControlRecovery.Epoch.Control) return Fail(TEXT("旁观者收到了持有者的冷却快照"));
                    const auto Epoch = FGHActionEpoch(*Local);
                    const double At = World->GetGameState()->GetServerWorldTimeSeconds();
                    const uint32 Before = Ranged.GunRequest;
                    auto& Recovery = Ranged.ControlRecovery;
                    TGuardValue<FGHRangedRecovery> Restore(Recovery, FGHRangedRecovery{Epoch, At + .6, At + .3});
                    Ranged.UseFirearm(Beast->GetActorLocation());
                    if (Before != Ranged.GunRequest || !FMath::IsNearlyEqual(Ranged.BowCooldown(), .6))
                        return Fail(TEXT("重绑后提前开火或弓的剩余间隔不符"));
                    Recovery.GunUntil = At - .1;
                    Recovery.Epoch.Control--;
                    Ranged.UseFirearm(Beast->GetActorLocation());
                    if (Ranged.BowCooldown() || Before != Ranged.GunRequest) return Fail(TEXT("使用了旧控制期快照"));
                    Recovery.Epoch = {Epoch.Control, Epoch.Life - 1};
                    Ranged.UseFirearm(Beast->GetActorLocation());
                    if (Ranged.BowCooldown() || Before != Ranged.GunRequest) return Fail(TEXT("使用了旧生命快照"));
                    Step = EStep::Fire;
                    break;
                }
                if (!Mouse(EKeys::RightMouseButton,true)) return Fail(TEXT("瞄准输入失败"));
                Wait = Now+.6;
                Step = EStep::Aim;
                break;
            case EStep::Aim:
                if (!SlateTests::PlanetView()->IsMouseLook()) return Fail(TEXT("瞄准时丢失环视"));
                if (!Aim(*PC,Beast->GetActorLocation()) || Ranged.GunSight().IsNearlyZero()) return false;
                PoseTests::CaptureFrame(Names[Index],true);
                if (Index == 1)
                {
                    if (!Mouse(EKeys::RightMouseButton,false) || !Move({45.,0.}) || !Tap(EKeys::Escape))
                        return Fail(TEXT("释放光标失败"));
                    Wait = Now+.6;
                }
                Step = EStep::Fire;
                break;
            case EStep::Fire:
                if (Index < 2 && !Ranged.GunSight().IsNearlyZero()) return Fail(TEXT("腰射仍在瞄准"));
                if (Index == 0 && !Aim(*PC,Beast->GetActorLocation())) return false;
                if (Index == 0) PoseTests::CaptureFrame(TEXT("HipFire"),true);
                if (Index == 1)
                {
                    int32 Width, Height;
                    PC->GetViewportSize(Width,Height);
                    FVector2D Pixel;
                    if (Width <= 0 || Height <= 0 || !PC->ProjectWorldLocationToScreen(Beast->GetActorLocation(),Pixel) ||
                        FMath::Abs(Pixel.X / Width - .5) < .04) return Fail(TEXT("目标未偏离中心"));
                    const FVector2D UV = Pixel / FVector2D(Width,Height);
                    if (!PointerAt(UV,true) || !PointerAt(UV,false) || SlateTests::PlanetView()->IsMouseLook())
                        return Fail(TEXT("自由光标开火失败"));
                }
                else if (!Mouse(EKeys::LeftMouseButton,true) || !Mouse(EKeys::LeftMouseButton,false))
                    return Fail(TEXT("开火输入失败"));
                Ranged.UseFirearm(Beast->GetActorLocation()); // 冷却期间重复输入不能再扣弹
                Step = EStep::Fired;
                Wait = Now+.95;
                break;
            case EStep::Fired:
            {
                const int32 Health[] = {102,80,48};
                if (Ammo.Rounds!=Ammo.Capacity-1 || !Ammo.bCanReload || Beast->Health()!=Health[Index])
                    return Fail(TEXT("命中或弹匣计数错误"));
                if (Index == 0)
                {
                    // 越过冷却后直接重发原编号，绕过本机节流，由专服识别重复请求。
                    Ranged.ServerFirearm(FGHActionEpoch(*Local), Hands.HeldEntry(),Ranged.GunRequest,false,
                        Beast->GetActorLocation());
                    if (!Mouse(EKeys::RightMouseButton,true)) return Fail(TEXT("腰射后举枪失败"));
                    Wait = Now+.6;
                }
                Step = EStep::BeginReload;
                break;
            }
            case EStep::BeginReload:
                if (Index == 0)
                {
                    if (Ammo.Rounds!=Ammo.Capacity-1 || Beast->Health()!=102)
                        return Fail(TEXT("专服重复执行过期射击"));
                    PoseTests::CaptureFrame(Names[Index],true);
                }
                if (Index == 1)
                {
                    if (!SlateTests::ClickButton("ResumeLook")) return Fail(TEXT("恢复环视失败"));
                }
                else Mouse(EKeys::RightMouseButton,false);
                if (Index == 2)
                {
                    // 最后一把枪向天打空，不按 R，双方都应看到换弹片段。
                    Step = EStep::EmptyGun;
                    break;
                }
                if (!Tap(EKeys::R) || !Ranged.Reloading()) return Fail(TEXT("换弹未开始"));
                Ranged.UseFirearm(Ranged.ShotOrigin()+Local->GetActorForwardVector()*1000.);
                if (Index == 0)
                {
                    Wait = Now+Ranged.GunDuration()+.4;
                    Local->Hands().EquipEntry(Guns[1]);
                    const auto Pistol = Ranged.MagazineView();
                    if (Hands.HeldEntry()!=uint8(Guns[1]) || Ranged.Reloading() ||
                        Pistol.Rounds!=Pistol.Capacity || Pistol.bCanReload) return Fail(TEXT("换枪未打断装填或弹匣串用"));
                    Local->Hands().EquipEntry(Guns[0]);
                    Step = EStep::Interrupted;
                    break;
                }
                Step = EStep::Reload;
                break;
            case EStep::Interrupted:
                if (Bag->AmmoCount()!=InitialAmmo) return Fail(TEXT("换枪打断装填仍扣了备弹"));
                if (Hands.HeldEntry()!=uint8(Guns[0]) || Ranged.Reloading() ||
                    Ammo.Rounds!=Ammo.Capacity-1) return Fail(TEXT("已取消的装填补满了弹匣"));
                if (!Tap(EKeys::R) || !Ranged.Reloading()) return Fail(TEXT("取消后无法重新装填"));
                Step = EStep::Reload;
                break;
            case EStep::EmptyGun:
                if (Bag->AmmoCount()!=InitialAmmo-UsedAmmo) return Fail(TEXT("换弹结束前提前扣除备弹"));
                if (Ranged.Reloading())
                {
                    if (Ammo.Rounds!=0) return Fail(TEXT("非空弹匣触发自动换弹"));
                    Step = EStep::Reload;
                }
                else if (Ammo.Rounds>0)
                {
                    Ranged.UseFirearm(Ranged.ShotOrigin()+Local->GetActorUpVector()*1000.);
                    Wait = Now+Ranged.GunDuration()+.1;
                }
                break;
            case EStep::Reload:
            {
                const int32 Expected = UsedAmmo+(Index==2 ? Ammo.Capacity : 1);
                if (Ammo.Rounds!=Ammo.Capacity || Ammo.bCanReload || Ranged.Reloading() || Bag->AmmoCount()!=InitialAmmo-Expected) return false;
                UsedAmmo = Expected;
                Step = EStep::Next;
                Wait = Now+.2;
                break;
            }
            case EStep::Next:
                if (++Index<Guns.Num()) Step = EStep::Summon;
                else
                {
                    Local->Hands().EquipEntry(EEntry::Gun);
                    Step = EStep::Done;
                }
                break;
            default: break;
            }
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFirearmsTest,"GalaxyHaven.Network.Firearms",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHFirearmsTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::FirearmTest::FRun>(*this);
    GH::Animation::OnPose().AddSP(Run,&GH::FirearmTest::FRun::OnPose);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
