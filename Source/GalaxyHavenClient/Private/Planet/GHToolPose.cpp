#include "Planet/GHToolPose.h"
#include "Animation/GHCombatPose.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Planet/GHExplorerSuit.h"
#include "Debug/GHDebug.h"
#include "Planet/GHPlanetCharacter.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

namespace GH::Planet
{
    // Quinn 右手食指沿 -X，拇指侧朝 +Z，掌心向 +Y。长柄斜穿掌心，枪和钻机垂直握持。
    FTransform FExplorerSuit::Grip(EGHHeldItem Item)
    {
        if (Item == EGHHeldItem::Sword)
            return FTransform(FRotationMatrix::MakeFromZY(FVector(.295,0.,-.956),-FVector::RightVector).ToQuat(),FVector(-8,3,0),FVector(1.32,1.28,1.09));
        if (Item == EGHHeldItem::Bow)
            // 左手手指沿 +X 向前握住弓把，掌心朝右。弓身沿拇指侧，避免手腕向上折直角。
            return FTransform(FRotationMatrix::MakeFromZY(-FVector::UpVector,-FVector::ForwardVector).ToQuat(),FVector(8,-3,0),FVector(1.35,1.1,1.));
        const double A = FMath::DegreesToRadians(Item == EGHHeldItem::Pickaxe ? 39. :
            Item == EGHHeldItem::Shovel ? 32. : 0.);
        const FVector X(-FMath::Cos(A),0,FMath::Sin(A));
        return FTransform(FRotationMatrix::MakeFromXY(X,-FVector::RightVector).ToQuat(),FVector(-8,3,0));
    }

    namespace
    {
        // 握点相对于肩线中心，依次为向前、向右、向上（厘米）。角度使用当地水平面。
        struct FStroke
        {
            FVector Point;
            double Pitch;
            double Lean;
            double Twist;
            double Weight;
        };

        FStroke SampleStroke(EGHHeldItem Item, double T, double Elevation)
        {
            const auto Ease = [T](double A, double B) { return FMath::SmoothStep(A,B,T); };
            switch (Item)
            {
            case EGHHeldItem::Pickaxe:
            {
                // 右肩蓄力，镐头加速下落，触底后短暂回弹。
                const double Raise = Ease(0.,.33), Down = Ease(.34,.57), Bounce = Ease(.57,.70);
                return {{25.-14.*Raise+32.*Down-8.*Bounce, 22.-12.*Down, -8.+39.*Raise-53.*Down+8.*Bounce},
                    43.+77.*Raise-122.*Down+15.*Bounce+Elevation*.38, -7.*Raise+32.*Down-14.*Bounce,
                    22.*Raise-43.*Down+10.*Bounce, Ease(0.,.26)*(1.-Ease(.69,1.))};
            }
            case EGHHeldItem::Shovel:
            {
                // 压铲、回收、扬土，左手沿长柄前段托举。
                const double Scoop = Ease(.12,.38), Lift = Ease(.38,.59), Toss = Ease(.57,.76);
                return {{20.+10.*Scoop-14.*Lift+17.*Toss, 16.+6.*Lift-14.*Toss, -18.-16.*Scoop+16.*Lift+20.*Toss},
                    -18.-18.*Scoop+28.*Lift+33.*Toss+Elevation*.23, 9.+22.*Scoop-22.*Lift-10.*Toss,
                    14.*Scoop-31.*Toss, Ease(0.,.20)*(1.-Ease(.75,1.))};
            }
            case EGHHeldItem::Drill:
            {
                const double Drive = Ease(.12,.31)*(1.-Ease(.72,.88));
                const double Shake = FMath::Sin(T*2.*UE_PI*17.)*Drive;
                return {{21.+13.*Drive+1.1*Shake, 10., -12.+7.*Drive+.55*Shake+Elevation*.32},
                    Elevation+1.6*Shake, 6.+11.*Drive, -9., Ease(0.,.18)*(1.-Ease(.81,1.))};
            }
            default:
            {
                // 短促后坐和较慢回正，枪口抬升与双臂回缩共用一次脉冲。
                const double Kick = Ease(.21,.31)*(1.-Ease(.31,.63));
                return {{47.-12.*Kick, 7., 1.+6.*Kick+Elevation*.56}, Elevation+19.*Kick,
                    6.-11.*Kick, -12., Ease(0.,.21)*(1.-Ease(.67,1.))};
            }
            }
        }

