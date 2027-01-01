#include "Debug/GHDebugAuthority.h"
#include "Debug/Commands/GHDebugCommands.h"
#include "Debug/GHDebug.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Galaxy/GHPlayerIdentity.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "UObject/ObjectKey.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
#include "Abilities/GHSkillCatalog.h"
#include "Engine/Engine.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "Planet/GHPlanetFrame.h"
#include "Planet/GHPlanetCharacter.h"
#endif

namespace GH::Debug
{
#if !UE_BUILD_SHIPPING
    namespace
    {
        struct FReceiptEntry
        {
            FGHDebugBatch Batch;
            FGHDebugReply Reply;
        };

        struct FWriter
        {
            TWeakObjectPtr<UNetConnection> Connection;
            int32 Session = 0;
            int32 Highest = 0;
            TArray<FReceiptEntry> History;
            double WindowStart = 0;
            int32 Count = 0;
            FGHDebugCommands Commands;
        };

        // 进程凭据仅兑换一次。各控制器的权限和回执随本局组件销毁。
        TArray<FString> Tickets;
        TMap<TObjectKey<UGHDebugComponent>, FWriter> Writers;

        bool Consume(TArray<FString>& Allowed, const FString& Ticket)
        {
            if (Ticket.IsEmpty() || Ticket.Len() > 128) return false;
            return Allowed.RemoveAll([&](const FString& Candidate)
            {
                return Candidate.Equals(Ticket, ESearchCase::CaseSensitive);
            }) > 0;
        }

        UNetConnection* LocalConnection(const UGHDebugComponent& Component)
        {
            const auto* PC = Cast<APlayerController>(Component.GetOwner());
            if (!Enabled() || !PC || !PC->HasAuthority() || PC->GetNetMode() != NM_DedicatedServer) return nullptr;
            auto* Connection = PC->GetNetConnection();
            if (!Connection || Connection->GetConnectionState() != USOCK_Open) return nullptr;
            return GH::Players::IsLoopback(Connection) ? Connection : nullptr;
        }

        bool Grant(UGHDebugComponent& Component, const FString& Ticket)
        {
            auto* Connection = LocalConnection(Component);
            if (!Connection || Component.SessionId() <= 0) return false;
            if (const auto* Existing = Writers.Find(&Component))
                return Existing->Connection.Get() == Connection && Existing->Session == Component.SessionId();
            if (!Consume(Tickets, Ticket)) return false;
            auto& Writer = Writers.Add(&Component);
            Writer.Connection = Connection;
            Writer.Session = Component.SessionId();
            UE_LOG(LogTemp, Display, TEXT("GHDebug grant session=%d owner=%s"),
                Writer.Session, *GetNameSafe(Component.GetOwner()));
            return true;
        }

        void Revoke(UGHDebugComponent& Component)
        {
            if (auto* Writer = Writers.Find(&Component)) Writer->Commands.Close();
            Writers.Remove(&Component);
        }

        FGHDebugReply Reject(const FGHDebugBatch& Batch, const TCHAR* Status, const TCHAR* Detail, int32 Revision=0)
        {
            FGHDebugReply Reply;
            Reply.Session = Batch.Session;
            Reply.Request = Batch.Request;
            Reply.Status = Status;
            Reply.Detail = Detail;
            Reply.Revision = Revision;
            return Reply;
        }

