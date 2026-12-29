#pragma once

namespace GH::Resource { class FHarvestReceipt; }

namespace GH::Quests
{
    void OnHarvest(const Resource::FHarvestReceipt& Receipt);
}