        // 沿掌心方向逐节握拢，保留动画原有的手指张角。手腕和工具插槽都不移动。
        void CloseGrip(const FReferenceSkeleton& Bones, TArray<FTransform>& Pose, bool bGun, int32 Hand,
            TConstArrayView<int32> Tips)
        {
            if (Hand == INDEX_NONE) return;
            const FVector Axis = Pose[Hand].GetRotation().GetAxisZ();
            for (int32 I = 0; I < Tips.Num(); ++I)
            {
                const int32 Last = Tips[I];
                if (Last == INDEX_NONE) continue;
                const int32 Mid = Bones.GetParentIndex(Last);
                if (Mid <= 0) continue;
                const int32 First = Bones.GetParentIndex(Mid);
                if (First <= 0) continue;
                const double Strength = I == 0 && bGun ? .35 : 1.;
                const FTransform TipLocal = Pose[Last].GetRelativeTransform(Pose[Mid]);
                const FTransform MidLocal = Pose[Mid].GetRelativeTransform(Pose[First]);
                const auto Curl = [&](int32 Id, double Degrees)
                {
                    Pose[Id].SetRotation(FQuat(Axis,-FMath::DegreesToRadians(Degrees*Strength))*Pose[Id].GetRotation());
                };
                Curl(First,32.);
                Pose[Mid] = MidLocal * Pose[First];
                Curl(Mid,42.);
                Pose[Last] = TipLocal * Pose[Mid];
                Curl(Last,18.);
            }
        }

        struct FArm
        {
            int32 Upper, Lower, Hand;
            FQuat UpperRot, LowerRot, HandRot;

            // 用当前步态的骨长解两段手臂，肘部向身体外侧弯曲，超出臂展时只限制目标。
            void Solve(TConstArrayView<FTransform> Pose, const FTransform& Shoulder, FVector Wrist, FVector Pole)
            {
                const FVector Origin = Shoulder.GetLocation();
                const FVector UpperAxis = Pose[Lower].GetLocation() - Pose[Upper].GetLocation();
                const FVector LowerAxis = Pose[Hand].GetLocation() - Pose[Lower].GetLocation();
                const double A = UpperAxis.Size(), B = LowerAxis.Size();
                const FVector Dir = (Wrist-Origin).GetSafeNormal();
                const double D = FMath::Clamp((Wrist-Origin).Size(),FMath::Abs(A-B)+.1,A+B-.35);
                const double Along = (A*A-B*B+D*D)/(2.*D);
                const FVector Bend = FVector::VectorPlaneProject(Pole,Dir).GetSafeNormal();
                const FVector Elbow = Dir*Along + Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
                const FQuat UpperSwing = FQuat::FindBetweenVectors(UpperAxis,Elbow);
                UpperRot = UpperSwing * Pose[Upper].GetRotation();
                const FQuat LowerSwing = FQuat::FindBetweenVectors(UpperSwing.RotateVector(LowerAxis),Dir*D-Elbow);
                LowerRot = LowerSwing * UpperSwing * Pose[Lower].GetRotation();
            }

            void Apply(const FReferenceSkeleton& Bones, TArray<FTransform>& Pose, FQuat Rotation) const
            {
                const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
                for (int32 I = Upper; I < Pose.Num(); ++I)
                {
                    const int32 Parent = Bones.GetParentIndex(I);
                    if (I != Upper && Parent < Upper) continue;
                    if (I != Upper) Pose[I] = Base[I].GetRelativeTransform(Base[Parent])*Pose[Parent];
                    if (I == Upper) Pose[I].SetRotation(UpperRot);
                    if (I == Lower) Pose[I].SetRotation(LowerRot);
                    if (I == Hand) Pose[I].SetRotation(Rotation);
                }
            }
        };
    }

