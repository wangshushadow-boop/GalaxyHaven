#include "Planet/GHPlanetCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHArcheryQuiverTest, "GalaxyHaven.Server.ArcheryQuiver",
    EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FGHArcheryQuiverTest::RunTest(const FString&)
{
    UWorld* World = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (Context.World() && Context.World()->GetNetMode()==NM_DedicatedServer) World = Context.World();
    if (!TestNotNull(TEXT("箭袋专服"),World)) return false;

    struct FRun
    {
        double Start = FPlatformTime::Seconds(), Ready = 0.;
        TWeakObjectPtr<AGHPlanetCharacter> Rider;
        int32 Revision = 0, Seat = 0;
    };
    const auto Run = MakeShared<FRun>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([World,Run,this]
    {
        const double Now = FPlatformTime::Seconds();
        if (Now-Run->Start > 110.)
        {
            AddError(TEXT("等待拾取、补箭与座位失效超时"));
            return true;
        }
        if (!Run->Rider.IsValid())
        {
            for (auto It=World->GetPlayerControllerIterator(); It; ++It)
            {
                auto* PC = It->Get();
                auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
                if (!Pawn || !Pawn->Ranged() || !Pawn->Mount() || Pawn->HeldItem()!=EGHHeldItem::Bow) continue;
                auto* Bag = PC->FindComponentByClass<UGHInventoryComponent>();
                if (!TestNotNull(TEXT("箭袋"),Bag)) return true;
                // 只布置现场。之后拾取、开弓、制箭和上车全部由客户端输入触发。
                Run->Rider = Pawn;
                Run->Revision = Bag->GetSnapshot().Revision;
                while (Bag->ArrowCount()>1)
                    if (!TestTrue(TEXT("保留最后一箭"),Bag->SpendArrow())) return true;
                const auto Site = AGHGroundItem::FindSite(*Pawn);
                auto* Item = Site ? World->SpawnActor<AGHGroundItem>(Site->GetLocation(), Site->Rotator()) : nullptr;
                if (!TestNotNull(TEXT("地面木材"), Item)) return true;
                Item->Contents = FGHBagSlot(GH::Pack::EEntry::Wood);
                return false;
            }
            return false;
        }
        auto& Rider = *Run->Rider.Get();
        auto& Seat = *Rider.Mount();
        auto& Ranged = *Rider.Ranged();
        if (Seat.HasSeat())
        {
            if (!Seat.IsMounted() || !Ranged.DrawingBow()) return false;
            if (!Run->Ready) Run->Ready = Now+.8;
            if (Now < Run->Ready) return false;
            Run->Seat = Seat.SeatRevision();
            Seat.DestroySeat();
            Run->Ready = Now+.6;
            return false;
        }
        if (Now < Run->Ready || Rider.HeldItem()!=EGHHeldItem::Sword) return false;
        auto* Controller = Rider.GetController();
        if (!TestNotNull(TEXT("射手仍在线"),Controller)) return true;
        auto* Bag = Controller->FindComponentByClass<UGHInventoryComponent>();
        TestTrue(TEXT("座位销毁后不能再上车"),!Seat.IsMounted() && Seat.SeatRevision()>Run->Seat && !Seat.TryMount());
        TestTrue(TEXT("只发射一箭，拾取与制箭各提交一次"),Ranged.BowShots()==1 && !Ranged.DrawingBow() &&
            Bag && Bag->ArrowCount()==10 && Bag->GetSnapshot().Revision==Run->Revision+2);
        return true;
    }));
    return true;
}
#endif
