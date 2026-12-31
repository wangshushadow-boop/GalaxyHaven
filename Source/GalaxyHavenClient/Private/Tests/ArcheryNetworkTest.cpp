#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GHTrainingBeast.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHToolPose.h"
#include "Tests/ArcheryInput.h"
#include "Tests/AutomationCommon.h"
#include "Tests/GHPoseReady.h"

namespace GH::ArcheryTests
{
    using ArcheryInput::Key;

    enum class EStep
    {
        Meet, Equip, Mounted, Swap, Interrupted, Down, Respawn, Reequip,
        Summon, Walk, Crouch, Draw, Hit, Sit, Reject, Fire, Impact, Turn, Stop, Refill, Roll, Finish
    };

    // 在正在播放的姿态副本上再求解一次，验证真实骑射与蹲射都不会改写根、骨盆或腿。
    static bool LegsUnchanged(AGHPlanetCharacter& Pawn)
    {
        using namespace Animation;
        auto& Mesh = *Pawn.GetMesh();
        const auto& Base = Mesh.GetComponentSpaceTransforms();
        if (Base.IsEmpty()) return false;
        auto Pose = Base;
        FPoseInput Input;
        Input.Item = EGHHeldItem::Bow;
        Input.Base = Pawn.Mount().IsMounted() ? EBase::Mounted : EBase::Travel;
        FPoseTrace Trace;
        Planet::FToolPose Tool;
        Tool.Apply(Mesh,Pose,Input,Trace);
        if (Trace.Clip != TEXT("LongBow") || !Base[0].Equals(Pose[0])) return false;
        if (Pawn.Ranged().BowCharge()>=1.f)
        {
            const auto Bone = [&](const TCHAR* Name) { return Mesh.GetBoneIndex(Name); };
            const int32 Left = Bone(TEXT("hand_l")), Right = Bone(TEXT("hand_r"));
            const int32 Shoulder = Bone(TEXT("upperarm_r")), Elbow = Bone(TEXT("lowerarm_r"));
            const FVector Aim = Mesh.GetComponentTransform().InverseTransformVectorNoScale(Pawn.Ranged().BowDirection());
            const FVector Wrist = Pose[Right].GetLocation();
            const auto Length = [&](int32 A, int32 B)
            {
                return FMath::IsNearlyEqual(FVector::Distance(Base[A].GetLocation(),Base[B].GetLocation()),
                    FVector::Distance(Pose[A].GetLocation(),Pose[B].GetLocation()),.01);
            };
            const double HandAxis = Pose[Left].GetRotation().GetAxisX().Dot(Aim);
            const double ElbowHeight = Pose[Elbow].GetLocation().Z - Wrist.Z;
            UE_LOG(LogTemp,Display,TEXT("Archery pose mounted=%d grip_cm=%.3f axis=%.3f elbow_cm=%.2f"),
                Pawn.Mount().IsMounted(),Trace.HandErrorCm,HandAxis,ElbowHeight);
            if (Trace.HandErrorCm<0 || Trace.HandErrorCm>3.f || HandAxis<.99 ||
                !Length(Shoulder,Elbow) || !Length(Elbow,Right) || !Length(Bone(TEXT("upperarm_l")),Bone(TEXT("lowerarm_l"))) ||
                !Length(Bone(TEXT("lowerarm_l")),Left)) return false;
        }
        for (const TCHAR* Name : {TEXT("pelvis"),TEXT("thigh_l"),TEXT("thigh_r"),TEXT("calf_l"),
            TEXT("calf_r"),TEXT("foot_l"),TEXT("foot_r")})
        {
            const int32 Id = Mesh.GetBoneIndex(Name);
            if (!Pose.IsValidIndex(Id) || !Pose[Id].Equals(Base[Id])) return false;
        }
        return true;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        bool bInterrupt;
        FRun(FAutomationTestBase& InTest,bool bInInterrupt) : Test(InTest),bInterrupt(bInInterrupt) {}
        PoseTests::FReadyPair Pair;
        EStep Step = EStep::Meet;
        bool bDriver = false, bMoving = false;
        bool bCrouch = false, bMounted = false, bTurned = false, bObserved = false;
        int32 Pending = 0, Request = 0, Wood = 0, BeforeRefill = 0;
        double Started = FPlatformTime::Seconds(), Wait = 0.;
        FVector Facing = FVector::ZeroVector;
        TWeakObjectPtr<AGHPlanetCharacter> Partner, Former;
        FGHActionEpoch Downed;

        bool Fail(const TCHAR* Why)
        {
            if (bMoving) Key(EKeys::S,false);
            if (Step == EStep::Walk) Key(EKeys::W,false);
            Test.AddError(FString::Printf(TEXT("Archery %s 驾驶端=%d 阶段=%d 请求=%d"),Why,bDriver,int32(Step),Request));
            return true;
        }

        bool Send(UGHJourney& Session, EGHAction Action, EStep Next)
        {
            Pending = Session.Send(Action);
            Step = Next;
            return !Pending && Fail(TEXT("指令未发出"));
        }

        bool Interrupt(AGHPlanetCharacter& Local, AGHPlanetCharacter& Peer, UGHJourney& Session)
        {
            using GH::Pack::EEntry;
            auto& Ranged = Local.Ranged();
            auto& Hands = Local.Hands();
            if (Ranged.BowShots() || Peer.Ranged().BowShots()) return Fail(TEXT("中断后误射"));
            if (Step == EStep::Respawn)
            {
                const FGHActionEpoch Current(Local);
                if (!Local.Health() || Current.Life == Downed.Life) return false;
                if (Current.Control != Downed.Control || Current.Life != Downed.Life + 1 || Hands.EquipRequest)
                    return Fail(TEXT("复活应仅推进一次生命代次并重置换装序号"));
                // 自主代理不接收手持属性复制，必须等复活触发的专服纠正恢复原弓。
                if (Local.HeldItem() != EGHHeldItem::Bow || !Hands.CanEquip(EGHHeldItem::Sword)) return false;
                if (bDriver) Hands.EquipRequest = MAX_uint16;
                Hands.EquipEntry(EEntry::Sword);
                if (Hands.EquipRequest != 1 || Local.HeldItem() != EGHHeldItem::Sword)
                    return Fail(TEXT("复活后首次换装和序号回绕均应跳过零号"));
                Hands.ClientRestoreHands_Implementation(Current, uint8(EEntry::Bow), 0);
                Hands.ClientRestoreHands_Implementation(Downed, uint8(EEntry::Empty), Hands.EquipRequest);
                Step = EStep::Reequip;
            }
            if (Step == EStep::Reequip)
            {
                if (Local.HeldItem() != EGHHeldItem::Sword) return Fail(TEXT("迟到纠正覆盖新生命换装"));
                if (!Peer.Health() || Peer.HeldItem() != EGHHeldItem::Sword) return false;
                UE_LOG(LogTemp,Display,TEXT("NetworkArcheryInterrupt OK driver=%d shots=0"),bDriver);
                return true;
            }
            if (Step == EStep::Equip || Step == EStep::Interrupted)
                return Send(Session,EGHAction::Mount,Step == EStep::Equip ? EStep::Mounted : EStep::Down);
            if (!Request)
            {
                if (!Local.Mount().IsMounted() || !Peer.Mount().IsMounted()) return false;
                if (!Ranged.BeginBow(Local.GetActorForwardVector())) return Fail(TEXT("上车后无法开弓"));
                Request = Ranged.BowRequest();
                return false;
            }
            bObserved |= Ranged.DrawingBow() && Peer.Ranged().DrawingBow();
            if (Ranged.DrawingBow() || Peer.Ranged().DrawingBow() || Local.Mount().IsMounted() || Peer.Mount().IsMounted())
                return false;
            if (!bObserved) return Fail(TEXT("没有在两端同时看到骑射蓄力"));
            Ranged.ServerEndBow(FGHActionEpoch(Local), Request,true,Ranged.ShotOrigin()+Local.GetActorForwardVector()*1000.);
            if (Step == EStep::Mounted)
            {
                if (Local.Health() <= 0 || Peer.Health() <= 0) return Fail(TEXT("强制下车误伤"));
                Request = 0;
                bObserved = false;
                Local.Hands().EquipEntry(GH::Pack::EEntry::Sword);
                Former = &Local;
                Step = EStep::Swap;
                return false;
            }
            if (Local.Health() || Peer.Health()) return false;
            Downed = FGHActionEpoch(Local);
            // 只在本地收弓，模拟倒地时尚未获专服确认的换装。
            if (!Hands.SetHeldEntry(EEntry::Empty)) return Fail(TEXT("未能制造倒地时手持预测偏差"));
            Step = EStep::Respawn;
            return false;
        }

        bool Tick()
        {
            const double Now = FPlatformTime::Seconds();
            if (Now-Started > 80.) return Fail(TEXT("超时"));
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            auto* Local = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
            auto* Session = PC ? PC->FindComponentByClass<UGHJourney>() : nullptr;
            auto* Bag = PC ? PC->FindComponentByClass<UGHInventoryComponent>() : nullptr;
            if (!Local || !Local->GetPlayerState() || !Bag || !Session || World->GetNetMode()!=NM_Client ||
                !Bag->GetSnapshot().Revision || !Local->ControlId() || Local->GetLocalRole()!=ROLE_AutonomousProxy) return false;
            if (Step == EStep::Meet)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                for (auto* Other : TActorRange<AGHPlanetCharacter>(World))
                {
                    if (Other->GetLocalRole()!=ROLE_SimulatedProxy || !Other->GetPlayerState()) continue;
                    bDriver = Local->GetPlayerState()->GetPlayerId() < Other->GetPlayerState()->GetPlayerId();
                    if (!Pair.Ready(*Local,*Other,bDriver)) return false;
                    Partner = Other;
                    Wood = Bag->GetSnapshot().Quantity(Inventory::Wood);
                    return Send(*Session,EGHAction::Open,EStep::Equip);
                }
                return false;
            }
            auto* Peer = Partner.Get();
            if (!Peer) return Fail(TEXT("搭档离开"));
            if (Step == EStep::Swap)
            {
                if (Peer != Local)
                {
                    bObserved |= Peer->HeldItem() == EGHHeldItem::Sword && Peer->Hands().IsCarrying();
                    return false;
                }
                Peer = Former.Get();
                if (!Peer || Peer->GetLocalRole() != ROLE_SimulatedProxy || Peer->ControlId() ||
                    !Local->CanSendInput() || !Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                if (!bObserved) return Fail(TEXT("交换前未收到对方的持剑搬运姿态"));
                if (Peer->HeldItem() == EGHHeldItem::Sword || Peer->Hands().IsCarrying())
                    return Fail(TEXT("原角色转为旁观后仍保留旧预测"));
                Partner = Peer;
                bObserved = false;
                if (Local->HeldItem() != EGHHeldItem::Empty || Local->Hands().IsCarrying() ||
                    Local->Ranged().DrawingBow()) return Fail(TEXT("接管仍保留旁观时的装备姿态"));
                Local->Hands().EquipEntry(GH::Pack::EEntry::Bow);
                Step = EStep::Interrupted;
            }
            if (Pending)
            {
                const auto& Reply = Session->Last();
                if (Pending != Reply.Id || Session->State().Revision < Reply.Revision) return false;
                if (Reply.Result != EGHResult::Success)
                    return Fail(*FString::Printf(TEXT("服务端拒绝操作 %d 结果 %d"),int32(Reply.Action),int32(Reply.Result)));
                Pending = 0;
            }
            const auto* Camp = Session->State().Camp.Get();
            if (!IsValid(Camp)) return false;
            if (Step == EStep::Equip)
            {
                // 先等观察端确认双方空手，再让驾驶端换弓，避免同帧换装吞掉就绪信号。
                if (bDriver && Peer->HeldItem()!=EGHHeldItem::Bow) return false;
                Local->Hands().EquipEntry(GH::Pack::EEntry::Bow);
                if (Peer->HeldItem()!=EGHHeldItem::Bow || Local->HeldItem()!=EGHHeldItem::Bow) return false;
            }
            if (bInterrupt)
            {
                if (Bag->ArrowCount()!=30) return Fail(TEXT("中断扣箭"));
                return Interrupt(*Local,*Peer,*Session);
            }
            auto* Driver = bDriver ? Local : Peer;
            auto& Ranged = Driver->Ranged();
            auto& Seat = Driver->Mount();
            const auto* Beast = Camp->Beast.Get();
            if (Step == EStep::Equip)
            {
                Step = EStep::Summon;
                return bDriver && Send(*Session,EGHAction::Hunt,EStep::Summon);
            }
            if (!IsValid(Beast)) return false;
            const auto Aim = [&]{ return Ranged.ShotDirection(Beast->GetActorLocation()); };
            if (!bDriver)
            {
                if (Bag->ArrowCount()!=30 || Bag->GetSnapshot().Quantity(Inventory::Wood)!=Wood)
                    return Fail(TEXT("扣到了旁观端的材料或箭"));
                if (Ranged.DrawingBow() && Ranged.BowCharge()>.25f)
                {
                    bCrouch |= Driver->bIsCrouched;
                    bMounted |= Seat.IsMounted();
                }
                bTurned |= Seat.IsMounted() && Ranged.BowShots()==2 && Driver->GetVelocity().Size()>100.;
                if (Driver->HeldItem()!=EGHHeldItem::Sword) return false;
                if (!bCrouch || !bMounted || !bTurned || Ranged.BowShots()!=2 || Beast->Health()!=40)
                    return Fail(*FString::Printf(TEXT("旁观端蹲射=%d 骑射=%d 移动=%d 计数=%d 生命=%d"),
                        bCrouch,bMounted,bTurned,Ranged.BowShots(),Beast->Health()));
                UE_LOG(LogTemp,Display,TEXT("NetworkArchery OK driver=0 shots=2 hp=40"));
                return true;
            }
            if (Now < Wait) return false;
            switch (Step)
            {
            case EStep::Summon:
                if (Beast->Health()!=120 || Bag->ArrowCount()!=30) return Fail(TEXT("初始生命或箭袋错误"));
                if (!Ranged.BeginBow(Aim())) return Fail(TEXT("走射无法开弓"));
                Request = Ranged.BowRequest();
                Key(EKeys::W,true);
                Step = EStep::Walk;
                return false;
            case EStep::Walk:
                if (Local->GetVelocity().Size()<50. || Ranged.BowCharge()<.28f) return false;
                Key(EKeys::W,false);
                if (!Ranged.DrawingBow() || !LegsUnchanged(*Local)) return Fail(TEXT("移动中持弓姿态错误"));
                Local->Hands().EquipEntry(GH::Pack::EEntry::Sword);
                if (Ranged.DrawingBow()) return Fail(TEXT("换装未取消拉弓"));
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Beast->GetActorLocation());
                Local->Hands().EquipEntry(GH::Pack::EEntry::Bow);
                Local->Crouch();
                Step = EStep::Crouch;
                return false;
            case EStep::Crouch:
                if (!Local->bIsCrouched) return false;
                if (!Ranged.BeginBow(Aim())) return Fail(TEXT("蹲射无法开弓"));
                Step = EStep::Draw;
                return false;
            case EStep::Draw:
            case EStep::Fire:
            {
                if (!Ranged.DrawingBow()) return Fail(TEXT("蓄力意外取消"));
                Ranged.AimBow(Aim());
                if (!Ranged.DrawingBow()) return Fail(TEXT("目标超出射界"));
                if (Ranged.BowCharge()<1.f) return false;
                // 专服按收包时间计蓄力，留出网络抖动余量后再松手。
                if (!bObserved)
                {
                    PoseTests::CaptureFrame(Step == EStep::Fire ? TEXT("Mounted") : TEXT("Crouch"),true);
                    bObserved = true;
                    Wait = Now+.25;
                    return false;
                }
                bObserved = false;
                if (!LegsUnchanged(*Local)) return Fail(TEXT("上身覆盖下身姿态"));
                const bool Riding = Step == EStep::Fire;
                Request = Ranged.BowRequest();
                Ranged.ReleaseBowAt(Beast->GetActorLocation());
                float Phase;
                FVector Target;
                if (!Ranged.GetUse(Phase,Target) || Ranged.ArrowReady())
                    return Fail(TEXT("松弦回落和冷却未同时开始"));
                Step = Riding ? EStep::Impact : EStep::Hit;
                return false;
            }
            case EStep::Hit:
                Local->UnCrouch();
                if (Local->bIsCrouched || !Ranged.ArrowReady() || Ranged.BowShots()!=1 ||
                    Bag->ArrowCount()!=29 || Beast->Health()!=80) return false;
                // 等正常释放已命中并回写弹药，再重发旧请求，防止重发掩盖松手链路故障。
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Beast->GetActorLocation());
                if (!Ranged.BeginBow(Aim())) return Fail(TEXT("步射后未恢复"));
                Request = Ranged.BowRequest();
                Wait = Now + .35;
                Step = EStep::Sit;
                return false;
            case EStep::Sit:
                if (!Ranged.DrawingBow()) return Fail(TEXT("落座前蓄力丢失"));
                return Send(*Session,EGHAction::Mount,EStep::Mounted);
            case EStep::Mounted:
                if (!Seat.IsMounted() || Ranged.DrawingBow()) return false;
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Beast->GetActorLocation());
                Facing = Local->GetActorForwardVector();
                Local->Hands().EquipEntry(GH::Pack::EEntry::Sword);
                if (Local->HeldItem()!=EGHHeldItem::Bow || Ranged.BeginBow(-Facing) ||
                    Ranged.BeginBow(Local->GetActorUpVector())) return Fail(TEXT("座位武器或角度限制失效"));
                if (!Ranged.BeginBow(Facing)) return Fail(TEXT("骑乘正向无法开弓"));
                // 直接发送越界松弦，绕过本机检查，等待真实的服务端拒绝回收预测。
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Ranged.BowRequest(),true,Ranged.ShotOrigin()-Facing*1000.);
                Step = EStep::Reject;
                return false;
            case EStep::Reject:
                if (Ranged.DrawingBow()) return false;
                if (Ranged.BowShots()!=1 || Bag->ArrowCount()!=29 || !Ranged.BeginBow(Aim()))
                    return Fail(TEXT("越界射击改变状态或无法再次拉弓"));
                Step = EStep::Fire;
                return false;
            case EStep::Impact:
                if (Ranged.BowShots()!=2 || Bag->ArrowCount()!=28 || Beast->Health()!=40 || !Ranged.ArrowReady()) return false;
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Beast->GetActorLocation());
                UE_LOG(LogTemp,Display,TEXT("Archery hit arrows=%d shots=%d hp=%d"),Bag->ArrowCount(),Ranged.BowShots(),Beast->Health());
                if (!Ranged.BeginBow(Facing)) return Fail(TEXT("转向前无法开弓"));
                Request = Ranged.BowRequest();
                Step = EStep::Turn;
                Wait = Now+.35;
                return false;
            case EStep::Turn:
                if (!Ranged.DrawingBow()) return Fail(TEXT("转向前蓄力丢失"));
                Key(EKeys::S,true);
                bMoving = true;
                Step = EStep::Stop;
                return false;
            case EStep::Stop:
                if (Seat.AllowsBow(Facing) || Ranged.DrawingBow()) return false;
                Key(EKeys::S,false);
                bMoving = false;
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Ranged.ShotOrigin()+Facing*1000.);
                return Send(*Session,EGHAction::Dismount,EStep::Refill);
            case EStep::Refill:
            {
                if (Seat.IsMounted()) return false;
                if (Bag->ArrowCount()!=28 || Ranged.BowShots()!=2) return Fail(TEXT("迟到释放重复扣箭"));
                BeforeRefill = Bag->GetSnapshot().Revision;
                if (!ArcheryInput::Tap(EKeys::R)) return Fail(TEXT("R 键未处理"));
                Step = EStep::Roll;
                return false;
            }
            case EStep::Roll:
                if (Bag->ArrowCount()!=30 || Bag->GetSnapshot().Revision == BeforeRefill) return false;
                if (Bag->GetSnapshot().Quantity(Inventory::Wood)!=Wood-1 || Bag->GetSnapshot().Revision != BeforeRefill+1)
                    return Fail(TEXT("补箭未按上限和版本扣木材"));
                Ranged.ServerMakeArrows(FGHActionEpoch(*Local), BeforeRefill);
                // 刚倒车时角色朝车尾，步射复核的是镜头朝向。
                if (!Ranged.BeginBow(Local->GetControlRotation().Vector()))
                    return Fail(TEXT("下车后未恢复步射"));
                UE_LOG(LogTemp,Display,TEXT("Archery refill arrows=%d wood=%d -> %d"),Bag->ArrowCount(),Wood,
                    Bag->GetSnapshot().Quantity(Inventory::Wood));
                Request = Ranged.BowRequest();
                Local->RequestRoll(true);
                Step = EStep::Finish;
                return false;
            case EStep::Finish:
                if (Local->GetTraversal()==EGHTraversal::Roll)
                {
                    bObserved = true;
                    if (Ranged.DrawingBow()) return Fail(TEXT("翻滚未取消"));
                    return false;
                }
                if (!bObserved || !Local->Actions().Allows(EGHMotion::Equip)) return false;
                Ranged.ServerEndBow(FGHActionEpoch(*Local), Request,true,Ranged.ShotOrigin()+Facing*1000.);
                Local->Hands().EquipEntry(GH::Pack::EEntry::Sword);
                if (Bag->ArrowCount()!=30 || Ranged.BowShots()!=2 || Beast->Health()!=40 ||
                    Bag->GetSnapshot().Quantity(Inventory::Wood)!=Wood-1 || Bag->GetSnapshot().Revision != BeforeRefill+1)
                    return Fail(TEXT("最终结算不一致"));
                UE_LOG(LogTemp,Display,TEXT("NetworkArchery OK driver=1 shots=2 hp=40"));
                return true;
            default: return Fail(TEXT("未知阶段"));
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryNetworkTest,"GalaxyHaven.Network.Archery",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArcheryNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::ArcheryTests::FRun>(*this,false);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryInterruptTest,"GalaxyHaven.Network.ArcheryInterrupt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHArcheryInterruptTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::ArcheryTests::FRun>(*this,true);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run]{return Run->Tick();}));
    return true;
}
#endif