    // 先摆好持剑站姿或步态，出刀时由整套全身动画接管，不在攻击片上叠加摆臂。
    void FToolPose::PrepareSword(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
        const Animation::FPoseInput& Input, const Animation::FPosePlan& Plan)
    {
        const bool Carry = Input.Item == EGHHeldItem::Sword && Input.Base == Animation::EBase::Travel &&
            Plan.Upper != Animation::EUpper::Gesture;
        if (!Carry || SwordLife != Input.Action.Life)
        {
            SwordLife = Input.Action.Life;
            Stride = 0.;
        }
        if (!Carry) return;
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        const int32 ChestIndex = Bones.FindBoneIndex(TEXT("spine_05"));
        const int32 Ribcage = Bones.FindBoneIndex(TEXT("spine_03"));
        const int32 LeftFoot = Bones.FindBoneIndex(TEXT("foot_l"));
        const int32 RightFoot = Bones.FindBoneIndex(TEXT("foot_r"));
        FArm Right{Bones.FindBoneIndex(TEXT("upperarm_r")),Bones.FindBoneIndex(TEXT("lowerarm_r")),
            Bones.FindBoneIndex(TEXT("hand_r"))};
        if (Pose.Num() != Bones.GetNum() || Ribcage <= 0 || ChestIndex <= 0 ||
            Right.Upper <= 0 || Right.Lower <= 0 || Right.Hand <= 0) return;

        Stride = FMath::FInterpTo(Stride,double(Input.Speed),Input.Delta,12.);
        const double Walk = FMath::SmoothStep(12.,200.,Stride);
        const double Run = FMath::SmoothStep(340.,640.,Stride);
        // 待机沿用空手动画的肩、肘和腕位置。呼吸只带动胸廓和双臂，脚底与骨盆保持原位。
        if (Walk < 1. && Input.bLegs)
        {
            const double Breath = FMath::Sin(Mesh.GetWorld()->GetTimeSeconds() * (2.*UE_PI/4.)) * (1.-Walk);
            const FVector Rise(0,.16*Breath,.38*Breath);
            for (int32 I = Ribcage; I < Pose.Num(); ++I)
                if (I == Ribcage || Bones.BoneIsChildOf(I,Ribcage)) Pose[I].AddToTranslation(Rise);
        }

        Right.UpperRot = Pose[Right.Upper].GetRotation();
        Right.LowerRot = Pose[Right.Lower].GetRotation();
        double Swing = 0.;
        if (Walk > 0.)
        {
            // 仅移动时让持剑臂随步伐后收，停步时平滑恢复原来的自然垂臂。
            if (LeftFoot > 0 && RightFoot > 0)
                Swing = FMath::Clamp((Pose[LeftFoot].GetLocation().Y-Pose[RightFoot].GetLocation().Y)/72.,-1.,1.);
            const FVector Low(-32.-4.*Run,-4.-10.*Run+Swing*(7.+5.*Run),-45.+7.*Run);
            Right.Solve(Pose,Pose[Right.Upper],Pose[ChestIndex].GetLocation()+Low,FVector(-.55,-1.,-.42));
            Right.UpperRot = FQuat::Slerp(Pose[Right.Upper].GetRotation(),Right.UpperRot,Walk);
            Right.LowerRot = FQuat::Slerp(Pose[Right.Lower].GetRotation(),Right.LowerRot,Walk);
        }

        // +Y 朝前，-X 为角色右侧。剑尖垂向右腿外侧，随步速略微抬起，贴地时再由接触修正让开。
        const double Outward = FMath::DegreesToRadians(16.+11.*Walk+8.*Run-4.*Swing*Walk);
        const double Down = FMath::DegreesToRadians(57.-9.*Walk-8.*Run-3.*Swing*Walk);
        const FVector Heading(-FMath::Sin(Outward),FMath::Cos(Outward),0.);
        const FVector Axis = Heading*FMath::Cos(Down)-FVector::UpVector*FMath::Sin(Down);
        const auto Blade = FRotationMatrix::MakeFromZX(-Axis,FVector::UpVector).ToQuat();
        const auto Grip = FExplorerSuit::Grip(EGHHeldItem::Sword).GetRotation();
        Right.Apply(Bones,Pose,Blade*Grip.Inverse());
    }

