#include "Debug/Commands/GHDebugCommands.h"

#if !UE_BUILD_SHIPPING
#include "Building/GHBuildAuthority.h"
#include "Building/GHHomeBuilding.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Debug/GHDebugVitals.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Inventory/GHInventoryComponent.h"
#include "Journey/GHJourney.h"
#include "Planet/GHHomeScene.h"
#include "Planet/GHPlanetCharacter.h"

namespace
{
    FGHDebugReply Result(const TCHAR* Status, const TCHAR* Detail)
    {
        FGHDebugReply Reply;
        Reply.Status = Status;
        Reply.Detail = Detail;
        return Reply;
    }

    FGHDebugReply RemovePiece(AGHPlanetCharacter& Pawn, int32 Id)
    {
        using namespace GH::Building;
        const auto* State = Pawn.GetWorld()->GetGameState<AGHGalaxyGameState>();
        if (!State || !Pawn.Actions().Allows(EGHMotion::Tool)) return Result(TEXT("Busy"),TEXT("当前无法拆除"));
        const auto& Pieces = State->Structures().Pieces();
        const int32 Index = Pieces.IndexOfByPredicate([Id](const FPiece& Piece){return Piece.Id == Id && Piece.Fixed();});
        if (Index == INDEX_NONE || Pieces[Index].Kind != EPart::Module)
            return Result(TEXT("TargetGone"),TEXT("找不到已固定的方材"));
        const auto Eye = Pawn.GetActorLocation() + Pawn.GetActorUpVector() * 50.;
        const auto Aim = (Pieces[Index].Pose().GetLocation()-Eye).GetSafeNormal();
        FPiece Plan;
        FGHBuildRequest Request;
        if (Pawn.Construction().PreviewDismantle(Eye,Aim,Plan,Request) != EPlacement::Ready || Plan.Id != Id || Plan.GroupId)
            return Result(TEXT("Invalid"),TEXT("请靠近目标构件并确保无遮挡"));
        // 最终提交仍走普通施工请求和碰撞、设施校验。
        if (!CanRemoveWithoutCollapse(Pieces,Index,LoadRules(*Pawn.GetWorld())))
            return Result(TEXT("Invalid"),TEXT("目标承载其他构件，拒绝连锁拆除"));
        int32 RemovedId = 0;
        if (FGHBuildAuthority::Decide(Pawn,Request,RemovedId) != EPlacement::Ready)
            return Result(TEXT("Busy"),TEXT("服务端拆除复核未通过"));
        return Result(TEXT("Applied"),TEXT("已拆除选定构件"));
    }

    bool MoveToGround(AGHPlanetCharacter& Pawn, const FTransform& Anchor, bool bSelf)
    {
        const FVector Up = (Anchor.GetLocation()-GH::Planet::HomeCenter).GetSafeNormal();
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(DebugLanding),true,&Pawn);
        for (int32 I = bSelf ? 0 : 1; I <= 16; ++I)
        {
            const auto Side = Anchor.GetRotation().GetRightVector().RotateAngleAxis(45.*I,Up);
            const auto Point = Anchor.GetLocation() + Side * (I == 0 ? 0. : I <= 8 ? 220. : 500.);
            FHitResult Hit;
            if (!Pawn.GetWorld()->LineTraceSingleByChannel(Hit,Point+Up*1000.,Point-Up*1000.,ECC_Visibility,Query) ||
                Up.Dot(Hit.ImpactNormal) < .8) continue;
            const FVector Target = Hit.ImpactPoint + Up * 102.;
            if (!Pawn.TeleportTo(Target,Anchor.Rotator())) continue;
            Pawn.GetCharacterMovement()->StopMovementImmediately();
            Pawn.ForceNetUpdate();
            return true;
        }
        return false;
    }
}

bool FGHDebugCommands::OwnsClock(const UWorld* World) const
{
    return ClockWorld.Get() == World && (bPaused || PreviousScale.IsSet());
}

