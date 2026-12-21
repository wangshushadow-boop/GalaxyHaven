#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "BuildingNetworkChecks.h"
#include "Building/GHBlockTypes.h"
#include "Building/GHBlueprintComponent.h"
#include "Tests/GHSlateTest.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

namespace GH::Building::FreeBuildTest
{
    enum class EScene { Snap, Free, Levels, Replay, Rebuild, ThreeStorey, House, OpenHeight, CoBuildHouse, SpiralSteps };
    struct FStop { double X, Y; int32 Below; };

    // 从两名角色落点挑选一处斜向地基。入口的实测高差须允许角色直接走上去。
    static bool FindEntrance(AGHPlanetCharacter& Player, AGHPlanetCharacter* Peer, FGHBuildRequest& Request)
    {
        const FVector Start = Player.GetActorLocation();
        const FVector Other = Peer ? Peer->GetActorLocation() : Start;
        const FVector Mid = (Start + Other) * .5;
        const FVector Up = (Mid - Planet::HomeCenter).GetSafeNormal();
        const FVector Side = Peer ? Other - Start : Player.GetActorRightVector();
        const FVector Across = Up.Cross(Side).GetSafeNormal();
        for (double Angle : {0., 15., -15., 30., -30., 60., -60., 90.})
        for (double Range : {480., 440., 540., 580., 390., 620.})
        for (double Sign : {1., -1.})
        {
            const FVector Front = Across.RotateAngleAxis(Angle, Up) * Sign;
            const FVector Eye = Mid + Front * Range + Up * 200;
            FPiece Base;
            if (Player.PreviewBuild(Eye, -Up, EPart::Foundation, 0, Base, Request, true) != EPlacement::Ready) continue;
            const FVector Dir = Base.Floor.InverseTransformVector(Front);
            const int32 Facing = FMath::RoundToInt(FMath::Atan2(Dir.Y, Dir.X) * 12 / UE_PI);
            for (int32 Skew : {0, 1, -1})
            {
                const int32 Turns = (24 + Facing + Skew) % 24;
                if (Turns % 6 == 0 ||
                    Player.PreviewBuild(Eye, -Up, EPart::Foundation, Turns, Base, Request, true) != EPlacement::Ready)
                    continue;
                if (Base.Floor.InverseTransformPosition(Start).X > -320 ||
                    Base.Floor.InverseTransformPosition(Other).X > -320) continue;
                bool bWalkable = true;
                for (double Y : {-100., -54., 0., 70., 100.})
                {
                    const FVector P = Base.Floor.TransformPosition(FVector(-214, Y, 0));
                    FHitResult Hit;
                    bWalkable &= Player.GetWorld()->LineTraceSingleByObjectType(Hit, P + Up * 100, P - Up * 100,
                        FCollisionObjectQueryParams(ECC_WorldStatic)) && (P - Hit.ImpactPoint).Dot(Up) < 37;
                }
                if (bWalkable) return true;
            }
        }
        return false;
    }

    // 包含移动和两端互相观察的用例均通过正常移动输入执行，不传送角色。
    static bool Approach(AGHPlanetCharacter& Pawn, const FTransform& Floor, double X, double Y)
    {
        const FVector P = Floor.InverseTransformPosition(Pawn.GetActorLocation());
        const FVector Delta(X - P.X, Y - P.Y, 0.);
        const double Distance = Delta.Size();
        if (Distance > 7.)
            Pawn.AddMovementInput(Floor.TransformVector(Delta / Distance), FMath::Clamp(Distance / 150., .15, .45));
        return Distance <= 7. && Pawn.GetVelocity().Size() < 20. && Pawn.GetCharacterMovement()->IsMovingOnGround();
    }