    void FToolPose::Weapon(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
        const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace)
    {
        const bool Bow = Input.Item == EGHHeldItem::Bow;
        auto* Arrow = Bow ? Mesh.GetOwner()->FindComponentByTag<UMeshComponent>(TEXT("NockedArrow")) : nullptr;
        auto* Upper = Bow ? Mesh.GetOwner()->FindComponentByTag<UDynamicMeshComponent>(TEXT("UpperString")) : nullptr;
        auto* Lower = Bow ? Mesh.GetOwner()->FindComponentByTag<UDynamicMeshComponent>(TEXT("LowerString")) : nullptr;
        const bool Active = (Input.Base == Animation::EBase::Travel || (Bow && Input.Base == Animation::EBase::Mounted)) &&
            Trace.Plan.Upper != Animation::EUpper::Gesture;
        const auto& Frame = Input.Action.Frame;
        const bool Strike = !Bow && (Frame.Motion == EGHMotion::Strike || Frame.Motion == EGHMotion::Heavy);
        if (!Bow)
        {
            // 剑身沿模型 -Z，刃口在 ±Y。只绕剑柄转动模型，避免把手腕也拧转 90 度。
            // 随战斗姿势的权重还原原片握法，缺片时的程序挥剑直接使用原握法。
            if (auto* Sword = Mesh.GetOwner()->FindComponentByTag<UMeshComponent>(TEXT("KnightSword")))
            {
                const double Carry = Active && (!Strike || Trace.bSwordSequence) ? 1.-Trace.Weight : 0.;
                const FQuat Roll(FVector::UpVector,.5*UE_PI*Carry);
                Sword->SetRelativeRotation(FExplorerSuit::Grip(EGHHeldItem::Sword).GetRotation()*Roll);
            }
        }
        if (!Active)
        {
            if (Arrow) Arrow->SetVisibility(false);
            if (Upper) Upper->SetVisibility(false);
            if (Lower) Lower->SetVisibility(false);
            AimAngles.Reset();
            return;
        }
        const auto& Bones = Mesh.GetSkeletalMeshAsset()->GetRefSkeleton();
        if (!Bow && Trace.bSwordSequence)
        {
            AimAngles.Reset();
            CloseGrip(Bones,Pose,false,HandR,Tips);
            return;
        }
        const FVector Center = Pose[Chest].GetLocation();
        const FQuat AttackFacing = Strike ? Animation::FCombatPose::Facing(Mesh,Frame,Trace.Phase) : FQuat::Identity;
        const FVector Up = FVector::UpVector, Front = AttackFacing.GetAxisY(), Side = -AttackFacing.GetAxisX();
        float T = Strike ? Trace.Phase : Bow && Input.bUsing ? Input.ToolPhase : 0.f;
        if (Strike && Frame.BeginMs>0 && Frame.DurationMs>Frame.BeginMs)
        {
            if (LastSwing!=Frame.OriginPress || LastCombo!=Frame.Combo)
            {
                SwordPeak = float(GH::Debug::Read(Mesh.GetWorld(),Frame.Combo==2 ?
                    EGHParam::SwordReversePeak : EGHParam::SwordForwardPeak));
                LastSwing = Frame.OriginPress;
                LastCombo = Frame.Combo;
            }
            const float Peak = float(Frame.BeginMs)/Frame.DurationMs;
            T = T<Peak ? SwordPeak*T/Peak : SwordPeak+(1.f-SwordPeak)*(T-Peak)/(1.f-Peak);
        }
        const auto Ease = [T](float A,float B){ return FMath::SmoothStep(A,B,T); };
        const auto Grip = FExplorerSuit::Grip(Input.Item);
        const auto Arm = [&](bool Left,FVector Goal,FQuat Rotation,FVector Pole)
        {
            FArm Chain = Left ? FArm{UpperL,LowerL,HandL} : FArm{UpperR,LowerR,HandR};
            Chain.Solve(Pose,Pose[Chain.Upper],Goal,Pole);
            Chain.Apply(Bones,Pose,Rotation);
        };
        if (!Bow)
        {
            AimAngles.Reset();
            if (!Strike)
            {
                Trace.Clip = TEXT("KnightSword");
            }
            else
            {
                const bool Light = Frame.Motion == EGHMotion::Strike;
                const double Raise = Light ? Ease(0,.14f)*(1.-Ease(.14f,.42f)) : 0.;
                const double Cut = Light ? Ease(.12f,.45f)*(1.-Ease(.5f,1.f)) : 0.;
                const double Across = Frame.Combo == 2 ? -1. : 1.;
                const double Angle = .94*(1.-FMath::Max(Raise,Cut)) + Across*(.98*Raise-1.20*Cut);
                const FVector Axis = (Front*FMath::Cos(Angle) + Side*FMath::Sin(Angle) +
                    Up*(.67+Raise*1.06-Cut*1.05)).GetSafeNormal();
                FQuat BladeRotation = FRotationMatrix::MakeFromZY(-Axis,Up).ToQuat();
                FVector Goal = Center+Front*(22.+17.*Cut)+Side*(25.+Across*(15.*Raise-36.*Cut))+Up*(-28.+51.*Raise+16.*Cut);
                if (Frame.Motion == EGHMotion::Heavy)
                {
                    // 仅在重击原片缺失时按本次出招快照生成挥剑轨迹。
                    const double Age = Trace.Phase * Frame.DurationMs;
                    const double Contact = Frame.BeginMs, End = Frame.EndMs;
                    const double Wind = Frame.SwordWind / 255.;
                    const double Ready = Contact*.42*(1.-Wind);
                    const double RaiseSword = Ready > 0. ? FMath::Lerp(Wind,1.,FMath::SmoothStep(0.,Ready,Age)) : 1.;
                    const double Drop = FMath::SmoothStep(Ready,Contact,Age);
                    const double Follow = FMath::SmoothStep(Contact,End,Age);
                    const double Lift = RaiseSword * (1. - FMath::SmoothStep(End,double(Frame.DurationMs),Age));
                    const double Arc = 2.1*(1.-Drop) - .78*Follow;
                    const FVector Chop = Front*FMath::Cos(Arc) + Up*FMath::Sin(Arc);
                    const FVector Hand = Center+Front*(12.+43.*Drop-15.*Follow)+Side*(26.-16.*Drop)+Up*(46.-42.*Drop-26.*Follow);
                    Goal = FMath::Lerp(Goal,Hand,Lift);
                    // 以身体横轴约束手腕，剑刃经过竖直方向时不会翻腕。
                    BladeRotation = FQuat::Slerp(BladeRotation,FRotationMatrix::MakeFromZX(-Chop,-Side).ToQuat(),Lift);
                }
                if (Light && T<.5f)
                {
                    // 剑刃越过正前方时顺势伸肘。按当前骨长限制握点，只在切出阶段伸展，收剑不二次前探。
                    const FVector Shoulder = Pose[UpperR].GetLocation();
                    const FVector Elbow = Pose[LowerR].GetLocation();
                    const double Reach = FVector::Distance(Shoulder,Elbow)+FVector::Distance(Elbow,Pose[HandR].GetLocation());
                    const double Remaining = FMath::Max(0.,Reach-(Goal-Shoulder).Dot(Front));
                    Goal += Front*(Remaining*4.*Cut*(1.-Cut));
                }
                Arm(false,Goal,BladeRotation*Grip.GetRotation().Inverse(),Side-Up*.85);
                Trace.Clip = TEXT("KnightSword");
            }
            CloseGrip(Bones,Pose,false,HandR,Tips);
            return;
        }

        const auto& Hands = CastChecked<AGHPlanetCharacter>(Mesh.GetOwner())->Hands();
        const auto Read = [&Mesh](EGHParam Id){ return GH::Debug::Read(Mesh.GetWorld(),Id); };
        const bool Drawing = Hands.DrawingBow();
        const float Charge = Hands.BowCharge();
        const float Snap = float(Read(EGHParam::BowSnap)*.01);
        const float Raised = FMath::SmoothStep(0.f,float(Read(EGHParam::BowRaise)*.01),Charge);
        // 点射松弦从当时的举弓进度接续，不能一帧跳到满蓄。右键保持时只回弹弓弦。
        const float Recovery = FMath::Lerp(Raised,1.f,Ease(0.f,Snap)) * (1.f-Ease(Snap,1.f));
        const double Draw = FMath::Max(Hands.BowSightWeight(),Drawing ? Raised : Input.bUsing ? Recovery : 0.f);
        const FVector Aim = Mesh.GetComponentTransform().InverseTransformVectorNoScale(Hands.BowPoseDirection());
        // 转身尚未跟上镜头时，限制上身侧转。按角度插值，避免反向向量相消后弓身翻转。
        const double Yaw = FMath::Clamp(FMath::Atan2(Aim.Dot(Side),Aim.Dot(Front)),-UE_HALF_PI,UE_HALF_PI);
        const FVector2D Angles(Yaw,FMath::Atan2(Aim.Z,Aim.Size2D()));
        if (!AimAngles || Draw == 0.) AimAngles = Angles;
        else AimAngles = FMath::Vector2DInterpTo(*AimAngles,Angles,Input.Delta,float(Read(EGHParam::BowAimInterp)));
        const double Heading = FMath::Lerp(FMath::DegreesToRadians(-55.),AimAngles->X,Draw);
        const double Pitch = AimAngles->Y*Draw;
        const FVector Direction = (Front*FMath::Cos(Heading)+Side*FMath::Sin(Heading))*FMath::Cos(Pitch)+Up*FMath::Sin(Pitch);
        const FVector Lateral = Up.Cross(Direction).GetSafeNormal(UE_SMALL_NUMBER,Side);
        // 将开肩角分给胸椎各节，颈部抵消实际开肩量，保留下身和座位基姿。
        if (Draw > 0.)
        {
            const double Open = FMath::DegreesToRadians(Read(EGHParam::BowOpen));
            const double Limit = FMath::DegreesToRadians(Read(EGHParam::BowTurn));
            const double Turn = FMath::Clamp(AimAngles->X+Open,-Limit,Limit)*Draw;
            const int32 Mid = Bones.GetParentIndex(Chest);
            const FQuat Step(Up,Turn/3.);
            const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
            for (int32 I = Spine; I < Pose.Num(); ++I)
            {
                const int32 Parent = Bones.GetParentIndex(I);
                if (I != Spine && Parent < Spine) continue;
                if (I != Spine) Pose[I] = Base[I].GetRelativeTransform(Base[Parent])*Pose[Parent];
                if (I == Spine || I == Mid || I == Chest) Pose[I].SetRotation(Step*Pose[I].GetRotation());
                if (I == Neck) Pose[I].SetRotation(FQuat(Up,AimAngles->X*Draw-Turn)*Pose[I].GetRotation());
            }
        }
        const FQuat Facing = FQuat(Direction,-.25*(1.-Draw))*FRotationMatrix::MakeFromYZ(-Direction,Up).ToQuat();
        const FQuat Wrist = Facing*Grip.GetRotation().Inverse();
        const FVector Palm = Center+Front*25.-Side*40.-Up*14.;
        // BowReach 量到手腕，弓把在掌心。箭尾在脸的右侧，避免拉弦手横穿头颈。
        const FVector Drawn = Pose[Chest].GetLocation()+Direction*(Read(EGHParam::BowReach)+Grip.GetLocation().X)+Lateral*12.+Up*9.;
        const FVector Offset = Direction*Read(EGHParam::BowGripY)+Up*Read(EGHParam::BowGripZ);
        Arm(true,FMath::Lerp(Palm,Drawn,Draw)+Offset-Wrist.RotateVector(Grip.GetLocation()),Wrist,-Side-Up*.85);
        CloseGrip(Bones,Pose,false,HandL,LeftTips);

        // 以解算后真实握点为准，弦、箭尾和右手共用一个搭箭点。松弦比右手回落快。
        const FTransform Held = Grip * Pose[HandL];
        const FVector Rest = Held.TransformPosition(FVector(-2.,17.7,5.));
        const double Pull = Drawing || Input.bUsing ? Read(EGHParam::BowPull)*Charge : 0.;
        // 逻辑出箭点和模型搭箭点不重合。让搭在弦上的箭也指向准星选中的同一世界点。
        FVector ArrowAxis = Direction;
        if (const FVector* Point = Hands.BowSightPoint(); Draw > 0. && Point)
        {
            const FVector ToPoint = Mesh.GetComponentTransform().InverseTransformPosition(*Point) - Rest;
            // 贴墙或转身时目标可能已在握点后方，避免箭和拉弦手翻向身体。
            if (ToPoint.Dot(Direction) > 20.)
                ArrowAxis = FMath::Lerp(Direction,ToPoint.GetSafeNormal(),Draw).GetSafeNormal();
        }
        const FVector Nock = Rest-ArrowAxis*Pull*(Drawing ? 1. : 1.-Ease(0,Snap));
        // 拉弦肘沿射线外侧展开，前臂向内收。松弦后手稍停，再随弓弦回到待射位置。
        const double Tension = Drawing ? 1. : Input.bUsing ? 1.-Ease(Snap,1.f) : 0.;
        const FVector WristAxis = -ArrowAxis+Lateral*(.6*Charge*Tension);
        const auto RightWrist = FQuat::Slerp(FRotationMatrix::MakeFromXZ(Up,Front).ToQuat(),
            FRotationMatrix::MakeFromXZ(WristAxis,Up).ToQuat(),Draw);
        const FVector GripPoint(-8.,3.,0.);
        const FVector Pinch = Rest-ArrowAxis*(Pull*Tension)-RightWrist.RotateVector(GripPoint);
        const FVector Elbow = FMath::Lerp(Side-Up*.85,Lateral-Direction*.45+Up*.05,Draw);
        Arm(false,FMath::Lerp(Center+Front*11.+Side*21.-Up*49.,Pinch,Draw),RightWrist,Elbow);
        CloseGrip(Bones,Pose,false,HandR,Tips);
        Trace.Clip = TEXT("LongBow");
        Trace.Phase = Drawing ? Charge : T;
        Trace.Weight = float(Draw);
        Trace.IKWeight = float(Draw);
        if (Drawing && Draw >= .999)
            Trace.HandErrorCm = FVector::Dist(Pose[HandR].TransformPosition(GripPoint),Nock);
        const auto Stretch = [&](UDynamicMeshComponent* Strand,double Z)
        {
            if (!Strand) return;
            const FVector Span = Held.TransformPosition(FVector(0,17.7,Z))-Nock;
            Strand->SetRelativeTransform(FTransform(Span.Rotation(),Nock,FVector(Span.Size(),1.,1.)));
            Strand->SetVisibility(true);
        };
        Stretch(Upper,84.);
        Stretch(Lower,-84.);
        if (!Arrow) return;
        Arrow->SetRelativeLocationAndRotation(Nock,FRotationMatrix::MakeFromXZ(ArrowAxis,Up).ToQuat());
        Arrow->SetVisibility(!Input.bUsing && Hands.ArrowReady());
    }

