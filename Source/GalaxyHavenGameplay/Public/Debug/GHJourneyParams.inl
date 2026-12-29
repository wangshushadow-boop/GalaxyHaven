GH_PARAM(BuyMetalPrice, TEXT("Economy.BuyMetalPrice"), TEXT("金属买价"), TEXT("Economy"), TEXT("星币"), GH_CSV, 1, 100000, 1, true, TEXT("下次交易"), EOfferField::BuyPrice, TEXT("Metal"))
GH_PARAM(BuyBrickPrice, TEXT("Economy.BuyBrickPrice"), TEXT("砖块买价"), TEXT("Economy"), TEXT("星币"), GH_CSV, 1, 100000, 1, true, TEXT("下次交易"), EOfferField::BuyPrice, TEXT("Brick"))
GH_PARAM(SellMetalPrice, TEXT("Economy.SellMetalPrice"), TEXT("金属单价"), TEXT("Economy"), TEXT("星币"), GH_CSV, 1, 100000, 1, true, TEXT("下次交易"), EOfferField::SellPrice, TEXT("Metal"))
GH_PARAM(SellWoodPrice, TEXT("Economy.SellWoodPrice"), TEXT("木材单价"), TEXT("Economy"), TEXT("星币"), GH_CSV, 1, 100000, 1, true, TEXT("下次交易"), EOfferField::SellPrice, TEXT("Wood"))
GH_PARAM(SellMetalCount, TEXT("Economy.SellMetalCount"), TEXT("每次卖金属"), TEXT("Economy"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次交易"), EOfferField::SellQuantity, TEXT("Metal"))
GH_PARAM(SellWoodCount, TEXT("Economy.SellWoodCount"), TEXT("每次卖木材"), TEXT("Economy"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次交易"), EOfferField::SellQuantity, TEXT("Wood"))

GH_PARAM(OrderDurationMs, TEXT("Crafting.OrderDurationMs"), TEXT("木板加工时长"), TEXT("Crafting"), TEXT("ms"), GH_CSV, 10, 600000, 1, true, TEXT("下次开工"), EOfferField::WorkDuration, TEXT("Plank"))
GH_PARAM(OrderWood, TEXT("Crafting.OrderWood"), TEXT("每单投入木材"), TEXT("Crafting"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次开工"), EOfferField::WorkInput, TEXT("Wood"))
GH_PARAM(OrderPlanks, TEXT("Crafting.OrderPlanks"), TEXT("每单木板产出"), TEXT("Crafting"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次开工"), EOfferField::WorkOutput, TEXT("Plank"))
GH_PARAM(GearPlank, TEXT("Crafting.GearPlank"), TEXT("随身制作木板用量"), TEXT("Crafting"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次开工"), EOfferField::CraftInput, TEXT("Plank"))
GH_PARAM(GearMetal, TEXT("Crafting.GearMetal"), TEXT("随身制作金属用量"), TEXT("Crafting"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次开工"), EOfferField::CraftInput, TEXT("Metal"))
GH_PARAM(MillWood, TEXT("Crafting.MillWood"), TEXT("锯木厂木材"), TEXT("Facility"), TEXT("份"), GH_CSV, 1, 2048, 1, true, TEXT("下次开工"), EOfferField::FacilityInput, TEXT("Wood"))

GH_PARAM(CampReach, TEXT("Journey.CampReach"), TEXT("营地与工坊交互距离"), TEXT("Journey"), TEXT("cm"), 750, 10, 5000, 1, true, TEXT("下次交互"))
GH_PARAM(MillReach, TEXT("Journey.MillReach"), TEXT("锯木厂选址距离"), TEXT("Journey"), TEXT("cm"), 600, 10, 5000, 1, true, TEXT("下次交互"))
GH_PARAM(LearnPrice, TEXT("Journey.LearnPrice"), TEXT("学习疾步消耗"), TEXT("Journey"), TEXT("星币"), GH_CSV, 0, 100000, 1, true, TEXT("下次交互"))

GH_PARAM(QuestTarget, TEXT("Quest.QuestTarget"), TEXT("委托击败目标数"), TEXT("Quest"), TEXT("次"), GH_CSV, 1, 100, 1, true, TEXT("下次接单"))
GH_PARAM(QuestReward, TEXT("Quest.QuestReward"), TEXT("委托奖励"), TEXT("Quest"), TEXT("星币"), GH_CSV, 1, 1000000, 1, true, TEXT("下次接单"))

GH_PARAM(WoodYield, TEXT("Harvest.WoodYield"), TEXT("采木产量"), TEXT("Harvest"), TEXT("份"), 1, 1, 2048, 1, true, TEXT("下次采集"))
GH_PARAM(MetalYield, TEXT("Harvest.MetalYield"), TEXT("金属产量"), TEXT("Harvest"), TEXT("份"), 3, 1, 2048, 1, true, TEXT("下次采集"))
GH_PARAM(ResourceCooldownMs, TEXT("Harvest.ResourceCooldownMs"), TEXT("资源刷新延时"), TEXT("Harvest"), TEXT("ms"), 5000, 0, 600000, 1, true, TEXT("下次采集"))

GH_PARAM(LootOne, TEXT("Loot.LootOne"), TEXT("掉落一份权重"), TEXT("Loot"), TEXT("票"), GH_CSV, 0, 100000, 1, true, TEXT("下次击败"))
GH_PARAM(LootTwo, TEXT("Loot.LootTwo"), TEXT("掉落两份权重"), TEXT("Loot"), TEXT("票"), GH_CSV, 0, 100000, 1, true, TEXT("下次击败"))
GH_PARAM(LootThree, TEXT("Loot.LootThree"), TEXT("掉落三份权重"), TEXT("Loot"), TEXT("票"), GH_CSV, 0, 100000, 1, true, TEXT("下次击败"))

GH_PARAM(WoodLimit, TEXT("Inventory.WoodLimit"), TEXT("木材持有上限"), TEXT("Inventory"), TEXT("份"), 1000, 1, 100000, 1, true, TEXT("重算容量"))
GH_PARAM(MaterialLimit, TEXT("Inventory.MaterialLimit"), TEXT("其他材料持有上限"), TEXT("Inventory"), TEXT("份"), 2048, 1, 100000, 1, true, TEXT("重算容量"))

GH_PARAM(WoodTransfer, TEXT("Inventory.WoodTransfer"), TEXT("木材转移上限"), TEXT("Inventory"), TEXT("份"), 3, 1, 100000, 1, true, TEXT("下次交互"))
GH_PARAM(MaterialTransfer, TEXT("Inventory.MaterialTransfer"), TEXT("其他材料转移上限"), TEXT("Inventory"), TEXT("份"), 64, 1, 100000, 1, true, TEXT("下次交互"))
GH_PARAM(ChestReach, TEXT("Inventory.ChestReach"), TEXT("箱子交互距离"), TEXT("Inventory"), TEXT("cm"), 300, 10, 5000, 1, true, TEXT("下次交互"))
GH_PARAM(ChestCost, TEXT("Inventory.ChestCost"), TEXT("箱子木材消耗"), TEXT("Inventory"), TEXT("份"), 2, 1, 2048, 1, true, TEXT("下次交互"))
GH_PARAM(PickupReach, TEXT("Inventory.PickupReach"), TEXT("拾取距离"), TEXT("Inventory"), TEXT("cm"), 250, 10, 5000, 1, true, TEXT("下次交互"))
