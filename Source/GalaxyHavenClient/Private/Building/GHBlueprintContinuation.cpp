#include "Building/SGHBlueprintPanel.h"
#include "Building/GHBlueprintComponent.h"
#include "Building/GHBuildText.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/GHInventoryComponent.h"
#include "Planet/GHPlanetCharacter.h"
#include "Planet/SGHPlanetView.h"

namespace GH::Building
{
    // 单次确认锁定原址。每批都等权威建筑、库存与原址同步后再预览，不能自动补回中途被拆的件。
    void SBlueprintPanel::AdvancePartition(const FGHBuildReply& Reply, const AGHGalaxyGameState& Scene)
    {
        auto* Book = Service();
        const auto* Record = Book->Sites().FindByPredicate([&](const auto& Item){ return Item.Id == Reply.SiteId; });
        if (!Record || Record->Revision < Submitted.SiteRevision+1)
        {
            Notice = TEXT("本批已完成，正在同步原址");
            if (Book->SiteTransferActive()) Deadline = FPlatformTime::Seconds()+10.;
            return;
        }

        Site = Reply.SiteId;
        Turns = Lift = 0;
        bMirror = false;
        const auto* Bag = View->Player->FindComponentByClass<UGHInventoryComponent>();
        const int32 Expected = Remaining;
        const bool bCurrent = Scene.GetBuildRevision() == Reply.Revision &&
            Scene.GetTerrainRevision() == Submitted.TerrainRevision &&
            Bag && Bag->GetSnapshot().Revision == Reply.InventoryRevision &&
            Record->Revision == Submitted.SiteRevision+1 &&
            (!Submitted.SiteRevision || Submitted.BlueprintId == Site);
        FinishPlacement();
        NextUpdate = 0;
        if (!bCurrent || !View->Walker->Actions().Allows(EGHMotion::Tool) ||
            View->Walker->GetTraversal() != EGHTraversal::None)
        {
            Notice = TEXT("现场或角色状态变化，已暂停。请核对原址后继续");
            return;
        }
        FConstructionPlan Next;
        FGHBuildRequest Request;
        const auto Check = Book->Preview(FVector::ZeroVector,FVector::UpVector,0,false,false,0,Site,Next,Request);
        if (Check != EPlacement::Ready || Next.Added.IsEmpty() || Next.Added.Num()+Next.Deferred != Expected ||
            Request.PlacementRevision != Submitted.PlacementRevision)
        {
            Notice = Check == EPlacement::Ready ? TEXT("施工条件变化，请核对剩余构件") :
                FString(TEXT("已暂停，可在原址继续   ·   "))+BuildText::Reason(Check).ToString();
            return;
        }
        Operation = View->SubmitPlacement(Request);
        if (!Operation)
        {
            Notice = TEXT("施工已暂停，可在原址继续");
            return;
        }
        Remaining = Next.Deferred;
        Submitted = Request;
        SubmittedBy = View->Walker;
        bRetried = false;
        Deadline = View->Placements.Deadline();
        Notice = FString::Printf(TEXT("自动续建中，剩余 %d 件。右键暂停"),Expected);
    }
}