FGHDebugReply FGHDebugCommands::Run(APlayerController& Operator, const FGHDebugBatch& Batch)
{
    auto* World = Operator.GetWorld();
    if (!GH::Debug::Enabled() || !World || World->GetNetMode() != NM_DedicatedServer || !Operator.HasAuthority())
        return Result(TEXT("Denied"),TEXT("未启用调试指令"));
    const double N = Batch.Argument;
    const auto Is = [&](const TCHAR* Name){return Batch.Command.Equals(Name,ESearchCase::CaseSensitive);};
    const auto Invalid = []{return Result(TEXT("Invalid"),TEXT("指令、目标或参数不符合要求"));};
    if (!Batch.Changes.IsEmpty() || Batch.Base != 0 || !FMath::IsFinite(N)) return Invalid();
    const bool bSwitch = N == 0 || N == 1;
    if (Is(TEXT("TimeScale")) || Is(TEXT("Pause")))
    {
        if (Batch.Target != INDEX_NONE || Batch.Life != 0) return Invalid();
        auto* Settings = World->GetWorldSettings();
        auto* Mode = World->GetAuthGameMode();
        if (!Settings || !Mode || !Operator.GetPlayerState<APlayerState>()) return Result(TEXT("Busy"),TEXT("世界未就绪"));
        if (Is(TEXT("Pause")))
        {
            if (!bSwitch) return Invalid();
            if (Settings->GetPauserPlayerState() && Settings->GetPauserPlayerState() != Operator.GetPlayerState<APlayerState>())
                return Result(TEXT("Busy"),TEXT("请由原操作者恢复暂停"));
            if (bPaused == bool(N)) return Result(TEXT("Unchanged"),TEXT("暂停状态未变化"));
            // 引擎销毁控制器时会清除此对象绑定的暂停委托，避免把暂停遗留给观察端。
            if (N ? !Mode->SetPause(&Operator,FCanUnpause::CreateWeakLambda(&Operator,[]{return true;})) :
                !Mode->ClearPause())
                return Result(TEXT("Busy"),TEXT("当前无法切换暂停状态"));
            bPaused = bool(N);
        }
        else
        {
            if (N < .1 || N > 3. || N < Settings->MinGlobalTimeDilation || N > Settings->MaxGlobalTimeDilation)
                return Invalid();
            if (Settings->TimeDilation == float(N)) return Result(TEXT("Unchanged"),TEXT("世界时间倍率未变化"));
            if (!PreviousScale) PreviousScale = Settings->TimeDilation;
            CurrentScale = Settings->SetTimeDilation(float(N));
            if (CurrentScale == PreviousScale.GetValue()) PreviousScale.Reset();
        }
        ClockWorld = World;
        Settings->ForceNetUpdate();
        return Result(TEXT("Applied"),TEXT("世界时间已调整"));
    }
    const bool bSprint = Is(TEXT("SprintSpeed"));
    const auto& Sprint = GH::Debug::Def(EGHParam::Sprint);
    if (Batch.Target < 0 || Batch.Life <= 0 ||
        (bSprint ? N != 0. && (N < Sprint.Min || N > Sprint.Max) : N != FMath::FloorToDouble(N))) return Invalid();
    APlayerController* Target = nullptr;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        if (auto* PC = It->Get())
            if (const auto* Identity = PC->GetPlayerState<APlayerState>(); Identity && Identity->GetPlayerId() == Batch.Target)
            {
                Target = PC;
                break;
            }
    auto* Pawn = Target ? Target->GetPawn<AGHPlanetCharacter>() : nullptr;
    if (!IsValid(Pawn) || Pawn->GetController() != Target || Pawn->Actions().Life() != Batch.Life || Pawn->Health() <= 0)
        return Result(TEXT("TargetGone"),TEXT("玩家已离开、倒地或换代，请重新选择"));

    if (Is(TEXT("GiveWood")) || Is(TEXT("GiveMetal")))
    {
        auto* Bag = Target->FindComponentByClass<UGHInventoryComponent>();
        if (!Bag || !N || FMath::Abs(N) > 10000) return Invalid();
        GH::Inventory::FAmounts Changes{};
        Changes[Is(TEXT("GiveWood")) ? GH::Inventory::Wood : GH::Inventory::Metal] = int32(N);
        FText Error;
        if (!Bag->ApplyMaterials(Changes,Bag->GetSnapshot().Revision,Error))
            return Result(TEXT("Invalid"),*Error.ToString());
        return Result(TEXT("Applied"),TEXT("指定玩家库存已调整"));
    }
    if (Is(TEXT("Dismantle")))
        return N >= 1 && N <= MAX_int32 ? RemovePiece(*Pawn,int32(N)) : Invalid();

    auto& Moves = Pawn->Actions();
    if (bSprint || Is(TEXT("Invincible")) || Is(TEXT("InfiniteStamina")) || Is(TEXT("Fly")))
    {
        if (!bSprint && !bSwitch) return Invalid();
        Effects.RemoveAll([](const FOverride& Active)
            { return !Active.Player.IsValid() || Active.Player->Actions().Life() != Active.Life; });
        auto* Active = Effects.FindByPredicate([Pawn](const FOverride& Entry){return Entry.Player.Get()==Pawn;});
        if (!Active)
        {
            Active = &Effects.AddDefaulted_GetRef();
            Active->Player = Pawn;
            Active->Life = Batch.Life;
        }
        if (bSprint)
        {
            if (!Active->bSprint && Pawn->DebugSprint() != 0.f)
                return Result(TEXT("Busy"),TEXT("快跑覆盖不属于此调试连接"));
            if (Pawn->DebugSprint() == float(N)) return Result(TEXT("Unchanged"),TEXT("快跑覆盖未变化"));
            Pawn->SetDebugSprint(float(N));
            if (Pawn->DebugSprint() != float(N)) return Invalid();
            Active->bSprint = N != 0.;
            return Result(TEXT("Applied"),Active->bSprint ? TEXT("本次生命单独设置快跑速度") : TEXT("已恢复公共快跑速度"));
        }
        const bool bOn = N == 1;
        auto* Move = Pawn->GetCharacterMovement();
        const bool bFlight = Is(TEXT("Fly")), bShield = Is(TEXT("Invincible"));
        auto& Owned = bFlight ? Active->bFlight : bShield ? Active->bInvincible : Active->bEndless;
        auto& Mark = bShield ? Moves.InvincibleLife : Moves.InfiniteStaminaLife;
        if (!Owned && (bFlight ? Move->IsFlying() : Mark == Batch.Life))
            return Result(TEXT("Busy"),TEXT("效果不属于此调试连接"));
        if (Owned == bOn) return Result(TEXT("Unchanged"),TEXT("效果未变化"));
        if (bFlight)
        {
            if (bOn && (Pawn->Mount().IsMounted() || Pawn->GetTraversal() != EGHTraversal::None))
                return Result(TEXT("Busy"),TEXT("请先离开坐骑并结束移动动作"));
            if (bOn || Move->IsFlying()) Move->SetMovementMode(bOn ? MOVE_Flying : MOVE_Falling);
        }
        else Mark = bOn ? Batch.Life : 0;
        Owned = bOn;
        Pawn->ForceNetUpdate();
        return Result(TEXT("Applied"),bOn ? TEXT("临时效果已开启") : TEXT("临时效果已关闭"));
    }
    if (N != 0.) return Invalid();
    if (Is(TEXT("Heal")) || Is(TEXT("Stamina")))
        return GH::Debug::Refill(*Pawn,Is(TEXT("Heal"))) ? Result(TEXT("Applied"),TEXT("已恢复至当前上限")) :
            Result(TEXT("Unchanged"),TEXT("已经达到上限"));
    if (Is(TEXT("Teleport")))
    {
        auto* Host = Operator.GetPawn<AGHPlanetCharacter>();
        if (!Host || !Host->Health() || Pawn->Mount().IsMounted() || !Moves.Allows(EGHMotion::Interact))
            return Result(TEXT("Busy"),TEXT("请先结束战斗或离开坐骑"));
        const auto Anchor = Host == Pawn ? Pawn->LandingPose : Host->GetActorTransform();
        return MoveToGround(*Pawn,Anchor,Host == Pawn) ? Result(TEXT("Applied"),TEXT("已传送至安全地表")) :
            Result(TEXT("Invalid"),TEXT("未找到可通行的落点"));
    }
    if (Is(TEXT("SpawnBeast")) || Is(TEXT("RefreshBeast")))
    {
        const auto* Session = Target->FindComponentByClass<UGHJourney>();
        auto* Camp = Session ? Session->State().Camp.Get() : nullptr;
        if (!IsValid(Camp)) return Result(TEXT("Busy"),TEXT("目标玩家需要先连接公共营地"));
        auto* Beast = Camp->Beast.Get();
        if (Is(TEXT("SpawnBeast")))
        {
            if (IsValid(Beast)) return Result(TEXT("Busy"),TEXT("已有训练兽，倒地时可刷新"));
            const auto Status = Camp->SummonBeast(*Pawn, GH::Quests::DefaultMonster);
            if (Status == EGHResult::NoTarget) return Result(TEXT("Invalid"),TEXT("附近没有合适的空地"));
            if (Status == EGHResult::Missing) return Result(TEXT("Invalid"),TEXT("训练兽配置不可用"));
            if (Status != EGHResult::Success) return Result(TEXT("Invalid"),TEXT("训练兽初始化失败"));
        }
        else
        {
            if (!IsValid(Beast) || Beast->Health() || Beast->Phase() != EGHBeastPhase::Down ||
                Beast->Encounter() == MAX_int32) return Result(TEXT("Invalid"),TEXT("只能刷新已倒地训练兽"));
            Beast->Respawn();
            Beast->Tick(0.f);
            if (!IsValid(Beast) || !Beast->Health()) return Result(TEXT("Invalid"),TEXT("无法刷新训练兽"));
        }
        return Result(TEXT("Applied"),TEXT("训练兽已就绪"));
    }
    return Invalid();
}