    void FToolPose::TraceBlade(USkeletalMeshComponent& Mesh, const TArray<FTransform>& Pose,
        const Animation::FPoseInput& Input, const Animation::FPoseTrace& Trace) const
    {
        const auto& Frame = Input.Action.Frame;
        if (!bReady || !Pose.IsValidIndex(HandR) || Trace.Plan.Upper != Animation::EUpper::Combat) return;
        if (Frame.Motion == EGHMotion::Charge)
        {
            const int64 FullAge = Input.Action.HeldMs - Frame.Timing.FullMs;
            if (!Frame.PressId || FullAge < 0 || FullAge >= UGHImpactRouter::ChargeFlashMs) return;
        }
        else
        {
            if (Frame.Motion != EGHMotion::Strike && Frame.Motion != EGHMotion::Heavy) return;
            // 等握姿混入后再记录，避免把抬手切换的第一帧画成反向剑光。
            const float Age = Trace.Phase * Frame.DurationMs;
            if (Age < FMath::Max(25,Frame.BeginMs-110) || Age > Frame.EndMs+65) return;
        }
        auto* Pawn = CastChecked<AGHPlanetCharacter>(Mesh.GetOwner());
        if (auto* FX = Mesh.GetWorld()->GetSubsystem<UGHImpactRouter>())
        {
            const auto* Model = Pawn->FindComponentByTag<UMeshComponent>(TEXT("KnightSword"));
            const auto* Sword = Cast<UStaticMeshComponent>(Model);
            const UStaticMesh* Asset = Sword ? Sword->GetStaticMesh().Get() : nullptr;
            const double End = Asset ? Asset->GetBoundingBox().Min.Z : -94.;
            const auto Grip = Model ? Model->GetRelativeTransform() : FExplorerSuit::Grip(Input.Item);
            const auto Blade = Grip*Pose[HandR]*Mesh.GetComponentTransform();
            FX->Blade(*Pawn,Input.Action,Blade.TransformPosition(FVector(0,0,-10.)),
                Blade.TransformPosition(FVector(0,0,End)));
        }
    }