        FGHDebugReply Process(FWriter& Writer, UGHDebugTuning& Store, const FGHDebugBatch& Batch,
            const FString& Owner, double Now, APlayerController* Operator = nullptr)
        {
            if (Batch.Session != Writer.Session)
                return Reject(Batch,TEXT("Denied"),TEXT("调试会话已过期"));
            if (Batch.Request <= 0 || Batch.Changes.Num() > GH::Debug::MaxBatchChanges || Batch.Command.Len() > 64)
                return Reject(Batch,TEXT("Invalid"),TEXT("编号或批次长度无效"));
            const int32 Revision = !Batch.Changes.IsEmpty() && GH::Debug::Valid(Batch.Changes[0].Id())
                ? Store.Revision(Batch.Changes[0].Id()) : 0;
            // 授权后先查原始请求，允许基版已经过期的包重取回执。
            if (Batch.Request <= Writer.Highest)
            {
                const auto* Cached = Writer.History.FindByPredicate([&](const FReceiptEntry& Entry)
                    { return Entry.Batch.Request == Batch.Request; });
                if (!Cached) return Reject(Batch,TEXT("Stale"),TEXT("请求已超出回执缓存"),Revision);
                if (Cached->Batch != Batch || !Cached->Batch.Command.Equals(Batch.Command, ESearchCase::CaseSensitive))
                    return Reject(Batch,TEXT("Invalid"),TEXT("请求编号重复且内容不一致"),Revision);
                auto Replay = Cached->Reply;
                Replay.bReplay = true;
                return Replay;
            }
            if (Now - Writer.WindowStart >= 1.)
            {
                Writer.WindowStart = Now;
                Writer.Count = 0;
            }
            if (Writer.Count >= 30) return Reject(Batch,TEXT("Busy"),TEXT("调试请求过于频繁"),Revision);
            ++Writer.Count;
            Writer.Highest = Batch.Request;
            FGHDebugReply Reply;
            FString Delta;
            if (!Batch.Command.IsEmpty() && Operator)
            {
                bool bClockBusy = false;
                if (Batch.Command == TEXT("TimeScale") || Batch.Command == TEXT("Pause"))
                    for (const auto& Entry : Writers)
                        if (&Entry.Value != &Writer && Entry.Value.Commands.OwnsClock(Operator->GetWorld()))
                        {
                            bClockBusy = true;
                            break;
                        }
                Reply = bClockBusy ? Reject(Batch,TEXT("Busy"),TEXT("请由原操作者恢复世界时间")) :
                    Writer.Commands.Run(*Operator,Batch);
                if (Reply.Ok()) Delta = FString::Printf(TEXT(" command=%s argument=%.17g"),*Batch.Command,Batch.Argument);
            }
            else if (!Batch.Command.IsEmpty() || Batch.Target != INDEX_NONE || Batch.Actor != FGHActorIntent{} || Batch.Argument != 0.)
                Reply = Reject(Batch,TEXT("Invalid"),TEXT("不支持此指令或目标"),Revision);
            else
            {
                for (const auto& Change : Batch.Changes)
                {
                    if (!GH::Debug::Valid(Change.Id())) continue;
                    const P Id = Change.Id();
                    Delta += FString::Printf(TEXT(" %s=%.17g->%.17g%s"),Def(Id).Key,Store.Get(Id),
                        Change.Reset ? Store.Baseline(Id) : Change.Value, Change.Reset ? TEXT("(reset)") : TEXT(""));
                }
                Reply = Store.Apply(Batch,false);
            }
            Reply.Session = Batch.Session;
            Reply.Request = Batch.Request;
            UE_LOG(LogTemp, Display,
                TEXT("GHDebug write session=%d owner=%s request=%d target=%d life=%d base=%d revision=%d result=%s t=%.3f%s"),
                Batch.Session, *Owner, Batch.Request, Batch.Target, Batch.Actor.Life, Batch.Base, Reply.Revision,
                *Reply.Status, Now, *Delta);
            if (Writer.History.Num() == 32) Writer.History.RemoveAt(0,1,EAllowShrinking::No);
            Writer.History.Add(FReceiptEntry{Batch, Reply});
            return Reply;
        }

        FGHDebugReply Decide(UGHDebugComponent& Component, const FGHDebugBatch& Batch)
        {
            auto* Writer = Writers.Find(&Component);
            auto* Store = Component.Tuning();
            if (!Component.CanWrite() || !Writer || !Store || !Writer->Connection.IsValid() ||
                Writer->Connection.Get() != LocalConnection(Component) || Component.SessionId() != Writer->Session)
                return Reject(Batch,TEXT("Denied"),TEXT("连接没有调试写入权限"));
            return Process(*Writer,*Store,Batch,GetNameSafe(Component.GetOwner()),FPlatformTime::Seconds(),
                Cast<APlayerController>(Component.GetOwner()));
        }
    }
#endif

