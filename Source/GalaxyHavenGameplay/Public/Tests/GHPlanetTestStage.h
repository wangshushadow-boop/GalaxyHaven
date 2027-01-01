#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Planet/GHPlanetCharacter.h"
#include "Players/GHPlayerSession.h"
#include "Tests/AutomationCommon.h"
#include "Planet/GHHomeScene.h"

namespace GH::PlanetTests
{
    enum class EStage { EmptyServer, NetworkArchery };

    inline UWorld* FindServerWorld()
    {
        if (!GEngine) return nullptr;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* World = Context.World(); World && World->GetNetMode() == NM_DedicatedServer)
                return World;
        return nullptr;
    }

    struct FTestPlayer
    {
        APlayerController* PC = nullptr;
        AGHPlanetCharacter* Pawn = nullptr;
        UGHInventoryComponent* Bag = nullptr;
        UGHPlayerSession* Session = nullptr;
    };

    inline FTestPlayer SpawnPlayer(UWorld& World, const FVector& Origin)
    {
        FTestPlayer Out;
        Out.PC = World.SpawnActor<APlayerController>();
        Out.Pawn = World.SpawnActor<AGHPlanetCharacter>(Origin, FRotator::ZeroRotator);
        if (!Out.PC || !Out.Pawn) return Out;
        Out.Bag = NewObject<UGHInventoryComponent>(Out.PC);
        Out.Bag->RegisterComponent();
        Out.Bag->RestorePlayer({});
        Out.Session = NewObject<UGHPlayerSession>(Out.PC);
        Out.Session->RegisterComponent();
        Out.Session->RestorePlayer({});
        Out.PC->Possess(Out.Pawn);
        return Out;
    }

    inline UBoxComponent* AddBox(AActor& Stage, const FVector& Center, const FVector& Extent)
    {
        auto* Shape = NewObject<UBoxComponent>(&Stage);
        Shape->InitBoxExtent(Extent);
        Shape->SetWorldLocation(Center);
        Shape->SetCollisionObjectType(ECC_WorldStatic);
        Shape->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Shape->SetCollisionResponseToAllChannels(ECR_Block);
        Shape->RegisterComponent();
        return Shape;
    }

    inline UBoxComponent* AddFloor(AActor& Stage, const FVector& Origin, const FVector& Extent, double DropCm)
    {
        auto* Floor = AddBox(Stage, Origin - FVector(0., 0., DropCm), Extent);
        Floor->ComponentTags.Add(TEXT("HomeSurface"));
        return Floor;
    }

    inline FVector StageOrigin(const UGHPlanetInstance& Planet, double MinHeightM)
    {
        const double Height = FMath::Max(MinHeightM, Planet.Terrain()->OuterRadius() + 100.);
        return Planet.Frame().ToWorld(FVector(0., 0., Height));
    }

    // 最高规格星球外侧的独立平地。先让真实区块完成安装，再同步推进战斗或寻路。
    inline bool OnStage(FAutomationTestBase& Test, UWorld& World, TFunction<bool(AGHHomeScene*, FVector)> Run,
        EStage Stage = EStage::EmptyServer)
    {
        auto* Game = World.GetGameState<AGHGalaxyGameState>();
        if (!Test.TestTrue(TEXT("专服游戏状态与地形就绪"), Game && Game->Planet().Terrain())) return false;
        const FVector Origin = StageOrigin(Game->Planet(), 450.);
        const bool bShared = Stage == EStage::NetworkArchery;
        if (!bShared && !Test.TestTrue(TEXT("空服打开星球试验场景"), !Game->Planet().Scene() && Game->Planet().Open()))
            return false;
        const TWeakObjectPtr<AGHGalaxyGameState> State = Game;
        const TWeakObjectPtr<AGHHomeScene> Expected = Game->Planet().Scene();
        const double Start = FPlatformTime::Seconds();
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([&Test, State, Expected, bShared, Start, Origin, Run = MoveTemp(Run)]
        {
            if (!Test.TestTrue(TEXT("试验世界有效"), State.IsValid())) return true;
            auto* Scene = State->Planet().Scene();
            const bool bWaiting = FPlatformTime::Seconds() - Start < 60.;
            // 骑射中断用例与真实双端共享场景，开关场由游戏流程管理。
            if (bShared && !Scene && bWaiting) return false;
            if (!Test.TestTrue(TEXT("试验场景有效"), Scene && (bShared || Scene == Expected.Get()))) return true;
            const bool bReady = Scene->IsReady() && (bShared ?
                Scene->EnsureSight(Origin, Origin + FVector(12000., 0., 0.), 400.) :
                Scene->EnsureArea(FBox::BuildAABB(Origin, FVector(3800.)), 0.));
            if (!bReady && (Scene->IsLoading() || Scene->IsReady()) && bWaiting) return false;
            if (Test.TestTrue(TEXT("平地和射线所需区块激活"), bReady) && !Run(Scene, Origin) && !Test.HasAnyErrors())
                Test.AddError(TEXT("星球试验场景未能完成检查"));
            if (!bShared && State->Planet().Scene() == Scene) State->Planet().Close();
            return true;
        }));
        return true;
    }
}
#endif
