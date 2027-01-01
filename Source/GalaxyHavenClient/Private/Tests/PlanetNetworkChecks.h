#pragma once

#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Planet/GHFallenRock.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    // 一服双端用例只匹配另一名玩家，避免把同场农工或守卫当作测试同伴。
    inline AGHPlanetCharacter* RemotePlayer(UWorld* World)
    {
        if (!World || World->GetNetMode() != NM_Client) return nullptr;
        for (auto* Pawn : TActorRange<AGHExplorerCharacter>(World))
            if (Pawn->GetLocalRole() == ROLE_SimulatedProxy && Pawn->GetPlayerState()) return Pawn;
        return nullptr;
    }

    // 平地可以没有落石。脚本再将数量与专服发布的记录比较。
    inline int32 CountReadyRocks(UWorld& World)
    {
        int32 Count = 0;
        for (auto* Rock : TActorRange<AGHFallenRock>(&World))
        {
            const auto* Mesh = Cast<UDynamicMeshComponent>(Rock->GetRootComponent());
            if (Rock->HasAuthority() || !Rock->GetRock() || !Mesh || !Mesh->IsCollisionEnabled() ||
                !Mesh->IsPhysicsStateCreated() || Mesh->GetMesh()->TriangleCount() == 0) return INDEX_NONE;
            ++Count;
        }
        return Count;
    }
}