    void StartAuthority()
    {
#if !UE_BUILD_SHIPPING
        if (!IsRunningDedicatedServer() || !Enabled()) return;
        Tickets.Reset();
        const auto Primary = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_DEBUG_TICKET"));
        FPlatformMisc::SetEnvironmentVar(TEXT("GH_DEBUG_TICKET"), TEXT(""));
        if (!Primary.IsEmpty() && Primary.Len() <= 128) Tickets.Add(Primary);
#if WITH_DEV_AUTOMATION_TESTS
        // 仅显式启用双写验证的专服允许第二枚不同的凭据。普通调试局始终只有一名操作者。
        if (!Tickets.IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("GHDebugRace")))
        {
            const auto Other = FPlatformMisc::GetEnvironmentVariable(TEXT("GH_DEBUG_TICKET_2"));
            if (!Other.IsEmpty() && Other.Len() <= 128 && !Primary.Equals(Other,ESearchCase::CaseSensitive))
                Tickets.Add(Other);
        }
        FPlatformMisc::SetEnvironmentVar(TEXT("GH_DEBUG_TICKET_2"), TEXT(""));
#endif
        UGHDebugComponent::Authorize.BindStatic(&Grant);
        UGHDebugComponent::Decide.BindStatic(&Decide);
        UGHDebugComponent::Closed.BindStatic(&Revoke);
#endif
    }

    void StopAuthority()
    {
#if !UE_BUILD_SHIPPING
        UGHDebugComponent::Authorize.Unbind();
        UGHDebugComponent::Decide.Unbind();
        UGHDebugComponent::Closed.Unbind();
        for (auto& Entry : Writers) Entry.Value.Commands.Close();
        Writers.Reset();
        Tickets.Reset();
#endif
    }

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
    IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHDebugAuthorityTest, "GalaxyHaven.Server.DebugAuthority",
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

    bool FGHDebugAuthorityTest::RunTest(const FString&)
    {
        TArray<FString> Allowed{TEXT("TestA"),TEXT("TestB")};
        TestFalse(TEXT("空凭据"),Consume(Allowed,TEXT("")));
        TestFalse(TEXT("凭据大小写不能混用"),Consume(Allowed,TEXT("testa")));
        TestTrue(TEXT("首次兑换"),Consume(Allowed,TEXT("TestA")));
        TestFalse(TEXT("同一凭据不能再次授权"),Consume(Allowed,TEXT("TestA")));
        TestTrue(TEXT("第二个凭据独立授权"),Consume(Allowed,TEXT("TestB")));

        auto* World = UWorld::CreateWorld(EWorldType::Game,false);
        auto* Store = World->GetSubsystem<UGHDebugTuning>();
        if (!TestNotNull(TEXT("本局参数"), Store))
        {
            World->DestroyWorld(false);
            return false;
        }
        // 固定样例从版本 7 开始，不依赖任何真实登录凭据。
        auto State = Store->Snapshot(1);
        for (const auto& Field : Definitions())
            if (!FCString::Strcmp(Def(P::SnapEnter).Domain, Field.Domain))
                State.Revisions[uint16(Field.Id)] = 7;
        Store->Receive(State);
        FWriter A, B;
        A.Session = 1;
        B.Session = 2;
        FGHDebugBatch Batch;
        Batch.Session = A.Session;
        Batch.Request = 41;
        Batch.Base = 7;
        Batch.Changes = {{P::SnapEnter,14},{P::SnapExit,20}};
        const auto Send = [&] { return Process(A,*Store,Batch,TEXT("A"),1.); };
        const auto Applied = Send();
        TestTrue(TEXT("双字段同版"),Applied.Status == TEXT("Applied") && Applied.Revision == 8);
        TestTrue(TEXT("原回执重放"),Send().bReplay && Send().Revision == 8);
        TestEqual(TEXT("其他会话拒绝"),Process(B,*Store,Batch,TEXT("B"),1.).Status,FString(TEXT("Denied")));
        auto Other = Batch;
        Other.Session = B.Session;
        Other.Changes[0].Value = 12;
        TestEqual(TEXT("抢同一基版只能一端提交"),Process(B,*Store,Other,TEXT("B"),1.).Status,FString(TEXT("Stale")));
        Batch.Changes[0].Value = 12;
        TestEqual(TEXT("同号改参"),Send().Status,FString(TEXT("Invalid")));
        ++Batch.Request;
        TestEqual(TEXT("过期基版"),Send().Status,FString(TEXT("Stale")));
        ++Batch.Request;
        Batch.Base = 8;
        Batch.Changes = {{P::SnapEnter,21},{P::SnapExit,18}};
        TestEqual(TEXT("非法联动"),Send().Status,FString(TEXT("Invalid")));
        ++Batch.Request;
        Batch.Changes = {{P::SnapEnter,14},{P::SnapExit,20}};
        TestEqual(TEXT("值未变"),Send().Status,FString(TEXT("Unchanged")));
        TestTrue(TEXT("拒绝不变版"),Store->Revision(P::SnapExit) == 8 && Store->Get(P::SnapEnter) == 14.);
        ++Batch.Request;
        Batch.Changes = {{P::SnapEnter,0,true},{P::SnapExit,0,true}};
        TestTrue(TEXT("恢复本局基线"),Send().Revision == 9 && Store->Get(P::SnapEnter) == 10. &&
            Store->Get(P::SnapExit) == 15. && !Store->HasOverride(P::SnapEnter));
        Batch.Base = 9;
        Batch.Request = 46;
        A.Count = 30;
        TestEqual(TEXT("限制单连接频率"),Send().Status,FString(TEXT("Busy")));
        TestTrue(TEXT("窗口恢复"),Process(A,*Store,Batch,TEXT("A"),2.).Ok());
        // 显式剔除首项，验证命中高水位但已无缓存时不会重提。
        A.History.RemoveAt(0);
        Batch.Request = 41;
        TestEqual(TEXT("已淘汰请求号"),Send().Status,FString(TEXT("Stale")));
        TestEqual(TEXT("拒绝无副作用"),Store->Revision(P::SnapEnter),9);
        World->DestroyWorld(false);
        if (!Enabled()) return true;

        // 在真实专服世界创建临时操作端和不同的目标，不触碰登录玩家。
        UWorld* Match = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetNetMode() == NM_DedicatedServer)
            {
                Match = Context.World();
                break;
            }
        if (!TestNotNull(TEXT("需要专服世界"),Match)) return false;
        auto* Operator = Match->SpawnActor<APlayerController>();
        auto* Target = Match->SpawnActor<APlayerController>();
        const auto Coordinates = GH::Planet::FrameFor(Match);
        auto* Pawn = Match->SpawnActor<AGHExplorerCharacter>(Coordinates.ToWorld(FVector(0,0,300)),
            FRotator::ZeroRotator);
        auto* Host = Match->SpawnActor<AGHExplorerCharacter>(Coordinates.ToWorld(FVector(4,0,300)),
            FRotator::ZeroRotator);
        FGHDebugCommands Commands;
        ON_SCOPE_EXIT
        {
            Commands.Close();
            if (IsValid(Host)) Host->Destroy();
            if (IsValid(Pawn)) Pawn->Destroy();
            if (IsValid(Target)) Target->Destroy();
            if (IsValid(Operator)) Operator->Destroy();
        };
        if (!TestTrue(TEXT("临时控制器"),Operator && Target && Pawn && Host &&
            Operator->GetPlayerState<APlayerState>() && Target->GetPlayerState<APlayerState>())) return false;
        Operator->GetPlayerState<APlayerState>()->SetPlayerId(MAX_int32-2);
        Target->GetPlayerState<APlayerState>()->SetPlayerId(MAX_int32-1);
        Operator->Possess(Host);
        Target->Possess(Pawn);
        auto* Settings = Match->GetWorldSettings();
        auto* Mode = Match->GetAuthGameMode();
        if (!TestTrue(TEXT("世界处于运行状态"),Settings && Mode && !Mode->IsPaused())) return false;
        const float InitialScale = Settings->TimeDilation;
        const auto Command = [&](const TCHAR* Name, double Value, bool bGlobal = false)
        {
            FGHDebugBatch Request;
            Request.Command = Name;
            Request.Target = bGlobal ? INDEX_NONE : MAX_int32-1;
            if (!bGlobal) Request.Actor.Capture(*Pawn);
            Request.Argument = Value;
            return Commands.Run(*Operator,Request).Status == TEXT("Applied");
        };
        Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        using GH::Skills::DefaultDash;
        const auto* Skill = GH::Skills::Resolve(Match, DefaultDash);
        TestTrue(TEXT("真实疾步扣费后只补足目标体力"), Skill && Pawn->GrantSkill(DefaultDash) &&
            Pawn->TryDash(FGHActorAuthority(*Pawn), *Skill) &&
            Pawn->Stamina()==75 && Command(TEXT("Stamina"),0) && Pawn->Stamina()==100 && Host->Stamina()==100 &&
            Pawn->DashCooldownMs(DefaultDash)>0);
        Pawn->Actions().Clear();
        const auto EnableOverrides = [&]
        {
            return Command(TEXT("Invincible"),1) && Command(TEXT("InfiniteStamina"),1) &&
                Command(TEXT("SprintSpeed"),825.5) && Command(TEXT("Fly"),1);
        };
        TestTrue(TEXT("调整单个角色"),EnableOverrides() && Pawn->GetCharacterMovement()->IsFlying() && Pawn->DebugSprint()==825.5f &&
            Host->DebugSprint()==0.f && !Host->Actions().InvincibleLife && !Host->Actions().InfiniteStaminaLife);
        FGHDebugBatch Switch;
        Switch.Command = TEXT("SprintSpeed");
        Switch.Target = MAX_int32-2;
        Switch.Actor.Capture(*Host);
        Switch.Argument = 630.;
        TestTrue(TEXT("切换目标不串改旧目标"),Commands.Run(*Operator,Switch).Ok() &&
            Host->DebugSprint()==630.f && Pawn->DebugSprint()==825.5f);
        FGHDebugCommands OtherWriter;
        Switch.Argument = 0.;
        TestTrue(TEXT("其他操作者不可收回当前操作者的效果"),
            OtherWriter.Run(*Target,Switch).Status==TEXT("Busy") && Host->DebugSprint()==630.f);
        OtherWriter.Close();
        TestTrue(TEXT("注销其他连接不影响本次效果"),Host->DebugSprint()==630.f && Pawn->DebugSprint()==825.5f);
        Switch.Target = MAX_int32-1;
        Switch.Argument = 775.;
        Switch.Actor.Capture(*Pawn);
        Target->UnPossess();
        Target->Possess(Pawn);
        TestTrue(TEXT("同人同命重新接管，旧指令和临时效果均失效"),
            Pawn->Actions().Life()==Switch.Actor.Life && Pawn->ControlId()!=Switch.Actor.Control &&
            Commands.Run(*Operator,Switch).Status==TEXT("TargetGone") &&
            !Pawn->Actions().InvincibleLife && !Pawn->Actions().InfiniteStaminaLife &&
            !Pawn->GetCharacterMovement()->IsFlying() && Pawn->DebugSprint()==0.f);
        Switch.Actor.Capture(*Pawn);
        Switch.Actor.Source = Host;
        TestTrue(TEXT("代次一致也不能换角色"),Commands.Run(*Operator,Switch).Status==TEXT("TargetGone"));
        Switch.Actor.Source = Pawn;
        TestTrue(TEXT("重新选择后可设置覆盖"),OtherWriter.Run(*Target,Switch).Ok());
        Commands.Close();
        TestTrue(TEXT("旧连接退出不撤销新接管后的覆盖"),Pawn->DebugSprint()==775.f && Host->DebugSprint()==0.f);
        OtherWriter.Close();
        TestTrue(TEXT("新连接能正常撤销，再次调试生效"),Pawn->DebugSprint()==0.f && EnableOverrides());
        TestTrue(TEXT("调整时间并暂停"),Command(TEXT("TimeScale"),.5,true) && Command(TEXT("Pause"),1,true) &&
            Settings->TimeDilation == .5f && Mode->IsPaused() && Commands.OwnsClock(Match));
        Operator->Destroy();
        Commands.Close();
        TestTrue(TEXT("操作端注销后清除临时效果"),!Pawn->Actions().InvincibleLife && !Pawn->Actions().InfiniteStaminaLife &&
            !Pawn->GetCharacterMovement()->IsFlying() && Pawn->DebugSprint()==0.f);
        TestTrue(TEXT("操作端销毁后恢复世界时钟"),!Mode->IsPaused() && !Commands.OwnsClock(Match) &&
            Settings->TimeDilation == InitialScale);
        return true;
    }
#endif
}