    static bool Standing(const AGHPlanetCharacter& Pawn, const FPiece& Support)
    {
        FHitResult Hit;
        const FVector P = Pawn.GetActorLocation();
        const double Half = Pawn.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        return Pawn.GetCharacterMovement()->IsMovingOnGround() &&
            Pawn.GetWorld()->LineTraceSingleByChannel(Hit, P, P - Support.Floor.GetUnitAxis(EAxis::Z) * (Half + 15.),
                ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(VerifyStanding), false, &Pawn)) &&
            Support.Owns(Cast<UGHBuildingBox>(Hit.GetComponent())) && FMath::Abs(Hit.Distance - Half) < 7.;
    }

    struct FRun
    {
        FAutomationTestBase& Test;
        EScene Scene;
        const TCHAR* Name;
        double Start = FPlatformTime::Seconds(), Done = 0;
        int32 Rev = 0, Initial = INDEX_NONE, Player = 0;
        int32 Probe = 0, Step = 0, Walk = 0;
        int32 Operation = 0, SavedOperation = 0, ExpectedRev = 0, ExpectedId = 0;
        bool bFirst = false, bReplay = false, bRace = false, bWon = false;
        EPlacement Expected = EPlacement::Ready;
        EGHBuildAction Action = EGHBuildAction::Place;
        FGHBuildRequest Saved;
        TWeakObjectPtr<UGHBuildingBox> Original;
        // 每帧从当前游戏世界取回，切换地图和补快照时不缓存场景内的数组元素。
        AGHGalaxyGameState* State = nullptr;
        AGHPlanetCharacter* Local = nullptr;
        AGHPlanetCharacter* Peer = nullptr;

        FRun(FAutomationTestBase& InTest, EScene InScene, const TCHAR* InName)
            : Test(InTest), Scene(InScene), Name(InName) {}

        bool Fail(const TCHAR* Reason) const
        {
            FString Position;
            if (Local && State && !State->GetHomePieces().IsEmpty())
                Position = State->GetHomePieces()[0].Floor.InverseTransformPosition(Local->GetActorLocation()).ToString();
            Test.AddError(FString::Printf(TEXT("%s %s，版本=%d 操作=%d 阶段=%d 检查=%d 路点=%d 玩家=%d 相对位置=%s"),
                Name, Reason, Rev, Operation, Step, Probe, Walk, Player, *Position));
            return true;
        }

        bool Finish()
        {
            UE_LOG(LogTemp, Display, TEXT("Network%s OK player=%d revision=%d"), Name, Player, Rev);
            Done = FPlatformTime::Seconds();
            return false;
        }

        bool Send(const FGHBuildRequest& Request, int32 Id, EPlacement ExpectedResult = EPlacement::Ready,
            bool bReuse = false)
        {
            Action = Request.Action;
            Expected = ExpectedResult;
            ExpectedId = Id;
            ExpectedRev = bReuse ? Saved.Revision + 1 : ExpectedResult == EPlacement::Ready ? Request.Revision + 1 : Rev;
            bReplay = bReuse;
            if (bReuse)
            {
                Operation = SavedOperation;
                Local->ServerBuild(Request, Operation);
            }
            else Operation = Local->SubmitBuild(Request);
            return Operation ? false : Fail(TEXT("无法提交操作"));
        }

        bool SignalLoss(const FGHBuildRequest& Request)
        {
            // 损失由专服夹具触发，只等待场景增量，不占用玩家操作号。
            if (!NetworkChecks::SignalLoss(Request)) return Fail(TEXT("无法触发构件损失"));
            ExpectedRev = Rev + 1;
            return false;
        }

        bool Tick()
        {
            auto* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            State = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            auto* Controller = World ? World->GetFirstPlayerController() : nullptr;
            Local = Controller ? Cast<AGHPlanetCharacter>(Controller->GetPawn()) : nullptr;
            const double Now = FPlatformTime::Seconds();
            if (Done)
            {
                if (!State || State->GetBuildRevision() != Rev) return Fail(TEXT("完成后出现额外提交"));
                return Now - Done > 2.;
            }
            if (Now - Start > (Scene == EScene::OpenHeight ? 230. : 100.)) return Fail(TEXT("等待超时"));
            if (!Local || !Local->GetPlayerState() || World->GetNetMode() != NM_Client || !State ||
                !State->IsBuildingReady() || !State->GetHomeScene() || !State->GetHomeScene()->IsReady()) return false;
            Peer = nullptr;
            for (auto* Pawn : TActorRange<AGHPlanetCharacter>(World))
                if (Pawn->GetLocalRole() == ROLE_SimulatedProxy && Pawn->GetPlayerState()) Peer = Pawn;
            if (!Peer && (Scene != EScene::Replay || State->GetBuildRevision() > 9)) return false;
            Player = Local->GetPlayerState()->GetPlayerId();
            if (Peer && Peer->GetPlayerState()->GetPlayerId() == Player) return false;
            Rev = State->GetBuildRevision();
            if (Initial == INDEX_NONE)
            {
                if (!Local->GetCharacterMovement()->IsMovingOnGround()) return false;
                Initial = Rev;
                bFirst = Scene == EScene::Replay ? Initial == 0 : Player < Peer->GetPlayerState()->GetPlayerId();
                if (Scene == EScene::Replay && Initial != 0 && Initial != 9) return Fail(TEXT("晚加入初始版本异常"));
            }
            if (Operation)
            {
                const auto& Reply = Local->GetBuildReply();
                if (Reply.Operation != Operation) return false;
                if (bRace)
                {
                    bWon = Reply.Result == EPlacement::Ready;
                    Expected = bWon ? EPlacement::Ready : EPlacement::Stale;
                    ExpectedId = bWon ? 2 : 0;
                    UE_LOG(LogTemp, Display, TEXT("NetworkSnapPlacement race player=%d op=%d base=1 won=%d revision=%d"),
                        Player, Operation, int32(bWon), Reply.Revision);
                    bRace = false;
                }
                if (Reply.Result != Expected || Reply.PieceId != ExpectedId || Reply.Revision != ExpectedRev ||
                    Reply.Action != Action || Reply.bReplay != bReplay)
                    return Fail(*FString::Printf(TEXT("回执错误，结果/ID/版本/重放=%d/%d/%d/%d，预期=%d/%d/%d/%d"),
                        int32(Reply.Result), Reply.PieceId, Reply.Revision, int32(Reply.bReplay),
                        int32(Expected), ExpectedId, ExpectedRev, int32(bReplay)));
                Operation = 0;
            }
            if (Rev < ExpectedRev) return false;
            if (Scene == EScene::House) return House(State->GetHomePieces());
            if (Rev == 0)
            {
                if (!bFirst) return false;
                FGHBuildRequest Foundation;
                if (!FindEntrance(*Local, Peer, Foundation)) return Fail(TEXT("未找到斜向地基落点"));
                return Send(Foundation, 1);
            }
            const auto& Parts = State->GetHomePieces();
            if (Scene == EScene::Rebuild) return Rebuild(Parts);
            if (Parts.IsEmpty() || Parts[0].Id != 1 || !Parts[0].Fixed() || Parts[0].Kind != EPart::Foundation)
                return Fail(TEXT("首块地基缺失"));
            if (Scene == EScene::Snap) return Snap(Parts);
            if (Scene == EScene::Free) return Free(Parts);
            if (Scene == EScene::ThreeStorey) return ThreeStorey(Parts);
            if (Scene == EScene::OpenHeight) return OpenHeight(Parts);
            if (Scene == EScene::CoBuildHouse) return CoBuildHouse(Parts);
            if (Scene == EScene::SpiralSteps) return Spiral(Parts);
            return Storeys(Parts);
        }

        FVector Eye() const { return Local->GetActorLocation() + Local->GetActorUpVector() * 50; }

        bool Strike(const FPiece& Post, int32 Lower, uint8 Joint)
        {
            FPiece Preview;
            FGHBuildRequest Request;
            const FVector Aim = (Post.Pose().GetLocation() - Eye()).GetSafeNormal();
            if (Local->PreviewJoint(Eye(), Aim, Joint, Preview, Request) != EPlacement::Ready ||
                Request.TargetId != Post.Id || Request.LowerId != Lower) return Fail(TEXT("敲击命中了错误的接头或楼层"));
            return Send(Request, Post.Id);
        }

        bool Rebuild(const TArray<FPiece>& Parts);
        bool Snap(const TArray<FPiece>& Parts);
        bool Free(const TArray<FPiece>& Parts);
        bool ThreeStorey(const TArray<FPiece>& Parts);
        bool OpenHeight(const TArray<FPiece>& Parts);
        bool CoBuildHouse(const TArray<FPiece>& Parts);
        bool Spiral(const TArray<FPiece>& Parts);
        bool House(const TArray<FPiece>& Parts);
        bool Trip(const TArray<FPiece>& Parts,TConstArrayView<FStop> Route,int32 Top);
        bool Storeys(const TArray<FPiece>& Parts);
        bool Traverse(const TArray<FPiece>& Parts);
        bool Released(const TArray<FPiece>& Parts);
    };

    bool FRun::Rebuild(const TArray<FPiece>& Parts)
    {
        using namespace GH::SlateTests;
        if (Parts.IsEmpty() || Parts[0].Id != 1 || Parts[0].bRemoved != (Rev >= 4))
            return Fail(TEXT("原地基状态错误"));
        const auto& Floor = Parts[0].Floor;
        const FVector From = Floor.TransformPosition(FVector(60,30,195));
        const FVector Down = -Floor.GetUnitAxis(EAxis::Z);
        FPiece Plan;
        FGHBuildRequest Request;
        if (Rev == 1)
        {
            if (Probe) return false;
            const auto View = PlanetView();
            if (!View || !View->HasKeyboardFocus()) return false;
            SendWalkKey(EKeys::Four,true);
            SendWalkKey(EKeys::Four,false);
            if (!View->bBuilding || View->Part != EPart::Wall) return Fail(TEXT("数字键未选中墙壁"));
            ++Probe;
            for (int32 I = 0; I < 4; ++I)
            {
                View->AimBuilding(From,Down,View->AimPoint());
                if (!View->BuildPreview || View->BuildPreview->Slot != I ||
                    Local->PreviewBuild(From,Down,EPart::Wall,I,Plan,Request) != EPlacement::Ready || Plan.Slot != I)
                    return Fail(TEXT("按 R 未沿地基四边换位"));
                const auto Pose = Plan.Pose().GetRelativeTransform(Floor);
                for (double End : {-1.,1.})
                {
                    const auto Corner = Pose.TransformPosition(Plan.Extent()*FVector(1.,End,-1.));
                    if (!Corner.Equals(FVector(200,200*End,0).RotateAngleAxis(90.*I,FVector::UpVector),.01))
                        return Fail(TEXT("墙底外侧端点未对齐地基顶面两角"));
                }
                SendWalkKey(EKeys::R,true);
                SendWalkKey(EKeys::R,false);
            }
            View->AimBuilding(From,Down,View->AimPoint());
            if (!View->BuildPreview || View->BuildPreview->Slot) return Fail(TEXT("第四次旋转未回到原边"));
            UE_LOG(LogTemp,Display,TEXT("SiteRebuild wall R slots=0,1,2,3,0 corners OK"));
            if (!bFirst) return false;
            return Send(*View->BuildPreview,2);
        }
        if (Parts.Num() < 2 || Parts[1].Slot != 0 || Parts[1].bRemoved != (Rev >= 3)) return Fail(TEXT("墙体状态错误"));
        if (Rev == 2)
        {
            if (!NetworkChecks::StaticScene(*State,2)) return Fail(TEXT("墙与地基复制异常"));
            if (bFirst) return false;
            if (Local->PreviewDismantle(From,Floor.GetUnitAxis(EAxis::X),Plan,Request) != EPlacement::Ready ||
                Request.TargetId != 2) return Fail(TEXT("乙拆墙失败"));
            return SignalLoss(Request);
        }
        if (Rev == 3)
        {
            if (!bFirst) return false;
            if (Local->PreviewDismantle(From,Down,Plan,Request) != EPlacement::Ready || Request.TargetId != 1)
                return Fail(TEXT("甲拆地基失败"));
            return SignalLoss(Request);
        }
        if (Rev == 4)
        {
            if (bFirst) return false;
            if (!NetworkChecks::StaticScene(*State,0)) return Fail(TEXT("原址残留碰撞或模型"));
            const auto View = PlanetView();
            if (!View || !View->HasKeyboardFocus()) return false;
            if (!Step)
            {
                if (View->IsMouseLook()) { SendWalkKey(EKeys::P,true); SendWalkKey(EKeys::P,false); }
                SendWalkKey(EKeys::Three,true);
                SendWalkKey(EKeys::Three,false);
                View->CurrentDistance = View->CameraDistance = 1800.;
                View->Heading = Floor.GetUnitAxis(EAxis::X);
                View->Elevation = -45.;
            }
            if (++Step < 5) return false;
            const auto* PC = Local->GetWorld()->GetFirstPlayerController();
            FVector2D Pixel, Size;
            const auto& Geo = GEngine->GameViewport->GetGameViewportWidget()->GetCachedGeometry();
            GEngine->GameViewport->GetViewportSize(Size);
            if (!PC->ProjectWorldLocationToScreen(Floor.TransformPosition(FVector(15.,35.,0.)),Pixel))
                return Fail(TEXT("远景无法投影旧址"));
            const FVector2D P = Geo.LocalToAbsolute(Pixel / Size * FVector2D(Geo.GetLocalSize()));
            View->AimBrush(P,false);
            if (!View->SnapHeld() || !View->BuildPreview || View->BuildPreview->TargetId != 1 ||
                View->BuildPreview->bFreeGround) return Fail(TEXT("默认吸附未找到原址"));
            SendWalkKey(EKeys::LeftAlt,true);
            View->AimBrush(P,false);
            if (View->SnapHeld() || !View->BuildPreview || !View->BuildPreview->bFreeGround)
                return Fail(TEXT("按住 Alt 未切回自由放置"));
            SendWalkKey(EKeys::LeftAlt,false);
            // 另测玩家选择的反向偏好，保留对同一射线、同一原址的交叉验证。
            View->Preferences->Set(GH::Options::EId::Snap,0,false);
            View->AimBrush(P,false);
            if (!View->BuildPreview || !View->BuildPreview->bFreeGround || View->BuildPreview->TargetId)
                return Fail(*FString::Printf(TEXT("远景未按设置自由放置 %s"),*View->BrushHint.ToString()));
            const FVector FreeHit = Floor.InverseTransformPosition(View->BuildPreview->Hit);
            SendWalkKey(EKeys::LeftAlt,true);
            if (!View->SnapHeld()) return Fail(TEXT("未收到 Alt 键按下事件"));
            View->AimBrush(P,false);
            if (!View->BuildPreview || View->BuildPreview->TargetId != 1 || View->BuildPreview->bFreeGround ||
                !View->BuildPreview->ExpectedFloor.Equals(Floor.GetLocation(),.01))
                return Fail(*FString::Printf(TEXT("Alt 未找到原址，地基局部命中 %s，目标 %d，%s"),
                    *FreeHit.ToString(),View->BuildPreview ? View->BuildPreview->TargetId : -1,*View->BrushHint.ToString()));
            Request = *View->BuildPreview;
            SendWalkKey(EKeys::LeftAlt,false);
            View->AimBrush(P,false);
            if (!View->BuildPreview || !View->BuildPreview->bFreeGround) return Fail(TEXT("松开 Alt 未恢复自由放置"));
            UE_LOG(LogTemp,Display,TEXT("SiteRebuild distant camera=%.0f free/Alt/free OK original=%d"),
                View->CurrentDistance,Request.TargetId);
            // 拿刚验证的同一把工具再次按住 Alt，通过鼠标事件真正提交，验证松键不会多造一块。
            SendWalkKey(EKeys::LeftAlt,true);
            View->AimBrush(P,false);
            const auto Button = EKeys::LeftMouseButton;
            auto& Slate = FSlateApplication::Get();
            const auto Window = Slate.FindWidgetWindow(View.ToSharedRef());
            if (!Window) return Fail(TEXT("补建窗口不存在"));
            auto Path = Slate.LocateWindowUnderMouse(P,{Window.ToSharedRef()});
            Slate.RoutePointerDownEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,P,P,{Button},Button,0,FModifierKeysState()));
            if (View->Placements.Pending()) return Fail(TEXT("按下时不能施工"));
            Slate.RoutePointerUpEvent(Path,FPointerEvent(FSlateApplication::CursorPointerIndex,P,P,{},Button,0,FModifierKeysState()));
            Operation = View->Placements.Pending();
            SendWalkKey(EKeys::LeftAlt,false);
            if (!Operation || !View->bBuilding || View->Part != EPart::Foundation) return Fail(TEXT("原址补建点击未生效"));
            Action = EGHBuildAction::Place;
            ExpectedId = 3;
            ExpectedRev = 5;
            return false;
        }
        if (Rev != 5 || Parts.Num() != 3 || !Parts[2].Fixed() || Parts[2].Id != 3 ||
            !Parts[2].Floor.Equals(Floor,.01) || !NetworkChecks::StaticScene(*State,1))
            return Fail(TEXT("补建未恢复原位置、朝向或残留重复碰撞"));
        return Finish();
    }

    bool FRun::Snap(const TArray<FPiece>& Parts)
    {
        const auto& Base = Parts[0];
        const FVector From = Base.Floor.TransformPosition(FVector(60, 30, 195));
        const FVector Down = -Base.Floor.GetUnitAxis(EAxis::Z);
        FPiece Plan;
        FGHBuildRequest Request;
        // 两端在版本 1 分别保留同一柱位请求。手持物只作为双方预览完毕的信号。
        if (!SavedOperation)
        {
            if (!Saved.TargetId)
            {
                if (Rev != 1 || Local->PreviewBuild(From, Down, EPart::Post, 2, Plan, Saved, false, 0, 6) != EPlacement::Ready ||
                    Plan.Slot != 2 || Plan.Rotation != 6) return Fail(TEXT("无法在同一角原地转柱"));
                Local->Equip(EGHHeldItem::Sword);
            }
            if (Peer->HeldItem() == EGHHeldItem::Empty) return false;
            bRace = true;
            const bool bFailed = Send(Saved, 2);
            SavedOperation = Operation;
            return bFailed;
        }
        if (Rev > 5 || Parts.Num() != (Rev == 2 ? 2 : 3)) return Fail(TEXT("抢建产生多余构件"));
        const auto& Post = Parts[1];
        // 角 2 对应 (-180,-180)，再右转 90° 后局部 A 指向地基 +Y，B 指向 -Y。
        const auto Feet = Post.Pose().GetRelativeTransform(Base.Floor);
        if (Post.Id != 2 || !Post.Fixed() || Post.Slot != 2 || Post.Rotation != 6 || !Base.Supports(Post) ||
            !Feet.TransformPosition(FVector(-8,0,-150)).Equals(FVector(-180,-172,0), .05) ||
            !Feet.TransformPosition(FVector(8,0,-150)).Equals(FVector(-180,-188,0), .05) ||
            Post.JointDamageA != FMath::Max(0, Rev-3)*50 || Post.JointDamageB != 0)
            return Fail(TEXT("柱脚位置或伤势换边"));
        if (Rev == 2)
        {
            if (Local->PreviewBuild(From, Down, EPart::Wall, 0, Plan, Request, false, 0, 12) != EPlacement::Ready ||
                Plan.Slot != 0 || Plan.Rotation != 12) return Fail(TEXT("无法在同一条边翻面"));
            const int32 Check = Probe;
            if (Check < 6) ++Probe;
            switch (Check)
            {
            case 0: Request.Rotation = 24; return Send(Request, 0, EPlacement::Invalid);
            case 1: return Send(Saved, bWon ? 2 : 0, bWon ? EPlacement::Ready : EPlacement::Stale, true);
            case 2: Request.ExpectedRotation = 0; return Send(Request, 0, EPlacement::Stale);
            case 3: Request = Saved; Request.Rotation = 12; return Send(Request, 0, EPlacement::Invalid, true);
            case 4: Request.Slot = 1; return Send(Request, 0, EPlacement::Stale);
            case 5: return Send(Saved, 0, EPlacement::Stale);
            }
            if (!bFirst)
            {
                if (Local->HeldItem() == EGHHeldItem::Sword)
                    Local->Equip(bWon ? EGHHeldItem::Shovel : EGHHeldItem::Drill);
                return false;
            }
            if (Peer->HeldItem() == EGHHeldItem::Sword) return false;
            if (Peer->HeldItem() != (bWon ? EGHHeldItem::Drill : EGHHeldItem::Shovel))
                return Fail(TEXT("两端没有一胜一败"));
            return Send(Request, 3);
        }
        const auto& Panel = Parts[2];
        const auto Pose = Panel.Pose().GetRelativeTransform(Base.Floor);
        if (Panel.Kind != EPart::Wall || Panel.Slot != 0 || Panel.Rotation != 12 ||
            !Pose.GetLocation().Equals(FVector(190,0,130), .05) ||
            !Pose.GetUnitAxis(EAxis::X).Equals(-FVector::ForwardVector, .001))
            return Fail(TEXT("墙翻面后改变了边位或朝向"));
        if (Rev < 5) return bFirst == (Rev == 3) ? Strike(Post, 1, 0) : false;
        if (!NetworkChecks::StaticScene(*State, 3)) return Fail(TEXT("损伤后静态碰撞或模型异常"));
        return Finish();
    }

    // 在地基以外选择一片裸地，让防御墙沿角色前方的切线延伸，预留另一段转角的空间。
    static bool FenceSite(AGHPlanetCharacter& Player, const FTransform& Floor, FGHBuildRequest& Request)
    {
        const FVector Up = Player.GetActorUpVector();
        const FVector Out = -Floor.GetUnitAxis(EAxis::X);
        for (double Range : {400., 460., 520., 330.})
        for (double Angle : {0., 30., -30., 60., -60.})
        {
            const FVector Front = Out.RotateAngleAxis(Angle, Up);
            const FVector Right = Front.Cross(Up).GetSafeNormal();
            const FVector Eye = Player.GetActorLocation() + Front * Range - Right * 280 + Up * 160;
            FPiece Plan;
            for (int32 Turns = 0; Turns < 24; ++Turns)
            {
                if (Player.PreviewBuild(Eye, -Up, EPart::Fence, Turns, Plan, Request, true) != EPlacement::Ready ||
                    Plan.Floor.GetUnitAxis(EAxis::X).Dot(Right) < .99) continue;
                return true;
            }
        }
        return false;
    }

    static bool DigBelow(AGHPlanetCharacter& Player, const FTransform& Floor)
    {
        using namespace GH::Planet;
        const auto* Bag = Player.GetController()->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !Bag->GetSnapshot().Revision) return false;
        const double Side = Floor.InverseTransformPosition(Player.GetActorLocation()).Y > 0 ? 1. : -1.;
        const FVector Eye = Floor.TransformPosition(FVector(-77, Side*58., 120));
        const FVector Aim = -Floor.GetUnitAxis(EAxis::Z);
        FHitResult Hit;
        // 从第一段靠近操作者的一侧下挖，球刷边界止于第二段起点之前。
        constexpr uint8 Size = 4;
        if (Player.TraceBrush(FTerrainBrush(ETool::Dig, Size), Eye, Aim, Hit) != EBrushResult::Ready) return false;
        Player.Equip(EGHHeldItem::Drill);
        Player.ServerEditTerrain(uint8(ETool::Dig), Eye, Aim, Hit.ImpactPoint, Bag->GetSnapshot().Revision, Size);
        return true;
    }

    bool FRun::Free(const TArray<FPiece>& Parts)
    {
        const auto& Floor = Parts[0].Floor;
        const FVector Down = -Floor.GetUnitAxis(EAxis::Z);
        FPiece Plan;
        FGHBuildRequest Request;
        const auto Decor = [&](double X, double Y, int32 Turns)
        {
            return Local->PreviewBuild(Floor.TransformPosition(FVector(X,Y,140)), Down, EPart::Decor, Turns,
                Plan, Request, true);
        };
        // 先取可放置的预览。乙实际走入之后，在同一版本提交两次相同位置，先被挡再成功。
        if (Rev == 1)
        {
            if (!bFirst)
            {
                if (Peer->HeldItem() == EGHHeldItem::Sword)
                {
                    if (Approach(*Local, Floor, -60, 116) && Standing(*Local, Parts[0]) &&
                        Local->HeldItem() != EGHHeldItem::Sword) Local->Equip(EGHHeldItem::Sword);
                }
                else if (Peer->HeldItem() == EGHHeldItem::Shovel && Approach(*Local, Floor, -330, 110) &&
                    Local->HeldItem() != EGHHeldItem::Shovel) Local->Equip(EGHHeldItem::Shovel);
                return false;
            }
            if (Step == 0)
            {
                if (Decor(-60,70,1) != EPlacement::Ready) return Fail(TEXT("摆件预览失败"));
                Saved = Request;
                Local->Equip(EGHHeldItem::Sword);
                Step = 1;
            }
            if (Step == 1)
            {
                if (Peer->HeldItem() != EGHHeldItem::Sword || !Standing(*Peer, Parts[0])) return false;
                Step = 2;
                return Send(Saved, 0, EPlacement::Occupied);
            }
            if (Step == 2)
            {
                Local->Equip(EGHHeldItem::Shovel);
                Step = 3;
            }
            if (Peer->HeldItem() != EGHHeldItem::Shovel ||
                Floor.InverseTransformPosition(Peer->GetActorLocation()).X > -280) return false;
            return Send(Saved, 2);
        }
        if (Rev > 7 || Parts.Num() != FMath::Min(Rev,6) || Parts[1].Kind != EPart::Decor ||
            !Parts[1].Fixed() || Parts[1].Rotation != 1 || Parts[1].Offset != FIntPoint(-60,70))
            return Fail(TEXT("斜向摆件的占位或朝向错误"));
        if (Rev == 7)
        {
            if (State->GetTerrainRevision() != 1) return false;
            if (Parts[4].GroupId != 5 || Parts[4].Body.IsValid() || !Parts[5].Fixed() || !Parts[5].Body.IsValid() ||
                Parts[5].FloorId != 6 || Parts[5].Supports(Parts[4]) || Parts[4].Supports(Parts[5]))
                return Fail(TEXT("两段防御墙跨根悬挂或一并脱落"));
            for (auto* Group : TActorRange<AGHBuildingDebris>(Local->GetWorld()))
                if (Group->IsActiveGroup() && Group->GetGroupId() == 5 && Group->GetMembers().Num() == 1 &&
                    Group->GetMembers()[0].Id == 5) return Finish();
            return false;
        }
        if (!bFirst) return false;
        if (Rev == 2)
        {
            if (Local->PreviewBuild(Floor.TransformPosition(FVector(85,0,125)), Down, EPart::Wall, 0,
                Plan, Request) != EPlacement::Ready || Plan.Slot != 0) return Fail(TEXT("背墙放置失败"));
            return Send(Request, 3);
        }
        if (Rev == 3)
        {
            if (Decor(161,-75,0) != EPlacement::Occupied) return Fail(TEXT("摆件贯穿墙体"));
            // 同一条边的进入、保持、释放和松开 Alt 脱附由两个阈值独立控制。
            const auto& Params = Tuning(*Local->GetWorld());
            const auto Align = [&](double Gap, int32 Guide, int32 ExpectedGuide)
            {
                return Local->PreviewBuild(Floor.TransformPosition(FVector(155-Gap,-75,140)), Down, EPart::Decor, 0,
                    Plan, Request, false, 0, 0, INDEX_NONE, Guide) == EPlacement::Ready && Plan.GuideId == ExpectedGuide &&
                    (!ExpectedGuide || Plan.Offset == FIntPoint(155,-75));
            };
            const double Between = (Params.SnapEnterCm + Params.SnapExitCm) * .5;
            if (!Align(Params.SnapEnterCm*.5,0,3) || !Align(Params.SnapExitCm+2.,3,0) ||
                (Params.SnapExitCm > Params.SnapEnterCm && (!Align(Between,0,0) || !Align(Between,3,3))) ||
                Decor(145,-75,0) != EPlacement::Ready || Plan.Offset.X != 145 || Plan.GuideId ||
                !Align(Params.SnapEnterCm*.5,0,3))
                return Fail(TEXT("贴墙对齐、保持或自由摆放错误"));
            return Send(Request, 4);
        }
        if (Parts[3].Offset != FIntPoint(155,-75) || !Parts[3].Fixed()) return Fail(TEXT("贴墙摆件漂移"));
        if (Rev == 4)
        {
            if (!FenceSite(*Local, Floor, Request)) return Fail(TEXT("防御墙未找到落点"));
            return Send(Request, 5);
        }
        const auto& First = Parts[4].Floor;
        if (Rev == 5)
        {
            const auto End = First.TransformPosition(FVector(100,0,100));
            if (Local->PreviewBuild(Eye(), (End-Eye()).GetSafeNormal(), EPart::Fence, 2, Plan, Request) != EPlacement::Ready ||
                Request.TargetId != 5) return Fail(TEXT("防御墙转角预览失败"));
            return Send(Request, 6);
        }
        const auto& Second = Parts[5].Floor;
        const auto Joint = First.InverseTransformPosition(Second.TransformPosition(FVector(-150,0,0)));
        if (FVector2D(Joint.X-150,Joint.Y).Size() > .2 ||
            !FMath::IsNearlyEqual(First.GetUnitAxis(EAxis::X).Dot(Second.GetUnitAxis(EAxis::X)), FMath::Cos(UE_PI/6.), .001))
            return Fail(TEXT("防御墙端点或夹角错误"));
        if (Step == 3)
        {
            if (!DigBelow(*Local, First)) return Fail(TEXT("无法挖空防御墙支点"));
            Step = 4;
        }
        return false;
    }

    bool FRun::ThreeStorey(const TArray<FPiece>& Parts)
    {
        const FTransform& Floor = Parts[0].Floor;
        if (Rev < 1 || Rev > 3 || Parts.Num() != 1 + (Rev-1)*6) return Fail(TEXT("梯间未整批发布"));
        const auto Build = [&](int32 Level)
        {
            // 第二笔从二楼实际落脚面起建，视线不穿过楼板。
            const FVector Point = Floor.TransformPosition(FVector(Level ? -136. : 0.,-50.,320.*Level));
            const FVector Aim = (Point - Eye()).GetSafeNormal();
            FGHBuildRequest Request;
            TArray<FPiece> Preview;
            FText Hint;
            const auto Status = Local->PreviewBatch(Eye(),Aim,Aim,EGHBuildRecipe::Stairwell,EPart::StairDeck,0,
                Level,Preview,Request,&Hint);
            if (Status != EPlacement::Ready || Request.Level != Level || Preview.Num() != 6 ||
                Request.TargetId != (Level ? 6 : 1) || Preview[0].Id != Parts.Num()+1)
                return Fail(*FString::Printf(TEXT("第 %d 层组合梯间失败，结果=%d 目标=%d 件数=%d %s"),
                    Level+1,int32(Status),Request.TargetId,Preview.Num(),*Hint.ToString()));
            return Send(Request,Preview[0].Id);
        };
        if (Rev == 1) return bFirst ? Build(0) : false;
        if (Step != Rev)
        {
            for (int32 Level = 0; Level < Rev-1; ++Level)
            {
                const int32 First = 1 + Level*6;
                const int32 Host = Level ? 6 : 0;
                const auto& Plate = Parts[First+4];
                const auto& Stairs = Parts[First+5];
                for (int32 I = 0; I < 4; ++I)
                {
                    const auto& Post = Parts[First+I];
                    if (Post.Kind != EPart::Post || Post.Level != Level || Post.Slot != I || Post.HostId != Host ||
                        !Parts[Level ? 5 : 0].Supports(Post) || !Post.Supports(Plate))
                        return Fail(TEXT("角柱接头越层或错位"));
                }
                if (Plate.Kind != EPart::StairDeck || Plate.Level != Level || Plate.HostId != Host ||
                    Stairs.Kind != EPart::Stairs || Stairs.Level != Level || !Plate.Supports(Stairs) ||
                    !FMath::IsNearlyEqual(Floor.InverseTransformPosition(Plate.Pose().GetLocation()).Z,
                        310. + 320.*Level, .05))
                    return Fail(TEXT("梯口、层高或宿主不一致"));
            }
            if (!NetworkChecks::StaticScene(*State,Parts.Num())) return Fail(TEXT("梯间实体或模型不同步"));
            Step = Rev;
        }

        // Below 是必须实际踩到的构件下标，屋外路点不要求建筑支撑。
        const FStop Route[] = {
            {-285,-54,-1}, {-143,-54,0}, {116,-54,6}, {116,54,6}, {-143,54,5},
            {-143,-54,5}, {116,-54,12}, {116,54,12}, {-143,54,11},
            {116,54,12}, {116,-54,12}, {-143,-54,5}, {-143,54,5},
            {116,54,6}, {116,-54,6}, {-143,-54,0}, {-285,-54,-1}, {-335,bFirst ? 210. : -140.,-1}
        };
        if (Walk == 4 && Rev == 2)
        {
            if (!Approach(*Local,Floor,Route[Walk].X,Route[Walk].Y) || !Standing(*Local,Parts[5])) return false;
            return Build(1);
        }
        return Trip(Parts,Route,8);
    }

    // 各层梯间都由普通玩家实际抵达安装面后提交。每个补强点用一米和两米竖杆各一根。
    bool FRun::OpenHeight(const TArray<FPiece>& Parts)
    {
        constexpr int32 Extra[] = {6,4,2,1,0,0,0};
        constexpr int32 Flights = UE_ARRAY_COUNT(Extra);
        const auto& Floor = Parts[0].Floor;
        TArray<FStop, TInlineAllocator<64>> Route;
        Route.Add(FStop{-285,-54,-1});
        Route.Add(FStop{-143,-54,0});
        int32 First = 1;
        int32 Before = 1;
        for (int32 L = 0; L < Flights; ++L)
        {
            const int32 Count = 2 * Extra[L];
            const int32 Plate = First + Count + 4;
            if (Rev >= Before && Rev <= Before + Count)
            {
                if (Parts.Num() != First + Rev - Before) return Fail(TEXT("补强提交与版本不一致"));
                if (bFirst && Walk == Route.Num() - 1)
                {
                    if (!Approach(*Local,Floor,-143.,-54.) || !Standing(*Local,Parts[Route.Last().Below]))
                        return false;
                    FGHBuildRequest Request;
                    if (Rev < Before + Count)
                    {
                        const auto* Bag = Local->GetController()->FindComponentByClass<UGHInventoryComponent>();
                        if (!Bag || Bag->GetSnapshot().Revision < Local->GetBuildReply().InventoryRevision) return false;
                        const int32 Stage = Rev - Before;
                        const int32 Pin = Stage / 2;
                        const int32 X = -70 + 60 * (Pin/2), Y = Pin % 2 ? 150 : -150;
                        const int32 BaseZ = 320 * L;
                        const bool bCap = Stage % 2 != 0;
                        const FVector P = Floor.TransformPosition(FVector(X,Y,BaseZ + (bCap ? 100 : 0)));
                        FGHPartSpec Spec;
                        Spec.Shape = bCap ? EGHShape::Rod2 : EGHShape::Rod1;
                        Spec.Material = Block::Stone;
                        FPiece Plan;
                        const auto Status = Local->PreviewBuild(Eye(),(P-Eye()).GetSafeNormal(),EPart::Module,0,
                            Plan,Request,false,0,0,INDEX_NONE,0,nullptr,AutoLevel,Spec);
                        if (Status != EPlacement::Ready || Plan.LocalCm != FIntVector(X,Y,BaseZ+(bCap ? 200 : 50)))
                            return Fail(*FString::Printf(TEXT("补强点 %d 选位失败，结果=%d 局部=%s"),
                                Pin,int32(Status),*Plan.LocalCm.ToString()));
                        return Send(Request,Parts.Num()+1);
                    }
                    const FVector P = Floor.TransformPosition(FVector(-136.,-50.,320.*L));
                    const auto Aim = (P-Eye()).GetSafeNormal();
                    TArray<FPiece> Preview;
                    FText Hint;
                    const auto Status = Local->PreviewBatch(Eye(),Aim,Aim,EGHBuildRecipe::Stairwell,
                        EPart::StairDeck,0,L,Preview,Request,&Hint);
                    if (Status != EPlacement::Ready || Request.Level != L || Preview.Num() != 6 ||
                        Request.TargetId != Parts[Route.Last().Below].Id)
                        return Fail(*FString::Printf(TEXT("高塔梯间 %d 选位失败，结果=%d %s"),
                            L+1,int32(Status),*Hint.ToString()));
                    return Send(Request,Parts.Num()+1);
                }
            }
            else if (Rev > Before + Count && Step < Before + Count + 1)
            {
                if (!Parts.IsValidIndex(Plate + 1) || Parts[Plate].Kind != EPart::StairDeck ||
                    Parts[Plate].Level != L || !Parts[Plate].Supports(Parts[Plate+1]))
                    return Fail(TEXT("梯段跨层或宿主错误"));
                for (int32 I = 0; I < Count; I += 2)
                {
                    const auto& Rod = Parts[First + I];
                    const auto& Cap = Parts[First + I + 1];
                    if (Rod.Spec.Shape != EGHShape::Rod1 || Cap.Spec.Shape != EGHShape::Rod2 ||
                        !Rod.Supports(Cap) || !Cap.Supports(Parts[Plate]))
                        return Fail(TEXT("补强杆传力丢失"));
                }
                if (!NetworkChecks::StaticScene(*State,Parts.Num())) return Fail(TEXT("高塔碰撞或模型不同步"));
                Step = Before + Count + 1;
            }
            Route.Add(FStop{116,-54,Plate+1});
            Route.Add(FStop{116,54,Plate+1});
            Route.Add(FStop{-143,54,Plate});
            if (L + 1 < Flights) Route.Add(FStop{-143,-54,Plate});
            First = Plate + 2;
            Before += Count + 1;
        }
        const int32 Top = Route.Num() - 1;
        for (int32 I = Top-1; I >= 0; --I) Route.Add(FStop(Route[I]));
        Route.Add(FStop{-335,bFirst ? 210. : -140.,-1});
        return Trip(Parts,Route,Top);
    }

    // 甲落地基，乙搭首段。甲沿楼梯逐层施工、钻穿三楼侧墙，乙现场登楼补洞。
    // 双方均经过真实请求、碰撞、走位和版本同步。三层同槽的射线只允许穿过应有的孔。
    bool FRun::CoBuildHouse(const TArray<FPiece>& Parts)
    {
        constexpr int32 Counts[] = {0,1,7,8,9,9,15,16,16,20,21,22,22,22};
        if (Rev < 1 || Rev >= int32(UE_ARRAY_COUNT(Counts)) || Parts.Num() != Counts[Rev])
            return Fail(TEXT("协作提交的版本与件数不符"));
        const auto& Floor = Parts[0].Floor;
        const auto Point = [&](int32 Level, double X, double Y, double Z)
        {
            return Floor.TransformPosition(FVector(X,Y,Level*320.+Z));
        };
        const auto Solid = [&](int32 Level, double X)
        {
            return Local->GetWorld()->LineTraceTestByChannel(Point(Level,X,-167.,130.),Point(Level,X,-213.,130.),
                ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(CoBuildHole),false,Local));
        };
        if (Step != Rev)
        {
            if (!NetworkChecks::StaticScene(*State,Parts.Num())) return Fail(TEXT("协作模型或碰撞不同步"));
            if ((Rev >= 5 && (Solid(0,0.) || !Solid(0,-110.))) ||
                (Rev >= 8 && (Solid(1,0.) || !Solid(1,-110.))) ||
                (Rev >= 11 && (Solid(2,-110.) != (Rev != 12) || !Solid(2,100.))))
                return Fail(TEXT("门、窗或钻孔在错误的层面发生变化"));
            if (Rev >= 12)
                UE_LOG(LogTemp,Display,TEXT("NetworkCoBuildHouse checked player=%d rev=%d lower=solid top=%s"),
                    Player,Rev,Rev == 12 ? TEXT("open") : TEXT("patched"));
            Step = Rev;
        }

        const FStop Route[] = {
            {-285,-54,-1}, {-143,-54,0}, {116,-54,6}, {116,54,6}, {-143,54,5},
            {-143,-54,5}, {116,-54,14}, {116,54,14}, {-143,54,13},
            {116,54,14}, {116,-54,14}, {-143,-54,5}, {-143,54,5},
            {116,54,6}, {116,-54,6}, {-143,-54,0}, {-285,-54,-1}, {-335,bFirst ? 210. : -140.,-1}
        };
        const int32 Landing = Rev < 5 ? 1 : Rev < 8 ? 4 : 8;
        if (Rev == 1 && bFirst) return false;
        if (Rev > 1 && (Rev == 13 || Walk != Landing || bFirst != (Rev < 12)))
            return Trip(Parts,Route,8);
        if (Rev > 1 && (!Approach(*Local,Floor,Route[Walk].X,Route[Walk].Y) ||
            !Standing(*Local,Parts[Route[Walk].Below]))) return false;

        const int32 Level = Rev < 5 ? 0 : Rev < 8 ? 1 : 2;
        const auto Aim = [&](double X,double Y,double Z) { return (Point(Level,X,Y,Z)-Eye()).GetSafeNormal(); };
        FGHBuildRequest Request;
        auto Submit = [&](int32 Id)
        {
            UE_LOG(LogTemp,Display,TEXT("NetworkCoBuildHouse built player=%d step=%d"),Player,Rev+1);
            return Send(Request,Id);
        };
        if (Rev == 11)
        {
            const auto* Bag = Local->GetController()->FindComponentByClass<UGHInventoryComponent>();
            if (!Bag || Bag->GetSnapshot().Revision < Local->GetBuildReply().InventoryRevision) return false;
            Local->Equip(EGHHeldItem::Drill);
            Planet::FTerrainBrush Brush(Planet::ETool::Dig,Planet::FTerrainBrush::MinSteps);
            Brush.Tune(Local->GetWorld());
            FHitResult Hit;
            const auto Direction = Aim(-110.,-190.,130.);
            if (Local->TraceBrush(Brush,Eye(),Direction,Hit) != Planet::EBrushResult::Ready ||
                !Parts[21].Owns(Cast<UGHBuildingBox>(Hit.GetComponent())))
                return Fail(TEXT("钻机未命中三楼侧墙"));
            Local->ServerEditTerrain(uint8(Brush.Tool),Eye(),Direction,Hit.ImpactPoint,Bag->GetSnapshot().Revision,
                Brush.HalfMeters,Brush.Revision,Parts[21].Id,nullptr,Rev);
            ExpectedRev = Rev+1;
            return false;
        }
        if (Rev == 4 || Rev == 7 || Rev == 12)
        {
            const bool bRepair = Rev == 12;
            const auto Direction = Aim(bRepair ? -110. : 0.,-190.,130.);
            const auto Shape = bRepair ? Wall::EOpening::Free : Rev == 4 ? Wall::EOpening::Door : Wall::EOpening::Window;
            FPiece Preview;
            const auto Result = Local->PreviewWall(Eye(),Direction,Direction,bRepair ? EGHBuildAction::Patch :
                EGHBuildAction::Cut,Preview,Request,nullptr,Shape);
            if (Result != EPlacement::Ready || Request.TargetId != Parts.Last().Id)
                return Fail(*FString::Printf(TEXT("门窗或补建预览失败，结果=%d 目标=%d"),int32(Result),Request.TargetId));
            return Submit(Parts.Last().Id);
        }
        const auto Place = [&](EGHBuildRecipe Recipe, EPart Kind, int32 Turns)
        {
            const auto Direction = Rev == 1 ? Aim(0.,-50.,0.) : Aim(-136.,-50.,0.);
            TArray<FPiece> Preview;
            FText Hint;
            const auto Status = Local->PreviewBatch(Eye(),Direction,Direction,Recipe,Kind,Turns,
                Level,Preview,Request,&Hint);
            if (Status != EPlacement::Ready || Preview.Num()+Parts.Num() != Counts[Rev+1] || Request.Level != Level)
                return Fail(*FString::Printf(TEXT("协作施工失败，结果=%d 件数=%d %s"),
                    int32(Status),Preview.Num(),*Hint.ToString()));
            return Submit(Parts.Num()+1);
        };
        switch (Rev)
        {
        case 1:
        case 5: return Place(EGHBuildRecipe::Stairwell,EPart::StairDeck,0);
        case 2: return Place(EGHBuildRecipe::Line,EPart::Post,5);
        case 3:
        case 6:
        case 10: return Place(EGHBuildRecipe::Line,EPart::Wall,3);
        case 8: return Place(EGHBuildRecipe::Frame,EPart::Post,0);
        case 9: return Place(EGHBuildRecipe::Rectangle,EPart::Roof,0);
        default: return Fail(TEXT("未知协作施工阶段"));
        }
    }

    bool FRun::Spiral(const TArray<FPiece>& Parts)
    {
        const auto& Floor = Parts[0].Floor;
        if (Rev == 1)
        {
            if (!bFirst) return false;
            auto* Library = Local->GetController()->FindComponentByClass<UGHBlueprintComponent>();
            if (!Library) return Fail(TEXT("没有设计组件"));
            if (!Step)
            {
                Step = Library->Register(BlueprintPreset(7));
                return Step ? false : Fail(TEXT("未提交旋转梯设计"));
            }
            if (Library->Completed() != Step) return false;
            if (Library->Result() != EPlacement::Ready) return Fail(TEXT("旋转梯登记失败"));
            const auto Direction = (Floor.TransformPosition(FVector(-100,-50,0))-Eye()).GetSafeNormal();
            FConstructionPlan Plan;
            FGHBuildRequest Request;
            const auto Status = Library->Preview(Eye(),Direction,0,false,false,0,{},Plan,Request);
            if (Status != EPlacement::Ready || Plan.Added.Num() != 36 || Request.TargetId != 1)
                return Fail(*FString::Printf(TEXT("旋转梯选位失败，结果=%d 目标=%d 构件=%d"),
                    int32(Status),Request.TargetId,Plan.Problem));
            Step = 0;
            return Send(Request,2);
        }
        if (!Step)
        {
            if (Rev != 2 || !NetworkChecks::StaticScene(*State,37)) return Fail(TEXT("旋转梯复制不完整"));
            for (int32 Index : {11,23,36})
                if (!Parts.IsValidIndex(Index) || Parts[Index].Spec.Shape != EGHShape::Landing)
                    return Fail(TEXT("缺少转向平台"));
            Step = Rev;
        }
        const FStop Route[] = {
            {-285,-150,-1}, {-150,-150,0}, {150,-150,11}, {150,150,23}, {-150,150,36},
            {150,150,23}, {150,-150,11}, {-150,-150,0}, {-285,-150,-1}, {-335,bFirst ? 210. : -140.,-1}
        };
        return Trip(Parts,Route,4);
    }

    bool FRun::House(const TArray<FPiece>& Parts)
    {
        if (Rev != 77 || Parts.IsEmpty()) return Fail(TEXT("未收到完整住宅快照"));
        const auto& Floor = Parts[0].Floor;
        const auto Find = [&](int32 X,int32 Y,EPart Kind,int32 L = 0)
        {
            const auto Site = Floor.TransformPosition(FVector(400.*X,400.*Y,0.));
            return Parts.IndexOfByPredicate([&](const FPiece& P)
            {
                return P.Fixed() && P.Kind == Kind && P.Level == L && P.Floor.GetLocation().Equals(Site,.1);
            });
        };
        const int32 Entry = Find(0,-1,EPart::Foundation);
        const int32 West = Find(-1,0,EPart::Foundation);
        const int32 Run1 = Find(-1,0,EPart::Stairs);
        const int32 Rise1 = Find(-1,0,EPart::StairDeck);
        const int32 Bridge = Find(0,0,EPart::Deck);
        const int32 Run2 = Find(0,0,EPart::Stairs,1);
        const int32 Rise2 = Find(0,0,EPart::StairDeck,1);
        const double Lane = bFirst ? -110. : 110.;
        if (!Step)
        {
            if (Entry < 0 || West < 0 || Run1 < 0 || Rise1 < 0 || Bridge < 0 || Run2 < 0 || Rise2 < 0 ||
                Parts[Run1].Rotation != 12 || Parts[Run2].Rotation ||
                !Parts[Rise1].Supports(Parts[Run1]) || !Parts[Rise2].Supports(Parts[Run2]))
                return Fail(TEXT("错格梯间或平台缺失"));
            const auto Here = Floor.InverseTransformPosition(Local->GetActorLocation());
            if (!Here.Equals(FVector(Lane,-480.,92.),12.) || !Standing(*Local,Parts[Entry])) return false;
            if (!NetworkChecks::StaticScene(*State,191)) return Fail(TEXT("住宅碰撞或模型不同步"));
            ++Step;
        }
        // 首层西侧梯向西上行，二楼跨过地基分界，转入中心格的东向梯。
        const FStop Route[] = {
            {Lane,-420,Entry}, {Lane,-108,0}, {-110,54,0}, {-263,54,West},
            {-516,54,Run1}, {-516,-54,Run1}, {-263,-54,Rise1}, {-143,-54,Bridge},
            {116,-54,Run2}, {116,54,Run2}, {-143,54,Rise2},
            {116,54,Run2}, {116,-54,Run2}, {-143,-54,Bridge}, {-263,-54,Rise1},
            {-516,-54,Run1}, {-516,54,Run1}, {-263,54,West}, {-110,54,0},
            {Lane,-108,0}, {Lane,-480,Entry}
        };
        return Trip(Parts,Route,10);
    }

    // 甲到达三楼，乙确认远端着地后应答。甲回到起点再由乙完整往返。
    bool FRun::Trip(const TArray<FPiece>& Parts,TConstArrayView<FStop> Route,int32 Top)
    {
        const auto& Floor = Parts[0].Floor;
        const auto Observe = [&](EGHHeldItem Signal)
        {
            if (!Probe && Parts.IsValidIndex(Route[Top].Below) && Peer->HeldItem() == Signal &&
                Standing(*Peer,Parts[Route[Top].Below]))
            {
                Probe = 1;
                Local->Equip(Signal);
            }
            const auto Other = Floor.InverseTransformPosition(Peer->GetActorLocation());
            return Probe && Peer->HeldItem() == EGHHeldItem::Shovel &&
                (Scene == EScene::House ? Other.Y < -410. : Other.X < -260.);
        };
        if (!bFirst && Walk == 0 && !Observe(EGHHeldItem::Sword)) return false;
        if (Walk == Route.Num())
        {
            if (bFirst && !Observe(EGHHeldItem::Drill)) return false;
            if (!bFirst && Local->HeldItem() != EGHHeldItem::Shovel) return false;
            const auto* Levels = Scene == EScene::OpenHeight ? TEXT("1..8..1 remote=8") :
                Scene == EScene::SpiralSteps ? TEXT("1,2,1 remote=2") : TEXT("1,2,3,2,1 remote=3");
            UE_LOG(LogTemp,Display,TEXT("Network%s trip player=%d levels=%s pieces=%d"),
                Name,Player,Levels,int32(Algo::CountIf(Parts,[](const FPiece& P) { return P.Fixed(); })));
            return Finish();
        }
        const FStop& Stop = Route[Walk];
        if (!Approach(*Local,Floor,Stop.X,Stop.Y)) return false;
        if (Stop.Below >= 0 && !Standing(*Local,Parts[Stop.Below])) return false;
        if (Walk == Top)
        {
            const auto Signal = bFirst ? EGHHeldItem::Sword : EGHHeldItem::Drill;
            if (Local->HeldItem() != Signal) Local->Equip(Signal);
            if (Peer->HeldItem() != Signal) return false;
        }
        UE_LOG(LogTemp,Display,TEXT("Network%s walk player=%d step=%d position=%s"),
            Name,Player,Walk,*Floor.InverseTransformPosition(Local->GetActorLocation()).ToString());
        if (++Walk == Route.Num()) Local->Equip(EGHHeldItem::Shovel);
        return false;
    }

    bool FRun::Traverse(const TArray<FPiece>& Parts)
    {
        // 首先甲上楼，乙看到甲在洞口板站稳才回信。甲下楼让开后，乙走同一路线，甲检查乙的落脚面。
        const auto& Floor = Parts[0].Floor;
        const auto& Deck = Parts[5];
        if (bFirst && Walk == 10)
        {
            if (Peer->HeldItem() == EGHHeldItem::Drill && Standing(*Peer, Deck) &&
                Local->HeldItem() != EGHHeldItem::Drill) Local->Equip(EGHHeldItem::Drill);
            return Peer->HeldItem() == EGHHeldItem::Shovel && Local->HeldItem() == EGHHeldItem::Drill &&
                Floor.InverseTransformPosition(Peer->GetActorLocation()).X < -260;
        }
        if (!bFirst && Walk == 0)
        {
            if (Peer->HeldItem() == EGHHeldItem::Sword && Standing(*Peer, Deck) &&
                Local->HeldItem() != EGHHeldItem::Sword) Local->Equip(EGHHeldItem::Sword);
            if (Peer->HeldItem() != EGHHeldItem::Shovel) return false;
        }
        if (Walk == 10) return false;
        const FVector2D Route[] = {
            {-285,-54}, {-136,-54}, {116,-54}, {116,54}, {-143,54},
            {116,54}, {116,-54}, {-136,-54}, {-285,-54}, {-335,bFirst ? 210. : -140.}
        };
        if (!Approach(*Local, Floor, Route[Walk].X, Route[Walk].Y)) return false;
        if ((Walk == 1 || Walk == 7) && !Standing(*Local, Parts[0])) return false;
        if ((Walk == 2 || Walk == 3 || Walk == 5 || Walk == 6) && !Standing(*Local, Parts[6])) return false;
        if (Walk == 4)
        {
            if (!Standing(*Local, Deck)) return false;
            const auto Ready = bFirst ? EGHHeldItem::Sword : EGHHeldItem::Drill;
            if (Local->HeldItem() != Ready) Local->Equip(Ready);
            if (Peer->HeldItem() != Ready) return false;
        }
        UE_LOG(LogTemp, Display, TEXT("NetworkMultiLevel walk player=%d step=%d position=%s"), Player, Walk,
            *Floor.InverseTransformPosition(Local->GetActorLocation()).ToString());
        if (++Walk == UE_ARRAY_COUNT(Route)) Local->Equip(EGHHeldItem::Shovel);
        return false;
    }

    bool FRun::Released(const TArray<FPiece>& Parts)
    {
        AGHBuildingDebris* Group = nullptr;
        for (auto* Actor : TActorRange<AGHBuildingDebris>(Local->GetWorld()))
        {
            if (!Actor->IsActiveGroup()) continue;
            if (Group) return Fail(TEXT("重复创建上层残件"));
            Group = Actor;
        }
        if (!Group) return false;
        if (Parts[7].GroupId != 8 || Parts[7].Body.IsValid() || Group->GetGroupId() != 8)
            return Fail(TEXT("残件归属与原碰撞错误"));
        double Movement = 0;
        if (!NetworkChecks::Shape(*Group, Parts, 1, Movement)) return false;
        if (!bFirst)
        {
            if (Scene == EScene::Replay && Step == 2)
            {
                if (State->GetBuildRecoveryCount() != 1 || !State->ReplaySkippedBuildDeltaForTest() ||
                    State->GetBuildRevision() != 12 || Original != Parts[5].Body || Parts[7].GroupId != 8)
                    return Fail(TEXT("分页补齐或重放旧增量后状态错误"));
                UE_LOG(LogTemp, Display, TEXT("NetworkPlacementReplay recovered=12 ignored=12"));
                Step = 3;
            }
            if (Local->HeldItem() != EGHHeldItem::Empty) Local->Equip(EGHHeldItem::Empty);
            return false;
        }
        if (Peer->HeldItem() != EGHHeldItem::Empty) return false;
        FGHBuildRequest Request;
        if (!NetworkChecks::AimRoof(*Local, *Group, Request)) return false;
        if (Request.TargetId != 8) return Fail(TEXT("未选中脱落的上柱"));
        return SignalLoss(Request);
    }

    bool FRun::Storeys(const TArray<FPiece>& Parts)
    {
        const bool bLate = Scene == EScene::Replay;
        const auto& Floor = Parts[0].Floor;
        FPiece Preview;
        FGHBuildRequest Request;
        if (Rev < 6)
        {
            if (!bFirst) return false;
            // 先立远端两柱，最后一根下柱和楼上的柱共用第 2 角。
            constexpr int32 Order[] = {0,3,1,2};
            const auto Kind = Rev == 5 ? EPart::StairDeck : EPart::Post;
            const int32 Slot = Rev == 5 ? 0 : Order[Rev-1];
            const auto Status = Local->PreviewBuild(Floor.TransformPosition(FVector(60,30,195)),
                -Floor.GetUnitAxis(EAxis::Z), Kind, Slot, Preview, Request);
            if (Status != EPlacement::Ready || Preview.Slot != Slot || Preview.Level)
                return Fail(*FString::Printf(TEXT("下层柱或开口板预览失败，结果=%d 位置=%d"),int32(Status),Preview.Slot));
            return Send(Request, Rev+1);
        }
        if (Parts.Num() < 6 || Parts[5].Kind != EPart::StairDeck || !Parts[5].Fixed() ||
            !Parts[5].Body.IsValid() || Parts[4].Slot != 2 || !Parts[4].Fixed() || !Parts[4].Supports(Parts[5]))
            return Fail(TEXT("下层支撑和开口板不一致"));
        // 以原点沿楼梯口向下探测。建梯前应落到地基，建梯后射线先命中真实踏步。
        FHitResult Hit;
        FCollisionQueryParams GeometryTrace(SCENE_QUERY_STAT(OpenDeck), false, Local);
        if (Peer) GeometryTrace.AddIgnoredActor(Peer);
        if (!Local->GetWorld()->LineTraceSingleByChannel(Hit, Floor.TransformPosition(FVector(5,-54,350)),
            Floor.TransformPosition(FVector(5,-54,-30)), ECC_Visibility, GeometryTrace) ||
            (Rev == 6 ? !Parts[0].Owns(Cast<UGHBuildingBox>(Hit.GetComponent())) :
                Parts.Num() < 7 || !Parts[6].Owns(Cast<UGHBuildingBox>(Hit.GetComponent()))))
            return Fail(TEXT("洞口被实心板封住或楼梯没有碰撞"));
        if (Rev > 6 && (!Parts[6].Fixed() || Parts[6].Kind != EPart::Stairs || !Parts[5].Supports(Parts[6])))
            return Fail(TEXT("楼梯缺少楼板支点"));
        if (Rev == 7 && !bLate && !Traverse(Parts)) return false;
        if (Rev == 6 || Rev == 7 || (!bLate && Rev == 14))
        {
            if (!bFirst) return false;
            const bool bStairs = Rev == 6;
            const FVector End = Floor.TransformPosition(FVector(-200,0,303));
            if (bStairs && (Local->PreviewBuild(Eye(), (End-Eye()).GetSafeNormal(), EPart::Deck, 0,
                Preview, Request) != EPlacement::NeedSupport || Preview.Level != 1 || Preview.HostId != 6))
                return Fail(TEXT("从开口板继续加层应提示缺少二楼支点"));
            const auto Result = Local->PreviewBuild(Eye(), (End-Eye()).GetSafeNormal(),
                bStairs ? EPart::Stairs : EPart::Post, 0, Preview, Request, false, 0, bStairs ? 0 : 6, bStairs ? INDEX_NONE : 2);
            if (Result != EPlacement::Ready || Request.TargetId != 6 || Preview.HostId != 6 ||
                (!bStairs && (Preview.Level != 1 || Preview.Slot != 2)))
                return Fail(*FString::Printf(TEXT("楼梯或上柱放置失败，结果=%d 目标=%d 面=%d 层=%d 位置=%d"),
                    int32(Result),Request.TargetId,Preview.HostId,Preview.Level,Preview.Slot));
            return Send(Request, Parts.Num()+1);
        }
        if (Parts.Num() < 8 || Parts[7].HostId != 6 || Parts[7].FloorId != 1 ||
            Parts[7].Level != 1 || Parts[7].Slot != Parts[4].Slot || Parts[7].Rotation != 6 ||
            !Floor.InverseTransformPosition(Parts[7].Pose().GetLocation()).Equals(FVector(-180,-180,470), .05))
            return Fail(TEXT("上柱装错楼层或角位"));
        const auto& Lower = Parts[4];
        const auto& Upper = Parts[7];
        if (!bLate && Rev == 8) return bFirst ? false : Strike(Lower, 1, 0);

        // 晚加入时保留一侧轻伤。乙收到完整快照并确认后，再打断 A 和 B。
        const int32 Hits = FMath::Min(4,Rev - (bLate ? 8 : 9));
        if (Lower.JointDamageA != (bLate ? 0 : 50) || Lower.JointDamageB ||
            Upper.JointDamageA != FMath::Min(100, Hits*50) || Upper.JointDamageB != FMath::Max(0,(Hits-2)*50))
            return Fail(TEXT("同一角位的两层伤势串层"));
        if (Hits < 4)
        {
            if (!Upper.Fixed() || !Parts[5].Supports(Upper) || Parts[0].Supports(Upper))
                return Fail(TEXT("上柱失去支点或被底层地基直接托住"));
            if (bLate && Rev == 9)
            {
                if (bFirst)
                {
                    if (!Step)
                    {
                        UE_LOG(LogTemp, Display, TEXT("NetworkPlacementReplay ready revision=9 damage=50,0"));
                        Step = 1;
                    }
                    if (!Peer || Peer->HeldItem() != EGHHeldItem::Sword) return false;
                }
                else if (!Step)
                {
                    if (Initial != 9 || State->GetBuildRecoveryCount()) return Fail(TEXT("晚加入未取得完整快照"));
                    Original = Parts[5].Body;
                    Local->Equip(EGHHeldItem::Sword);
                    Step = 1;
                }
            }
            if (bLate && Rev == 11)
            {
                if (!bFirst && Step == 1)
                {
                    State->SkipNextBuildDeltaForTest();
                    Step = 2;
                    Local->Equip(EGHHeldItem::Drill);
                }
                if (!Peer || (bFirst && Peer->HeldItem() != EGHHeldItem::Drill)) return false;
            }
            if (!bFirst) return false;
            if (Hits == 0 && !Probe)
            {
                if (Local->PreviewJoint(Eye(), (Upper.Pose().GetLocation()-Eye()).GetSafeNormal(), 0,
                    Preview, Saved) != EPlacement::Ready || Saved.LowerId != 6) return Fail(TEXT("上柱没有对应楼层的柱脚"));
                Request = Saved;
                Request.LowerId = 1;
                ++Probe;
                return Send(Request, 0, EPlacement::Stale);
            }
            return Strike(Upper, 6, uint8(Hits/2));
        }
        if (Rev == (bLate ? 12 : 13)) return Released(Parts);
        if (!Upper.bRemoved || Upper.GroupId || Upper.Body.IsValid()) return Fail(TEXT("原上柱未彻底清理"));
        if (bLate)
        {
            if (Rev != 13 || Parts.Num() != 8 || (!bFirst && Step != 3)) return Fail(TEXT("快照恢复后未能继续清理"));
        }
        else
        {
            if (Rev != 15 || Parts.Num() != 9 || !Parts[8].Fixed() || Parts[8].Id != 9 ||
                !Parts[8].Pose().Equals(Upper.Pose(), .01) || Parts[8].JointDamageA || Parts[8].JointDamageB)
                return Fail(TEXT("上层原位重建沿用了旧编号或旧伤势"));
            if (bFirst && Probe == 1)
            {
                Request = Saved;
                Request.Revision = Rev;
                ++Probe;
                return Send(Request, 0, EPlacement::Stale);
            }
        }
        return Finish();
    }

    bool Start(FAutomationTestBase& Test, EScene Scene, const TCHAR* Name)
    {
        const auto Run = MakeShared<FRun>(Test, Scene, Name);
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
        return true;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSiteRebuildNetworkTest, "GalaxyHaven.Network.SiteRebuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSiteRebuildNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::Rebuild, TEXT("SiteRebuild"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSnapPlacementNetworkTest, "GalaxyHaven.Network.SnapPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHFreePlacementNetworkTest, "GalaxyHaven.Network.FreePlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHMultiLevelNetworkTest, "GalaxyHaven.Network.MultiLevel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHOpenHeightNetworkTest, "GalaxyHaven.Network.OpenHeight",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHOpenHeightNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::OpenHeight, TEXT("OpenHeight"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHCoBuildHouseNetworkTest, "GalaxyHaven.Network.CoBuildHouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHCoBuildHouseNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::CoBuildHouse, TEXT("CoBuildHouse"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHSpiralStepsNetworkTest, "GalaxyHaven.Network.SpiralSteps",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSpiralStepsNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::SpiralSteps, TEXT("SpiralSteps"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHThreeStoreyNetworkTest, "GalaxyHaven.Network.ThreeStorey",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHThreeStoreyHouseNetworkTest, "GalaxyHaven.Network.ThreeStoreyHouse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlacementReplayNetworkTest, "GalaxyHaven.Network.PlacementReplay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHSnapPlacementNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::Snap, TEXT("SnapPlacement"));
}

bool FGHFreePlacementNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::Free, TEXT("FreePlacement"));
}

bool FGHMultiLevelNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::Levels, TEXT("MultiLevel"));
}

bool FGHThreeStoreyNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::ThreeStorey, TEXT("ThreeStorey"));
}

bool FGHThreeStoreyHouseNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::House, TEXT("ThreeStoreyHouse"));
}

bool FGHPlacementReplayNetworkTest::RunTest(const FString&)
{
    using namespace GH::Building::FreeBuildTest;
    return Start(*this, EScene::Replay, TEXT("PlacementReplay"));
}
#endif
