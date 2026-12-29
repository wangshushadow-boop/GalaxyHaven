#include "Animation/GHAnimLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/GHCombatPose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/GHToolPose.h"
#include "Planet/GHWorkPose.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPoseFallbackTest, "GalaxyHaven.Network.PoseFallback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPoseFallbackTest::RunTest(const FString&)
{
    const double Start = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Start]
    {
        using namespace GH::Animation;
        if (FPlatformTime::Seconds() - Start > 45.)
        {
            AddError(TEXT("等待双端落地和 Quinn 姿态超时"));
            return true;
        }
        auto* World = GEngine->GameViewport->GetWorld();
        auto* PC = World ? World->GetFirstPlayerController() : nullptr;
        auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
        if (!Pawn || World->GetNetMode() != NM_Client || !Pawn->GetCharacterMovement()->IsMovingOnGround()) return false;
        const USkeletalMesh* PeerMesh = nullptr;
        for (const auto* Other : TActorRange<AGHPlanetCharacter>(World))
            if (Other->GetLocalRole() == ROLE_SimulatedProxy && Other->GetPlayerState())
                PeerMesh = Other->GetMesh()->GetSkeletalMeshAsset();
        if (!PeerMesh) return false;
        auto& Mesh = *Pawn->GetMesh();
        const auto* Asset = Mesh.GetSkeletalMeshAsset();
        const auto& Original = Mesh.GetComponentSpaceTransforms();
        if (!Asset || !Mesh.GetAnimInstance() || Asset->GetRefSkeleton().GetNum() != Original.Num()) return false;
        const int32 Hand = Mesh.GetBoneIndex(TEXT("hand_r"));
        const int32 Foot = Mesh.GetBoneIndex(TEXT("foot_l"));
        const auto* Quinn = LoadObject<USkeletalMesh>(nullptr,
            TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
        if (!TestTrue(TEXT("本地与远端共用 A6 和 Quinn 骨架"), Asset == PeerMesh &&
            Asset->GetName() == TEXT("SKM_A6") && Quinn && Asset->GetSkeleton() == Quinn->GetSkeleton() &&
            Hand > 0 && Foot > 0)) return true;
        const auto& A = Asset->GetRefSkeleton();
        const auto& B = Quinn->GetRefSkeleton();
        if (!TestEqual(TEXT("A6 与 Quinn 骨骼数量相同"), A.GetRawBoneNum(), B.GetRawBoneNum())) return true;
        for (int32 I = 0; I < A.GetRawBoneNum(); ++I)
        {
            if (!TestTrue(FString::Printf(TEXT("A6 骨骼层级和参考姿势 %s"), *B.GetBoneName(I).ToString()),
                A.GetBoneName(I) == B.GetBoneName(I) && A.GetParentIndex(I) == B.GetParentIndex(I) &&
                A.GetRawRefBonePose()[I].Equals(B.GetRawRefBonePose()[I]))) return true;
        }

        // 只改本次采样副本，不写角色、不改资源文件。另一端从启动起就不加载任何可选片。
        FAnimLibrary Library;
        TestTrue(TEXT("共享关键帧与 UE 逐骨采样一致"), Library.CheckSamples(Mesh));
        const bool bEmpty = FParse::Param(FCommandLine::Get(),TEXT("GHNoPoseClips"));
        const bool bPickup = Library.Has(TEXT("Pickup"));
        const bool bStrike = Library.Has(TEXT("Strike1"));
        if (bEmpty)
            TestFalse(TEXT("无片启动"), bPickup || bStrike || Library.Has(TEXT("Roll")));
        else
        {
            TestTrue(TEXT("已安装的拾取动作可用"), bPickup || !FPackageName::DoesPackageExist(
                TEXT("/Game/Characters/Mannequins/Anims/Construction/GH_Pickup")));
            TestTrue(TEXT("已安装的第一拳可用"), bStrike || !FPackageName::DoesPackageExist(
                TEXT("/Game/Characters/Mannequins/Anims/Combat/GH_Strike1")));
        }

        TArray<FTransform> Pose = Original;
        const auto CheckPose = [&]
        {
            TestTrue(TEXT("动作不改变根骨骼"), Pose[0].Equals(Original[0]));
            TestTrue(TEXT("手部有真实位移"), FVector::Dist(Pose[Hand].GetLocation(),Original[Hand].GetLocation()) > 1.);
        };
        FPoseInput Input;
        Input.Delta = 1.f / 60.f;
        Input.Health = Pawn->Health();
        FGHActionFrame Frame;
        Frame.Motion = EGHMotion::Strike;
        Frame.Combo = 1;
        Frame.Instance = 1;
        Frame.DurationMs = 450;
        Input.Action = UGHActions::Describe(Frame,100);
        Input.Action.Life = Pawn->Actions().Life();
        FPoseTrace Trace;
        FCombatPose Combat;
        Combat.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("按本机真实可用性选片"), (Trace.Clip == TEXT("Strike1")) == bStrike);
        CheckPose();
        const FTransform StrikeFoot = Pose[Foot];
        Pose = Original;
        Pose[Foot].AddToTranslation(FVector(0,0,20));
        Input.Speed = 500.f;
        Trace = {};
        Combat.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("跑动中出拳的脚步只由近战动作决定"), Pose[Foot].Equals(StrikeFoot,.01));
        Input.Speed = 0.f;
        Pose = Original;
        Library.Disable(TEXT("Strike1"));
        TestTrue(TEXT("单段禁用不影响拾取"), Library.Has(TEXT("Pickup")) == bPickup);
        Trace = {};
        Combat.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("缺片走程序拳"), Trace.Clip == TEXT("ProceduralCombat") && Trace.Reason == TEXT("MissingCombatClip"));
        CheckPose();
        Pose = Original;
        Pose.Pop();
        const auto Short = Pose;
        TestFalse(TEXT("骨链不完整时禁止采样"), Library.Blend(Mesh,Pose,TEXT("Pickup"),.4f,1.f,0.f));
        Trace = {};
        Combat.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("缺骨不改姿态"), Trace.Reason == TEXT("InvalidSkeleton") && Pose[Hand].Equals(Short[Hand]));

        GH::Planet::FWorkPose Work;
        GH::Planet::FToolPose Tool;
        Input.Action = {};
        Input.Action.Life = Pawn->Actions().Life();
        Input.Gesture = EGHWorkGesture::Mine;
        Input.GestureId = 1;
        Input.GestureDuration = .65f;
        Input.GestureAge = .3f;
        Pose = Original;
        Trace = {};
        Work.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("营地采矿沿用拾取手势，缺片时保留原姿态"), bPickup ?
            Trace.Clip == TEXT("Pickup") : Trace.Reason == TEXT("MissingClip") && Pose[Hand].Equals(Original[Hand]));
        Input.Gesture = EGHWorkGesture::None;
        Input.bUsing = true;
        Input.Item = EGHHeldItem::Shovel;
        Input.ToolPhase = .4f;
        Input.Target = Mesh.GetComponentTransform().TransformPosition(FVector(0,400,130));
        const auto ApplyTool = [&]
        {
            Pose = Original;
            Trace = {};
            Work.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
            Tool.Apply(Mesh,Pose,Input,Trace);
            CheckPose();
            TestTrue(TEXT("工具动作保留步态"), Pose[Foot].Equals(Original[Foot]));
        };
        ApplyTool();
        TestTrue(TEXT("填土铲使用程序动作"), Trace.Clip.IsNone() && Trace.Weight > 0.f);
        Input.Item = EGHHeldItem::Drill;
        ApplyTool();
        TestTrue(TEXT("稳定钻孔副手握点误差不超过 3 cm"),
            Trace.IKWeight > .99f && Trace.HandErrorCm >= 0 && Trace.HandErrorCm <= 3.f);
        const float Error = Trace.HandErrorCm;

        for (const FName Clip : {FName(TEXT("Pickup")),FName(TEXT("Carry")),FName(TEXT("Place")),FName(TEXT("Roll"))})
            Library.Disable(Clip);
        Input.Item = EGHHeldItem::Empty;
        Input.bUsing = false;
        Input.bCarrying = true;
        Input.Gesture = EGHWorkGesture::Place;
        Input.GestureId = 2;
        Pose = Original;
        Trace = {};
        Work.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("持物放下缺片保留基础姿态"), Trace.Clip.IsNone() &&
            Pose[Hand].Equals(Original[Hand]) && Pose[0].Equals(Original[0]));
        Input.Base = EBase::Roll;
        Trace = {};
        Work.Apply(Mesh,Pose,Input,Resolve(Input),Library,Trace);
        TestTrue(TEXT("翻滚缺片让出程序动作"), Trace.Clip.IsNone() && Trace.Reason == TEXT("MissingClip"));
        UE_LOG(LogTemp,Display,TEXT("NetworkPoseFallback OK empty=%d pickup=%d strike=%d grip_cm=%.3f"),
            bEmpty,bPickup,bStrike,Error);
        return true;
    }));
    return true;
}
#endif