void FGHDebugCommands::Close()
{
    for (const auto& Entry : Effects)
    {
        auto* Pawn = Entry.Player.Get();
        if (!Pawn || Pawn->Actions().Life() != Entry.Life) continue;
        if (Entry.bInvincible) Pawn->Actions().InvincibleLife = 0;
        if (Entry.bEndless) Pawn->Actions().InfiniteStaminaLife = 0;
        if (Entry.bSprint) Pawn->SetDebugSprint(0.f);
        if (Entry.bFlight && Pawn->GetCharacterMovement()->IsFlying())
            Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Pawn->ForceNetUpdate();
    }
    Effects.Reset();
    // 控制器可能已进入销毁流程，使用创建覆盖的世界恢复时间。
    auto* World = ClockWorld.Get();
    if (!World || World->bIsTearingDown) return;
    auto* Settings = World->GetWorldSettings();
    if (!Settings) return;
    if (bPaused)
        if (auto* Mode = World->GetAuthGameMode(); Mode && Mode->IsPaused()) Mode->ClearPause();
    if (PreviousScale && Settings->TimeDilation == CurrentScale)
        Settings->SetTimeDilation(PreviousScale.GetValue());
    Settings->ForceNetUpdate();
    ClockWorld.Reset();
    PreviousScale.Reset();
    bPaused = false;
}
#endif