    void FToolPose::Apply(USkeletalMeshComponent& Mesh, TArray<FTransform>& Pose,
        const Animation::FPoseInput& Input, Animation::FPoseTrace& Trace)
    {
        auto* Asset = Mesh.GetSkeletalMeshAsset();
        if (!Asset || Pose.Num() != Asset->GetRefSkeleton().GetNum()) return;
        const auto& Bones = Asset->GetRefSkeleton();
        if (Cached.Get() != Asset)
        {
            Cached = Asset;
            Spine = Mesh.GetBoneIndex(TEXT("spine_03"));
            Chest = Mesh.GetBoneIndex(TEXT("spine_05"));
            Neck = Mesh.GetBoneIndex(TEXT("neck_01"));
            UpperR = Mesh.GetBoneIndex(TEXT("upperarm_r"));
            LowerR = Mesh.GetBoneIndex(TEXT("lowerarm_r"));
            HandR = Mesh.GetBoneIndex(TEXT("hand_r"));
            UpperL = Mesh.GetBoneIndex(TEXT("upperarm_l"));
            LowerL = Mesh.GetBoneIndex(TEXT("lowerarm_l"));
            HandL = Mesh.GetBoneIndex(TEXT("hand_l"));
            static const FName Names[] = {TEXT("index_03_r"),TEXT("middle_03_r"),TEXT("ring_03_r"),TEXT("pinky_03_r")};
            for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I) Tips[I] = Bones.FindBoneIndex(Names[I]);
            static const FName Left[] = {TEXT("index_03_l"),TEXT("middle_03_l"),TEXT("ring_03_l"),TEXT("pinky_03_l")};
            for (int32 I = 0; I < UE_ARRAY_COUNT(Left); ++I) LeftTips[I] = Bones.FindBoneIndex(Left[I]);
            bReady = Spine > 0 && Chest > 0 && Neck > 0 && UpperR > 0 && LowerR > 0 && HandR > 0 &&
                UpperL > 0 && LowerL > 0 && HandL > 0 && Bones.GetParentIndex(HandR) == LowerR &&
                Bones.GetParentIndex(HandL) == LowerL && Bones.GetParentIndex(LowerR) == UpperR &&
                Bones.GetParentIndex(LowerL) == UpperL;
        }
        if (!bReady)
        {
            Trace.Reason = TEXT("ToolSkeleton");
            return;
        }
        const auto Item = Input.Item;
        if (Item == EGHHeldItem::Bow || Item == EGHHeldItem::Sword)
        {
            Weapon(Mesh,Pose,Input,Trace);
            return;
        }
        CloseGrip(Bones,Pose,Item == EGHHeldItem::BlockGun,HandR,Tips);
        if (!Input.bUsing || Trace.Clip == TEXT("Mine")) return;
        const auto* Pawn = Cast<AGHPlanetCharacter>(Mesh.GetOwner());
        if (!Pawn) return;
        const float Phase = Input.ToolPhase;
        const FVector Target = Input.Target;
        FArm Right{UpperR,LowerR,HandR};
        FArm Left{UpperL,LowerL,HandL};
        const FVector Center = Pose[Chest].GetLocation();
        const FVector Aim = Mesh.GetComponentTransform().InverseTransformPosition(Target) - Center;
        const double Elevation = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(Aim.Z,Aim.Size2D())),-50.,40.);
        const double Yaw = FMath::Clamp(FMath::Atan2(-Aim.X,Aim.Y),-1.12,1.12);
        const FVector Up = FVector::UpVector;
        const FVector Forward = FQuat(Up,Yaw).RotateVector(FVector::RightVector);
        const FVector Side = Up ^ Forward;
        const FStroke Key = SampleStroke(Item,Phase,Elevation);
        const bool bPick = Item == EGHHeldItem::Pickaxe;
        const bool bShovel = Item == EGHHeldItem::Shovel;
        const bool bDrill = Item == EGHHeldItem::Drill;
        const double W = Key.Weight;
        const float Strength = GH::Debug::Read(Mesh.GetWorld(),EGHParam::AnimToolIKWeight);
        const float Correction = GH::Debug::Read(Mesh.GetWorld(),EGHParam::AnimCorrectionMs);
        IK = IK < 0 || Correction <= 0 ? Strength :
            FMath::FInterpConstantTo(IK,Strength,Input.Delta,1000.f/Correction);
        Trace.Phase = Phase;
        Trace.Weight = W;
        Trace.IKWeight = bPick ? 0.f : float(W)*IK;
        const FVector Palm = Center + Forward*Key.Point.X + Side*Key.Point.Y + Up*Key.Point.Z;
        const double Pitch = FMath::DegreesToRadians(Key.Pitch);
        const FVector Facing = FQuat(Up,bShovel ? -.40 : -.08).RotateVector(Forward);
        const FVector Axis = Facing*FMath::Cos(Pitch) + Up*FMath::Sin(Pitch);
        const FQuat Tool = FRotationMatrix::MakeFromXY(Axis,Up ^ Facing).ToQuat();
        const FTransform Handle = FExplorerSuit::Grip(Item);
        Right.HandRot = Tool * Handle.GetRotation().Inverse();
        const FVector RightGoal = Palm - Right.HandRot.RotateVector(Handle.GetLocation());
        Left.HandRot = FRotationMatrix::MakeFromXY(Axis,-Tool.GetAxisZ()).ToQuat();
        const FVector Support = Palm + Axis*(bShovel ? 20. : bDrill ? 13. : 4.) - Side*(bShovel ? 0. : 4.);
        const FVector LeftGoal = bPick ? Center + Forward*(30.+Key.Point.Z*.35)-Side*25.-Up*22. :
            Support - Left.HandRot.RotateVector(FVector(8,-3,0));

        const FQuat Twist(Up,(Yaw*.79+FMath::DegreesToRadians(Key.Twist))*W);
        const FQuat Lean(Side,FMath::DegreesToRadians(Key.Lean)*W);
        const FQuat SpineTurn = Lean*Twist;
        // 逐级保留原动画的局部变换。只改躯干和双臂旋转，腿部、根、胶囊与命中射线保持原样。
        const TArray<FTransform,TInlineAllocator<192>> Base(Pose);
        for (int32 I = Spine; I < Pose.Num(); ++I)
        {
            const int32 Parent = Bones.GetParentIndex(I);
            if (I != Spine && Parent < Spine) continue;
            auto& Bone = Pose[I];
            Bone = Base[I].GetRelativeTransform(Base[Parent]) * Pose[Parent];
            if (I == Spine) Bone.SetRotation(SpineTurn * Bone.GetRotation());
            else if (I == Neck)
            {
                const FQuat Look = FQuat(Side,-FMath::DegreesToRadians(Elevation*.55)*W)*FQuat(Up,Yaw*W);
                Bone.SetRotation(Look * Base[I].GetRotation());
            }
            else
            {
                const bool bRight = I == Right.Upper || I == Right.Lower || I == Right.Hand;
                FArm& Arm = bRight ? Right : Left;
                const double Alpha = bRight || bPick ? W : W * IK;
                if (I == Arm.Upper)
                {
                    const bool bLongHandle = bRight && (bPick || bShovel);
                    const FVector Pole = Side*(bRight ? .8 : -.8) - (bLongHandle ? Up*.4+Forward*.85 : Up+Forward*.4);
                    Arm.Solve(Base,Bone,bRight ? RightGoal : LeftGoal,Pole);
                    Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.UpperRot,Alpha));
                }
                else if (I == Arm.Lower) Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.LowerRot,Alpha));
                else if (I == Arm.Hand && (bRight || !bPick))
                    Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(),Arm.HandRot,Alpha));
            }
        }
        if (!bPick && Trace.IKWeight > 0)
        {
            const FVector Contact = Pose[Left.Hand].TransformPosition(FVector(8,-3,0));
            const FTransform Actual = Handle * Pose[Right.Hand];
            const FVector GripPoint = Actual.GetLocation() + Actual.GetRotation().RotateVector(
                Tool.UnrotateVector(Support - Palm));
            Trace.HandErrorCm = FVector::Dist(Contact,GripPoint);
        }
        if (bDrill)
        {
            if (auto* Bit = Pawn->FindComponentByTag<UDynamicMeshComponent>(TEXT("DrillBit")))
                Bit->SetRelativeRotation(FQuat(FVector::ForwardVector, 12.*UE_PI*FMath::SmoothStep(.09, .89, double(Phase))));
        }
    }
}
