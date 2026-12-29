#pragma once

namespace GH::Resource { class FHarvestReceipt; }

namespace GH::Quests
{
    bool CanRecordHarvest(const Resource::FHarvestReceipt& Receipt);
    void OnHarvest(const Resource::FHarvestReceipt& Receipt);
}
