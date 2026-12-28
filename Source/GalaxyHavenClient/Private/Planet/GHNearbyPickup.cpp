#include "Planet/GHNearbyPickup.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHGroundItem.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"

namespace GH::Planet
{
    static AGHGroundItem* FindPickup(const AGHPlanetCharacter& Pawn)
    {
        // 库存随控制器保留，换角色时不能用新角色的查询结果向旧角色发请求。
        const auto* Player = Pawn.GetController<APlayerController>();
        if (!Player || Player->GetPawn() != &Pawn || !Pawn.IsLocallyControlled()) return nullptr;
        const auto* Bag = Player->FindComponentByClass<UGHInventoryComponent>();
        return Bag ? Bag->NearestItem() : nullptr;
    }

    void FNearbyPickup::Update(const AGHPlanetCharacter& Pawn)
    {
        const double Now = FPlatformTime::Seconds();
        if (Now < NextScan) return;
        NextScan = Now + .2;
        Target = FindPickup(Pawn);
    }

    AGHGroundItem* FNearbyPickup::ValidTarget() const
    {
        // 两次扫描之间包裹也可能被其他玩家取走或只剩一部分。
        auto* Item = Target.Get();
        return Item && !Item->IsActorBeingDestroyed() && Item->Contents.Count > 0 ? Item : nullptr;
    }

    TOptional<FNearbyPickup::FCandidate> FNearbyPickup::Candidate() const
    {
        const auto* Item = ValidTarget();
        if (!Item) return {};
        return FCandidate{Item->Contents.Item(), Item->Contents.Count, Item->StockMaterial, Item->StockShape};
    }

    void FNearbyPickup::Request(AGHPlanetCharacter* Pawn, TFunctionRef<void()> CancelBowInput)
    {
        // 缓存只用于提示。实际按键重新检查距离、遮挡、动作和库存。
        Target = Pawn ? FindPickup(*Pawn) : nullptr;
        auto* Item = ValidTarget();
        if (!Item) return;
        const int32 DrawRequest = Pawn->Ranged().BowRequest();
        CancelBowInput();
        Pawn->ServerPickUp(Item, DrawRequest);
    }
}
