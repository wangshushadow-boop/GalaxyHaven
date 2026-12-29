#include "UI/Surface/SGHPlanetView.h"
#include "Economy/GHTradePlans.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Journey/GHCampActions.h"
#include "Players/GHInventoryReservations.h"
#include "Production/GHProductionPlans.h"
#include "Abilities/GHSkillCatalog.h"
#include "Combat/GHTrainingBeast.h"
#include "Debug/GHDebug.h"
#include "Engine/World.h"
#include "UI/GHUIStyle.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "UI/Inventory/GHFieldPack.h"
#include "Inventory/GHInventoryComponent.h"
#include "Inventory/GHItemCatalog.h"
#include "Inventory/GHStock.h"
#include "Building/GHPartShape.h"
#include "Journey/GHJourney.h"
#include "Data/GHOfferCatalog.h"
#include "Quest/GHQuestCatalog.h"
#include "Planet/GHPlanetCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/GHCampTest.h"
#endif

namespace GH::Camp
{
    using namespace UIStyle;
    using A = EGHAction;

    static const TCHAR* ResultName(EGHResult Result, A Command)
    {
        switch (Result)
        {
        case EGHResult::Success: return TEXT("已完成");
        case EGHResult::Invalid:
            if (Command == A::Wear || Command == A::Remove) return TEXT("装备位置无效，请重新选择");
            return TEXT("操作无效");
        case EGHResult::Stale: return TEXT("状态已更新，请重新确认");
        case EGHResult::TooFar: return TEXT("请靠近对应站点并避开遮挡");
        case EGHResult::JournalLimit: return TEXT("本局日志剩余次数不足，无法保证委托结算");
        case EGHResult::InventoryLimit:
            if (Command == A::Accept) return TEXT("本局剩余库存操作次数不足，无法完成这份委托");
            return TEXT("本局可用库存操作次数不足");
        case EGHResult::DeliveryBlocked: return TEXT("请先移出材料，为工单成品或退料留出空间");
        case EGHResult::NoRoom:
            if (Command == A::StockCraft) return TEXT("随身建材仓已满");
            if (Command == A::Wear) return TEXT("换装后格位不足，请先整理背包");
            if (Command == A::Remove) return TEXT("卸下后格位不足，请先整理背包");
            if (Command == A::CraftRecipe) return TEXT("无法放入成品，请先腾出背包格位");
            return TEXT("请先整理背包或腾出空间");
        case EGHResult::Missing:
            if (Command == A::CraftRecipe || Command == A::StockCraft) return TEXT("制作材料不足");
            return Command == A::Hunt ? TEXT("当前训练兽配置不可用") : TEXT("缺少所需物品或技能");
        case EGHResult::Busy:
            if (Command == A::Accept) return TEXT("请先完成当前委托");
            if (Command == A::Hunt) return TEXT("当前目标仍在战斗，稍后再召唤");
            return TEXT("请先完成并领取现有工单");
        case EGHResult::NotReady:
            if (Command == A::Hunt) return TEXT("营地暂时无法召唤训练兽，请稍后再试");
            if (Command == A::Dash) return TEXT("请先在营地学习此技能");
            if (Command == A::Loot) return TEXT("暂无可领取的战利品");
            return TEXT("尚未满足条件");
        case EGHResult::Depleted: return TEXT("资源已采完，等待刷新");
        case EGHResult::Funds: return TEXT("星币不足");
        case EGHResult::WalletLimit: return TEXT("本次入账会超出星币上限");
        case EGHResult::Already:
            if (Command == A::Learn) return TEXT("已学会此技能");
            if (Command == A::Hunt) return TEXT("目标已在场");
            if (Command == A::Accept) return TEXT("此委托已接取或已领赏");
            if (Command == A::CraftRecipe) return TEXT("已拥有这件装备");
            if (Command == A::Wear) return TEXT("已穿戴这件装备");
            if (Command == A::Remove) return TEXT("尚未穿戴这件装备");
            return TEXT("已拥有或已领取");
        case EGHResult::Cooldown: return TEXT("请等待冷却或当前动作结束");
        case EGHResult::Exhausted: return TEXT("体力不足");
        case EGHResult::NoTarget: return Command == A::Hunt ? TEXT("附近没有合适的空地") : TEXT("没有可攻击的目标");
        case EGHResult::NoFloor: return Command == A::Open ? TEXT("请移至平坦空地重新连接") : TEXT("请靠近有连续水平支撑面的平台，并确保能看到台面");
        case EGHResult::Blocked:
            if (Command == A::Wear || Command == A::Remove) return TEXT("当前无法换装，请先收弓、下车或结束动作");
            if (Command == A::Mount) return TEXT("收起工具和绞盘，站在平地上再试");
            if (Command == A::Dismount) return TEXT("请在平地上下车");
            if (Command == A::Guard || Command == A::MultiHit)
                return TEXT("请空手靠近训练兽，结束当前动作并避开遮挡");
            if (Command == A::Charge || Command == A::ReleaseCharge)
                return TEXT("请检查动作、距离和遮挡");
            return TEXT("当前无法执行该操作");
        default: return TEXT("操作无效");
        }
    }

    static FString MonsterName(const UWorld* World, int32 Id)
    {
        const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
        const auto* Monster = Game ? Game->Catalogs().Monsters().Find(Id) : nullptr;
        return Monster ? Monster->Label : TEXT("目标");
    }

    static FString QuestTarget(const UWorld* World, const auto& Quest)
    {
        if (Quest.Kind == EGHQuestKind::Gather)
            return FString(TEXT("采集")) + Inventory::MaterialName(Quest.Material);
        const auto Name = MonsterName(World, Quest.MonsterId);
        return Quest.Kind == EGHQuestKind::FieldHunt ? TEXT("野外 · ") + Name : Name;
    }

    static FText Label(A Command, const UGHJourney& Journal, int32 Id = 0)
    {
        const auto* World = Journal.GetWorld();
        const auto V = [World](EGHParam Id){ return int32(Debug::Read(World,Id)); };
        if (Command == A::Learn || Command == A::Dash)
        {
            const auto* Skill = Skills::Resolve(World, Id);
            if (!Skill) return INVTEXT("技能目录已更新");
            return FText::FromString((Command == A::Learn ? TEXT("学习") : TEXT("施放")) + Skill->Label);
        }
        if (Command == A::Accept)
        {
            const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            const auto* Quest = Game ? Game->Catalogs().Quests().Find(Id) : nullptr;
            return Quest ? FText::FromString(TEXT("接取") + Quest->Label) : INVTEXT("委托目录已更新");
        }
        if (Id)
        {
            const auto* Entry = Offers::ResolveDefinition(Command, Id, World);
            if (!Entry) return INVTEXT("目录已更新");
            if (Command == A::CraftRecipe)
            {
                const auto* Product = Entry->EquipmentProduct();
                return Product ? FText::FromString(TEXT("制作") + Product->Label) : INVTEXT("装备目录已更新");
            }
            return FText::FromString(Command == A::BuildMill ? TEXT("建造") + Entry->Label : Entry->Label);
        }
        const auto& Quest = Journal.State().Quest;
        switch (Command)
        {
        case A::Open: return INVTEXT("连接营地");
        case A::StockCraft: return INVTEXT("加工方材");
        case A::Harvest: return FText::Format(INVTEXT("采{0} ×{1}"),Pack::Label(Pack::EEntry::Wood),V(EGHParam::WoodYield));
        case A::Mine: return FText::Format(INVTEXT("采{0} ×{1}"),Pack::Label(Pack::EEntry::Metal),V(EGHParam::MetalYield));
        case A::Collect: return INVTEXT("领取工单");
        case A::Wear: return INVTEXT("穿戴");
        case A::Remove: return INVTEXT("卸下");
        case A::Hunt:
            if (!Quest.CanSummon()) return INVTEXT("前往野外");
            return FText::FromString(TEXT("召唤") + MonsterName(World,
                Quest.CampHunt() ? Quest.MonsterId : Monsters::DefaultMonster));
        case A::Guard: return INVTEXT("举盾");
        case A::MultiHit: return INVTEXT("双段攻击");
        case A::TurnIn:
            return Quest.Stage == EGHQuest::Active || Quest.Stage == EGHQuest::Ready ?
                FText::Format(INVTEXT("交单  +{0} 星币"), Quest.Reward) : INVTEXT("交单");
        case A::Loot: return INVTEXT("领取战利品");
        case A::Charge: return INVTEXT("蓄力");
        case A::ReleaseCharge: return INVTEXT("近战出手");
        case A::CancelCharge: return INVTEXT("取消蓄力");
        case A::Mount: return INVTEXT("骑乘");
        case A::Dismount: return INVTEXT("下车");
        default: return FText::GetEmpty();
        }
    }

    static FText ReplyText(const UGHJourney& Journal)
    {
        const auto& Reply = Journal.Last();
        const auto& Request = Journal.LastRequest();
        if (Request.Id > Reply.Id) return FText::Format(INVTEXT("{0}    ·    等待确认"),Label(Request.Action,Journal,Request.DefinitionId));
        if (!Reply.Id) return INVTEXT("靠近公共营地进行采集、交易和交单");
        const bool bWork = Reply.Action == A::StartRecipe || Reply.Action == A::Collect;
        const auto Message = bWork && Reply.Result != EGHResult::Success ?
            Interaction::Failure(Production::WorkVerb(Reply.Action), Reply.Result) :
            FText::FromString(ResultName(Reply.Result, Reply.Action));
        return FText::Format(INVTEXT("{0}    ·    {1}"), Label(Reply.Action, Journal, Reply.DefinitionId), Message);
    }

    static bool ShowActionFailure(A Command)
    {
        switch (Command)
        {
        case A::Dash: case A::Charge: case A::ReleaseCharge: case A::CancelCharge:
        case A::Mount: case A::Dismount: case A::Guard: case A::MultiHit: return true;
        default: return false;
        }
    }

    static FString SkillStatus(const AGHPlanetCharacter& Character, const FGHJournal& Journal, const FGHSkillDefinition& Skill)
    {
        if (!Journal.Skills.Knows(Skill.Id)) return TEXT("未学");
        const auto Ms = Character.DashCooldownMs(Skill.Id);
        if (Ms > 0) return FString::Printf(TEXT("%.1f 秒"), Ms / 1000.);
        return Character.Stamina() < Skill.Cost ? TEXT("体力不足") : TEXT("就绪");
    }

    static FText Vitals(const AGHPlanetCharacter& Character, const FGHJournal& Journal, bool bCompact = false)
    {
        FString Dash;
        if (const auto* Skill = Skills::Resolve(Character.GetWorld(), Skills::DefaultDash))
            if (!bCompact || Journal.Skills.Knows(Skill->Id))
                Dash = Skill->Label + TEXT(" ") + SkillStatus(Character, Journal, *Skill);
        if (bCompact) return FText::FromString(Dash);
        return FText::FromString(FString::Printf(TEXT("生命 %d/%d    体力 %d/%d    %s"),
            Character.Health(),int32(Debug::Read(Character.GetWorld(),EGHParam::HealthLimit)),
            Character.Stamina(),int32(Debug::Read(Character.GetWorld(),EGHParam::StaminaLimit)),*Dash));
    }

    static FString Distance(const AGHPlanetCharacter& Character, const AGHFieldStation& Station)
    {
        return FString::Printf(TEXT("%.1f m"),FVector::Dist(Character.GetActorLocation(),Station.GetActorLocation()) / 100.);
    }

    static FString MaterialSummary(TConstArrayView<int32> Amounts)
    {
        FString Items;
        for (int32 Item = 0; Item < Amounts.Num(); ++Item)
        {
            if (!Amounts[Item]) continue;
            if (!Items.IsEmpty()) Items += TEXT(" + ");
            Items += FString::Printf(TEXT("%s ×%d"), Inventory::MaterialName(Item), Amounts[Item]);
        }
        return Items;
    }

    static FString OrderText(const UGHJourney& Journal)
    {
        const auto& Order = Journal.State().Order;
        switch (Order.Stage)
        {
        case EGHOrder::Running:
        {
            const auto* Game = Journal.GetWorld()->GetGameState();
            const double Left = Game ? Order.EndTime - Game->GetServerWorldTimeSeconds() : 0.;
            return FString::Printf(TEXT("%s  加工中  %.1f 秒"), *MaterialSummary(Order.Outputs), FMath::Max(0., Left));
        }
        case EGHOrder::Ready: return MaterialSummary(Order.Outputs) + TEXT(" 待领");
        case EGHOrder::Refund: return TEXT("设施已毁，待退 ") + MaterialSummary(Order.Inputs);
        case EGHOrder::Collected: return TEXT("已领取");
        default: return TEXT("可开工");
        }
    }

    static const TCHAR* QuestText(EGHQuest Stage)
    {
        switch (Stage)
        {
        case EGHQuest::Available: return TEXT("待接单");
        case EGHQuest::Active: return TEXT("进行中");
        case EGHQuest::Ready: return TEXT("回营地交单");
        case EGHQuest::Claimed: return TEXT("已领赏");
        default: return TEXT("");
        }
    }

    static TSharedRef<SWidget> Section(FText Title, TSharedRef<SVerticalBox> Content)
    {
        return SNew(SBorder).BorderImage(Frame()).Padding(14,10)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,4)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",15)).ColorAndOpacity(Cyan).Text(Title)]
            + SVerticalBox::Slot()[Content]
        ];
    }

    static TSharedRef<SWidget> Commands(TWeakObjectPtr<UGHJourney> Journal, std::initializer_list<A> Actions,
        TSharedPtr<FWorkPreview> Work = {})
    {
        auto Row = SNew(SHorizontalBox);
        for (A Command : Actions)
        {
            const auto Tag = Command == A::Open ? FName(TEXT("CampReconnect")) :
                FName(*(TEXT("Camp") + StaticEnum<A>()->GetNameStringByValue(int64(Command))));
            Row->AddSlot().Padding(3,3)
            [
                SNew(SButton).Tag(Tag).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4,7))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light)
                .Text_Lambda([Journal,Command]{return Journal.IsValid() ? Label(Command,*Journal.Get()) : FText::GetEmpty();})
                .IsEnabled_Lambda([Journal,Command,Work]{ return CanCommand(Journal, Command, Work.Get()); })
                .OnClicked_Lambda([Journal,Command]{
                    if (CanCommand(Journal, Command)) Journal->Send(Command);
                    return FReply::Handled();
                })
            ];
        }
        return Row;
    }

    static TSharedRef<SWidget> StockBench(TWeakObjectPtr<UGHJourney> Journal, TWeakObjectPtr<UGHInventoryComponent> Bag)
    {
        struct FInputs
        {
            uint8 Material;
            EGHShape Shape;
            int32 Count, Inventory, Layout, JournalRevision, Catalog;
            TWeakObjectPtr<APawn> Pawn;
            bool operator==(const FInputs&) const = default;
        };
        struct FSelection
        {
            uint8 Material = 1;
            EGHShape Shape = EGHShape::Cube;
            int32 Count = 1;
            FInputs Last{};
            Stock::FCraftQuote Cached;
        };
        const auto Pick = MakeShared<FSelection>();
        // 按钮、费用文本和最大数量共用报价。选择、换角、配方或库存预留改变时立即重算。
        const auto Quote = [Journal,Bag,Pick]{
            if (!Bag.IsValid() || !Journal.IsValid()) return Stock::FCraftQuote{};
            const auto& State = Journal->State();
            const auto& Snapshot = Bag->GetSnapshot();
            const auto* Player = Cast<APlayerController>(Bag->GetOwner());
            const FInputs Inputs{Pick->Material, Pick->Shape, Pick->Count, Snapshot.Revision, Snapshot.Layout.Version,
                State.Revision, Pack::ItemCatalogVersion(), Player ? Player->GetPawn() : nullptr};
            if (Inputs != Pick->Last)
            {
                Pick->Last = Inputs;
                Pick->Cached = Snapshot.QuoteStockCraft(Pick->Material, Pick->Shape, Pick->Count,
                    Players::PendingGrants(State));
            }
            return Pick->Cached;
        };
        const auto CanCraft = [Journal,Bag,Quote]{
            if (!CanCommand(Journal,A::StockCraft) || !Bag.IsValid()) return false;
            const auto& Last = Journal->Last();
            const auto& Snapshot = Bag->GetSnapshot();
            return Last.Inventory <= Snapshot.Revision && Last.Layout <= Snapshot.Layout.Version &&
                Last.Revision <= Journal->State().Revision && Quote().Status == Inventory::EChange::Success;
        };
        const auto Step = [](FName Tag, FText Caption, TFunction<void()> Run){
            return SNew(SButton).Tag(Tag).IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(8,5))
                .Text(Caption).OnClicked_Lambda([Run]{Run(); return FReply::Handled();});
        };
        auto Buttons = SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0,9,0)
            [
                SNew(STextBlock).ColorAndOpacity(Cyan).Text(INVTEXT("方材工作台"))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold",14))
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Tag("StockMaterial").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                    .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(10,5))
                    .ToolTipText(INVTEXT("切换材质"))
                    .Text_Lambda([Pick]{ return FText::Format(INVTEXT("{0}  ›"), Building::Module::MaterialName(Pick->Material)); })
                    .OnClicked_Lambda([Pick]{
                        Pick->Material = Pick->Material % Stock::MaterialCount + 1;
                        return FReply::Handled();
                    })
            ];
        for (const auto& Def : Building::Module::Catalog())
        {
            const auto Shape = Def.Shape;
            Buttons->AddSlot().Padding(2,0)
            [
                SNew(SButton).Tag(FName(*FString::Printf(TEXT("StockLength%d"),Def.Size.Z)))
                    .IsFocusable(false).ButtonStyle(Button()).TextStyle(Action()).HAlign(HAlign_Center)
                    .ButtonColorAndOpacity(Ink).ContentPadding(FMargin(2,5)).Text(Def.Label)
                    .ForegroundColor_Lambda([Pick,Shape]{return FSlateColor(Pick->Shape == Shape ? Gold : Light);})
                    .OnClicked_Lambda([Pick,Shape]{Pick->Shape = Shape; return FReply::Handled();})
            ];
        }
        Buttons->AddSlot().AutoWidth()[Step("StockLess", INVTEXT("−"), [Pick]{Pick->Count = FMath::Max(1,Pick->Count-1);})];
        Buttons->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6,0)
        [
            SNew(STextBlock).ColorAndOpacity(Gold)
            .Text_Lambda([Pick]{return FText::AsNumber(Pick->Count);})
        ];
        Buttons->AddSlot().AutoWidth()[Step("StockMore", INVTEXT("+"), [Pick]{Pick->Count = FMath::Min(Stock::Capacity,Pick->Count+1);})];
        Buttons->AddSlot().AutoWidth()[Step("StockTen", INVTEXT("+10"), [Pick]{Pick->Count = FMath::Min(Stock::Capacity,Pick->Count+10);})];
        Buttons->AddSlot().AutoWidth()[Step("StockMax", INVTEXT("最大"), [Pick,Quote]{Pick->Count = FMath::Max(1,Quote().Maximum);})];
        Buttons->AddSlot().AutoWidth().Padding(6,0,0,0)
        [
            SNew(SButton).Tag("StockCraft").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
            .ButtonColorAndOpacity(Cyan).ForegroundColor(Ink).ContentPadding(FMargin(12,5))
            .Text(INVTEXT("批量加工"))
            .IsEnabled_Lambda(CanCraft)
            .ToolTipText_Lambda([Journal,Quote]{
                const auto Result = Journal.IsValid() && !Journal->State().CanAdvance(A::StockCraft)
                    ? EGHResult::JournalLimit : Inventory::InventoryResult(Quote().Status);
                return Result == EGHResult::Success ? FText::GetEmpty() : FText::FromString(ResultName(Result, A::StockCraft));
            })
            .OnClicked_Lambda([Journal,Pick,CanCraft]{
                if (CanCraft())
                    Journal->SendStockCraft(Pick->Material,Pick->Shape,Pick->Count);
                return FReply::Handled();
            })
        ];
        return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()[Buttons]
            + SVerticalBox::Slot().AutoHeight().Padding(4,3)
            [
                SNew(STextBlock).ColorAndOpacity(Light).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                .Text_Lambda([Bag,Pick,Quote]{
                    if (!Bag.IsValid()) return FText::GetEmpty();
                    const auto Plan = Quote();
                    return FText::Format(INVTEXT("消耗 {0}     ·     最多可做 {1} 根     ·     随身建材仓现有 {2} 根"),
                        FText::FromString(MaterialSummary(MakeArrayView(Plan.Cost.data(),int32(Plan.Cost.size())))),
                        Plan.Maximum,Bag->GetSnapshot().StockCount(Pick->Material,Pick->Shape));
                })
            ];
    }

    static FText DefinitionText(const FGHOffer& Entry, const UWorld* World, const TOptional<Inventory::FAmounts>& Held)
    {
        if (Entry.IsTrade())
        {
            const auto Offer = GH::Economy::Price(&Entry, World);
            if (!Offer) return INVTEXT("商品报价暂不可用");
            // 主行按实际结算材料和方向展示，自定义名称不能代替报价。
            const FString Trade = FString::Printf(TEXT("%s%s"), Offer->Quantity > 0 ? TEXT("买入") : TEXT("出售"),
                GH::Inventory::MaterialName(Offer->Item));
            FString Text = FString::Printf(TEXT("%s ×%d   %s%lld 星币"),
                *Trade, FMath::Abs(Offer->Quantity), Offer->Coins > 0 ? TEXT("+") : TEXT(""), Offer->Coins);
            if (Entry.Label != Trade) Text += TEXT("\n") + Entry.Label;
            return FText::FromString(Text);
        }
        FString Inputs;
        for (const auto& Cost : Entry.Inputs)
        {
            if (!Inputs.IsEmpty()) Inputs += TEXT(" + ");
            const int32 Required = Cost.Quantity.Get(World);
            Inputs += FString::Printf(TEXT("%s ×%d"), Inventory::MaterialName(Cost.Item), Required);
            if (Held && Cost.Item < Inventory::MaterialCount())
            {
                const int32 Have = (*Held)[Cost.Item];
                Inputs += FString::Printf(TEXT("（有%d"), Have);
                if (Have < Required) Inputs += FString::Printf(TEXT("，缺%d"), Required - Have);
                Inputs += TEXT("）");
            }
        }
        if (Entry.Kind == EGHOfferKind::Facility)
            return FText::FromString(TEXT("建造") + Entry.Label + TEXT("   ·   ") + Inputs);
        if (Entry.Kind == EGHOfferKind::Work)
        {
            const auto* Required = Entry.FacilityId ? Offers::ResolveDefinition(A::BuildMill, Entry.FacilityId, World) : nullptr;
            const FString Title = Required ? Entry.Label + TEXT("   ·   需") + Required->Label + TEXT("\n") : Entry.Label + TEXT("   ");
            return FText::FromString(FString::Printf(TEXT("%s%s → %d %s   %g 秒"),
                *Title, *Inputs, Entry.Quantity.Get(World), Inventory::MaterialName(Entry.Material()), Entry.DurationMs.Get(World) / 1000.));
        }
        const auto* Product = Entry.EquipmentProduct();
        if (!Product) return INVTEXT("装备目录已更新");
        FString Title = TEXT("制作") + Product->Label;
        if (Product->ExtraSlots > 0)
            Title += FString::Printf(TEXT("   ·   扩容 +%d 格"), Product->ExtraSlots);
        return FText::FromString(Title + TEXT("\n") + Inputs);
    }

    static FName DefinitionTag(A Command, int32 Id)
    {
        return FName(*FString::Printf(TEXT("CampDefinition_%d_%d"), int32(Command), Id));
    }

    static FName EquipmentTag(int32 Id)
    {
        return FName(*FString::Printf(TEXT("CampEquipment%d"), Id));
    }

    static TSharedRef<SWidget> CraftRow(const FEntryAction& Choice, const FGHOffer& Entry, const FText& Text)
    {
        const auto* Product = Entry.EquipmentProduct();
        if (!Product) return SNew(STextBlock).ColorAndOpacity(Muted).Text(Text);
        const TWeakObjectPtr<UGHInventoryComponent> Bag =
            Choice.Journal->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
        // 配方行不缓存格号。整理、换装或复制更新后始终按该产物定位，优先选中已穿戴的实例。
        const auto Source = [Bag, Item = Product->Entry]
        {
            return Bag.IsValid() ? Bag->GetSnapshot().Layout.EquipmentSource(Item) : INDEX_NONE;
        };
        const auto Ready = [Choice, Bag]
        {
            if (!Bag.IsValid() || !Choice.Enabled()) return false;
            const auto& Snapshot = Bag->GetSnapshot();
            const auto& Last = Choice.Journal->Last();
            return Snapshot.Revision > 0 && Snapshot.Layout.Version > 0 &&
                Snapshot.Layout.Version >= Last.Layout && Snapshot.Revision >= Last.Inventory;
        };
        const auto CanMake = [Ready, Source]{ return Ready() && Source() == INDEX_NONE; };
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot()
            [
                SNew(SButton).Tag(DefinitionTag(Choice.Command, Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonStyle(Button()).ContentPadding(FMargin(4, 4)).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                .ToolTipText(Text).IsEnabled_Lambda(CanMake)
                .OnClicked_Lambda([CanMake, Choice]
                {
                    if (CanMake()) Choice.Submit();
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock).TextStyle(Action()).Text(Text).Justification(ETextJustify::Center).WrapTextAt(248.f)
                ]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
            [
                SNew(SButton).Tag(EquipmentTag(Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .ButtonStyle(Button()).TextStyle(Action()).ContentPadding(FMargin(10, 4))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light)
                .Text_Lambda([Source]{ return Pack::IsWearSlot(Source()) ? INVTEXT("卸下") : INVTEXT("穿戴"); })
                .IsEnabled_Lambda([Ready, Source]{ return Ready() && Source() != INDEX_NONE; })
                .OnClicked_Lambda([Ready, Source, Journal = Choice.Journal]
                {
                    const int32 From = Source();
                    if (From != INDEX_NONE && Ready()) Journal->SendEquipment(From);
                    return FReply::Handled();
                })
            ];
    }

    static FName SkillTag(A Command, int32 Id)
    {
        const TCHAR* Prefix = Command == A::Learn ? TEXT("CampLearn") : TEXT("CampDash");
        return Id == Skills::DefaultDash ? FName(Prefix) : FName(*FString::Printf(TEXT("%s%d"), Prefix, Id));
    }

    static FReply ClickEntry(FEntryAction Entry)
    {
        Entry.Submit();
        return FReply::Handled();
    }

    static TSharedRef<SWidget> SkillRow(TWeakObjectPtr<UGHJourney> Owner, const FGHSkillDefinition& Skill, int32 Version)
    {
        auto Row = SNew(SHorizontalBox);
        for (A Op : {A::Learn, A::Dash})
        {
            if (!Skill.Supports(Op)) continue;
            const FEntryAction Entry{Owner, Op, Skill.Id, Version};
            Row->AddSlot().Padding(3, 2)
            [
                SNew(SButton).Tag(SkillTag(Op, Skill.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 3))
                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).IsEnabled_Lambda([Entry]{ return Entry.Enabled(); })
                .Text_Lambda([Owner, Op, Skill]
                {
                    if (!Owner.IsValid()) return FText::GetEmpty();
                    if (Op == A::Learn)
                        return FText::FromString(FString::Printf(TEXT("%s%s\n%d 星币"),
                            Owner->State().Skills.Knows(Skill.Id) ? TEXT("已学") : TEXT("学习"), *Skill.Label, Skill.LearnPrice));
                    const auto* PC = Cast<APlayerController>(Owner->GetOwner());
                    const auto* Pawn = PC ? PC->GetPawn<AGHPlanetCharacter>() : nullptr;
                    const FString Status = Pawn ? SkillStatus(*Pawn, Owner->State(), Skill) : FString();
                    return FText::FromString(FString::Printf(TEXT("%s施放  %s\n%d 体力  冷却 %g 秒"),
                        Skill.Id == Skills::DefaultDash ? TEXT("L  ") : TEXT(""), *Status, Skill.Cost, Skill.CooldownMs / 1000.));
                })
                .OnClicked_Static(&ClickEntry, Entry)
            ];
        }
        return Row;
    }

    static FName QuestTag(int32 Id)
    {
        return Id == Quests::DefaultQuest ? FName(TEXT("CampAccept")) : FName(*FString::Printf(TEXT("CampAccept%d"), Id));
    }

    static TSharedRef<SWidget> QuestRow(TWeakObjectPtr<UGHJourney> Owner, const FGHQuestDefinition& Quest, int32 Version)
    {
        const FEntryAction Entry{Owner, A::Accept, Quest.Id, Version};
        const FText Offer = FText::FromString(FString::Printf(TEXT("接取%s   ·   %s ×%d   +%d 星币"),
            *Quest.Label, *QuestTarget(Owner->GetWorld(), Quest), Quest.Target, Quest.Reward));
        const auto Caption = [Owner, Id = Quest.Id, Label = Quest.Label, Offer]
        {
            if (!Owner.IsValid()) return FText::GetEmpty();
            const auto& Current = Owner->State().Quest;
            if (Current.Claimed.Contains(Id)) return FText::FromString(Label + TEXT("   ·   已领赏"));
            if (Current.Id == Id) return FText::FromString(FString::Printf(TEXT("%s   ·   %d/%d   +%d 星币"),
                *Current.Label, Current.Progress, Current.Target, Current.Reward));
            return Offer;
        };
        return SNew(SButton).Tag(QuestTag(Quest.Id)).IsFocusable(false).HAlign(HAlign_Center)
            .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 4))
            .ButtonColorAndOpacity(Ink).ForegroundColor(Light).IsEnabled_Lambda([Entry]{ return Entry.Enabled(); })
            .Text_Lambda(Caption).ToolTipText_Lambda([Entry, Caption]
            {
                const auto Result = Entry.CheckAcceptance();
                if (Result == EGHResult::Success || Result == EGHResult::Already) return Caption();
                return FText::Format(INVTEXT("{0}\n{1}"), Caption(), FText::FromString(ResultName(Result, A::Accept)));
            })
            .OnClicked_Static(&ClickEntry, Entry);
    }

    static FName PageTag(A Command, int32 Step)
    {
        return FName(*FString::Printf(TEXT("CampPage_%d_%d"), int32(Command), Step));
    }

    // 只在当前页数据变化时重建。用料页按库存版本刷新，保留玩家的滚动位置。
    class SCampEntries final : public SCompoundWidget
    {
    public:
        SLATE_BEGIN_ARGS(SCampEntries) {}
            SLATE_ARGUMENT(TSharedPtr<FWorkPreview>, WorkPreview)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args, TWeakObjectPtr<UGHJourney> InJournal, A InCommand)
        {
            Journal = InJournal;
            Command = InCommand;
            WorkPreview = Args._WorkPreview;
            if (Journal.IsValid() && (Command == A::CraftRecipe || Command == A::StartRecipe || Command == A::BuildMill))
                Bag = Journal->GetOwner()->FindComponentByClass<UGHInventoryComponent>();
            Refresh();
        }

        virtual void Tick(const FGeometry&, double, float) override { Refresh(); }

    private:
        TWeakObjectPtr<UGHJourney> Journal;
        A Command = A::Trade;
        int32 Version = INDEX_NONE;
        int64 Quote = 0;
        int32 InventoryRevision = 0;
        TWeakObjectPtr<UGHInventoryComponent> Bag;
        TSharedPtr<FWorkPreview> WorkPreview;
        TWeakPtr<SScrollBox> Scroll;
        static constexpr int32 PageSize = 16;
        int32 Page = 0;

        FReply Turn(int32 Step)
        {
            Page += Step;
            Version = INDEX_NONE;
            return FReply::Handled();
        }

        void Display(const TSharedRef<SWidget>& List, int32 Count)
        {
            if (Count <= PageSize)
            {
                ChildSlot[List];
                return;
            }
            const int32 Pages = FMath::DivideAndRoundUp(Count, PageSize);
            ChildSlot
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot()[List]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Tag(PageTag(Command,-1)).Text(INVTEXT("上一页")).ButtonStyle(Button())
                        .TextStyle(Action()).IsFocusable(false).IsEnabled(Page > 0).OnClicked(this,&SCampEntries::Turn,-1)
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
                    [
                        SNew(STextBlock).TextStyle(Action()).ColorAndOpacity(Light)
                        .Text(FText::Format(INVTEXT("{0} / {1}"),Page+1,Pages))
                    ]
                    + SHorizontalBox::Slot().AutoWidth()
                    [
                        SNew(SButton).Tag(PageTag(Command,1)).Text(INVTEXT("下一页")).ButtonStyle(Button())
                        .TextStyle(Action()).IsFocusable(false).IsEnabled(Page+1 < Pages).OnClicked(this,&SCampEntries::Turn,1)
                    ]
                ]
            ];
        }

        TSharedRef<SWidget> DefinitionButton(const FGHOffer& Entry, const UWorld* World,
            const TOptional<Inventory::FAmounts>& Held) const
        {
            const FEntryAction Choice{Journal, Command, Entry.Id, Version, Quote};
            const auto Text = DefinitionText(Entry, World, Held);
            if (Command == A::CraftRecipe) return CraftRow(Choice, Entry, Text);
            const bool Trade = Command == A::Trade;
            return SNew(SButton).Tag(DefinitionTag(Choice.Command, Entry.Id)).IsFocusable(false).HAlign(HAlign_Center)
                .TextStyle(Action()).ButtonStyle(Button()).ContentPadding(FMargin(4, 5))
                .ButtonColorAndOpacity(Trade ? Ink : Cyan).ForegroundColor(Trade ? Light : Ink)
                .ToolTipText_Lambda([Choice, Preview = WorkPreview, Text]
                {
                    if (!Preview || !Choice.Journal.IsValid()) return Text;
                    const auto Status = Preview->Check(*Choice.Journal.Get(), Choice.Command, Choice.Id);
                    if (Status == EGHResult::Success || Status == EGHResult::Invalid) return Text;
                    return FText::Format(INVTEXT("{0}\n{1}"), Text, Interaction::Failure(Interaction::EVerb::StartWork, Status));
                })
                .IsEnabled_Lambda([Choice, Preview = WorkPreview]{ return Choice.Enabled(Preview.Get()); })
                .OnClicked_Static(&ClickEntry, Choice)
                [
                    SNew(STextBlock).TextStyle(Action()).Text(Text).Justification(ETextJustify::Center)
                    .WrapTextAt(Trade ? 152.f : 326.f)
                ];
        }

        void Refresh()
        {
            const auto* World = Journal.IsValid() ? Journal->GetWorld() : nullptr;
            const auto* Game = World ? World->GetGameState<AGHGalaxyGameState>() : nullptr;
            const bool bSkills = Command == A::Learn;
            const bool bQuests = Command == A::Accept;
            const int32 Current = CatalogVersion(Command, Game);
            const int64 CurrentQuote = bSkills || bQuests ? 0 : Offers::QuoteVersion(Command, World);
            const auto* Stock = Bag.IsValid() ? &Bag->GetSnapshot() : nullptr;
            const int32 Revision = Stock ? Stock->Revision : 0;
            if (Current == Version && CurrentQuote == Quote && InventoryRevision == Revision) return;
            const auto Previous = Scroll.Pin();
            const float Offset = Previous && Current == Version ? Previous->GetScrollOffset() : 0.f;
            InventoryRevision = Revision;
            TRACE_CPUPROFILER_EVENT_SCOPE(GHUI_CampList);
            Version = Current;
            Quote = CurrentQuote;
            if (!Version)
            {
                ChildSlot[SNew(STextBlock).ColorAndOpacity(Muted).Text(INVTEXT("等待营地目录"))];
                return;
            }
            auto List = SNew(SScrollBox);
            Scroll = List;
            if (Offset > 0.f) List->SetScrollOffset(Offset);
            const auto First = [this](int32 Count)
            {
                Page = FMath::Clamp(Page, 0, FMath::Max(0, Count - 1) / PageSize);
                return Page * PageSize;
            };
            const auto SingleColumn = [&](const auto& Entries, auto BuildRow, FMargin Padding, FText Empty)
            {
                const int32 Begin = First(Entries.Num());
                for (int32 I = Begin; I < FMath::Min(Begin + PageSize, Entries.Num()); ++I)
                    List->AddSlot().Padding(Padding)[BuildRow(Journal, Entries[I], Version)];
                if (Entries.IsEmpty())
                    List->AddSlot()[SNew(STextBlock).ColorAndOpacity(Muted).Text(Empty)];
                Display(List, Entries.Num());
            };
            if (bQuests)
                return SingleColumn(Game->Catalogs().Quests().Entries, QuestRow, FMargin(3, 1), INVTEXT("暂无可接委托"));
            if (bSkills)
                return SingleColumn(Game->Catalogs().Skills().Entries, SkillRow, FMargin(0), INVTEXT("暂无可用技能"));
            TArray<const FGHOffer*> Entries;
            for (const auto& Entry : Game->Catalogs().Offers().For(Command).Entries)
                if (Offers::MatchesAction(Command, Entry)) Entries.Add(&Entry);
            const auto Held = Stock ? Stock->Layout.Materials() : TOptional<Inventory::FAmounts>{};
            const int32 Begin = First(Entries.Num());
            TSharedPtr<SHorizontalBox> Row;
            const bool Trade = Command == A::Trade;
            for (int32 I = Begin; I < FMath::Min(Begin + PageSize, Entries.Num()); ++I)
            {
                const auto& Entry = *Entries[I];
                if (!Trade || I % 2 == 0)
                {
                    Row = SNew(SHorizontalBox);
                    List->AddSlot()[Row.ToSharedRef()];
                }
                Row->AddSlot().Padding(3, 2)[DefinitionButton(Entry, World, Held)];
            }
            if (Entries.IsEmpty())
            {
                ChildSlot[SNew(STextBlock).ColorAndOpacity(Muted).Text(INVTEXT("暂无可用条目"))];
                return;
            }
            Display(SNew(SBox).MaxDesiredHeight(Trade ? 106.f : 78.f)[List], Entries.Num());
        }
    };

#if WITH_DEV_AUTOMATION_TESTS
    static TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        if (Root->GetTag() == Tag && Root->GetType() == TEXT("SButton"))
            return StaticCastSharedRef<SButton>(Root);
        auto* Children = Root->GetChildren();
        for (int32 I = 0; I < Children->Num(); ++I)
            if (auto Button = FindButton(Children->GetChildAt(I), Tag)) return Button;
        return nullptr;
    }

    static bool ClickButton(const TSharedRef<SWidget>& Root, FName Tag)
    {
        auto Button = FindButton(Root, Tag);
        if (!Button) return false;
        // 自动化可以在同帧打开面板并点击，先求值绑定的可用状态。
        Button->UpdateAllAttributes();
        if (!Button->IsEnabled()) return false;
        Button->SimulateClick();
        return true;
    }

    bool ClickDefinition(const TSharedRef<SWidget>& Root, A Command, int32 Id)
    {
        return ClickButton(Root, DefinitionTag(Command, Id));
    }

    bool ClickEquipment(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, EquipmentTag(Id));
    }

    bool NextTradePage(const TSharedRef<SWidget>& Root)
    {
        return ClickButton(Root, PageTag(A::Trade,1));
    }

    bool ClickSkill(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return ClickButton(Root, SkillTag(Op, Id));
    }

    bool HasSkillButton(const TSharedRef<SWidget>& Root, A Op, int32 Id)
    {
        return FindButton(Root, SkillTag(Op, Id)).IsValid();
    }

    bool ClickQuest(const TSharedRef<SWidget>& Root, int32 Id)
    {
        return ClickButton(Root, QuestTag(Id));
    }
#endif
}

TSharedRef<SWidget> SGHPlanetView::BuildCampShortcut()
{
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Player->FindComponentByClass<UGHJourney>();
    return SNew(SVerticalBox)
        .Visibility_Lambda([this,Journal]{
            return bNetworkPlayer && Camera.OnSurface() && !Modes.UsingTool() && Journal.IsValid() ?
                EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
        })
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [
                SAssignNew(CampButton,SButton).Tag("CampOpen").ButtonStyle(Button()).TextStyle(Action()).IsFocusable(false)
                .Cursor(EMouseCursor::Hand)
                .Text_Lambda([this]{return Preferences->Hint(INVTEXT("J   营地"),true);}).ButtonColorAndOpacity(Cyan).ForegroundColor(Ink)
                .ContentPadding(FMargin(12,6)).OnClicked(this,&SGHPlanetView::ToggleCamp)
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(9,0).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Light)
                .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                .Text_Lambda([this,Journal]{
                    return Walker.IsValid() && Journal.IsValid() ?
                        GH::Camp::Vitals(*Walker.Get(),Journal->State(),true) : FText::GetEmpty();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(0,5)
        [
            SNew(STextBlock).Visibility(EVisibility::HitTestInvisible).ColorAndOpacity(Gold)
            .ShadowColorAndOpacity(Ink).ShadowOffset(FVector2D(1,1)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
            .Text_Lambda([this,Journal]{
                if (!Journal.IsValid() || !Walker.IsValid() || !Preferences->On(GH::Options::EId::Quest)) return FText::GetEmpty();
                const auto& State = Journal->State();
                const auto& Reply = Journal->Last();
                const auto* Beast = IsValid(State.Camp) ? State.Camp->Beast.Get() : nullptr;
                const bool Riding = Walker->Mount().IsMounted();
                const bool Bow = Walker->HeldItem() == EGHHeldItem::Bow;
                if (Riding && !Bow) return Preferences->Hint(INVTEXT("独轮车    H  下车"));
                const auto View = Walker->Actions().View();
                FString Hint = Riding ? TEXT("独轮车    H  下车") :
                    IsValid(State.Camp) ? TEXT("H  骑乘") : TEXT("连接营地后可召唤独轮车");
                if (IsValid(Beast))
                {
                    if (!Bow)
                    {
                        if (const auto* Skill = GH::Skills::Resolve(Walker->GetWorld(), GH::Skills::DefaultDash))
                            Hint += TEXT("    L  ") + Skill->Label;
                    }
                    else if (RangedTarget.Get() == Beast) Hint += TEXT("    已瞄准");
                    const TCHAR* Tell = Beast->Phase() == EGHBeastPhase::Windup ?
                        (Riding ? TEXT("    即将反击！") : TEXT("    即将反击！按 Ctrl 翻滚")) :
                        Beast->Phase() == EGHBeastPhase::Down ? TEXT("    已倒地") : TEXT("");
                    Hint += FString::Printf(TEXT("\n%s  %d / %d%s"),*GH::Camp::MonsterName(Beast->GetWorld(),
                        Beast->MonsterId()), Beast->Health(), Beast->HealthLimit(), Tell);
                }
                if (const uint8 Combo = View.ActiveCombo())
                    Hint += FString::Printf(TEXT("    连击 %d / %d"), Combo, GH::Melee::LightSteps(View.Frame.bSword));
                if (View.bHasBuffer) Hint += TEXT("    已预输入");
                if (Reply.Id && Reply.Id == Journal->LastRequest().Id && Reply.Result != EGHResult::Success &&
                    GH::Camp::ShowActionFailure(Reply.Action))
                    Hint += TEXT("\n") + GH::Camp::ReplyText(*Journal.Get()).ToString();
                return Preferences->Hint(FText::FromString(Hint));
            })
        ];
}

TSharedRef<SWidget> SGHPlanetView::BuildCampPanel()
{
    using namespace GH::Camp;
    using namespace GH::UIStyle;
    const TWeakObjectPtr<UGHJourney> Journal = Player->FindComponentByClass<UGHJourney>();
    const TWeakObjectPtr<UGHInventoryComponent> Bag = Player->FindComponentByClass<UGHInventoryComponent>();

    const auto Line = [](auto Text, FLinearColor Color = GH::UIStyle::Light)
    {
        return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).ColorAndOpacity(Color)
            .Text_Lambda(Text);
    };
    const auto Work = MakeShared<FWorkPreview>();
    const auto StationText = [this,Journal,Work]
    {
        if (!Journal.IsValid() || !Walker.IsValid()) return FText::GetEmpty();
        const auto& State = Journal->State();
        const auto Command = GH::Production::CanStartOrder(State.Order.Stage) ? A::StartRecipe : A::Collect;
        const auto* Target = GH::Production::OrderStation(State, Command);
        const auto* Entry = IsValid(Target) && Target->FacilityId ?
            GH::Offers::ResolveDefinition(A::BuildMill, Target->FacilityId, Journal->GetWorld()) : nullptr;
        FString Text = Entry ? Entry->Label : FString(TEXT("公共营地"));
        if (IsValid(Target)) Text += TEXT("  ") + Distance(*Walker.Get(), *Target);
        Text += TEXT("    ·    ") + OrderText(*Journal.Get());
        if (State.Order.Stage != EGHOrder::Running)
        {
            const auto Status = Work->Check(*Journal.Get(), Command);
            if (Status != EGHResult::Success)
                Text += TEXT("    ·    ") + GH::Interaction::Failure(GH::Production::WorkVerb(Command), Status).ToString();
        }
        return FText::FromString(Text);
    };
    auto Resources = SNew(SVerticalBox)
        + SVerticalBox::Slot().VAlign(VAlign_Center)
        [
            Line([Journal]{
                const auto* Camp = Journal.IsValid() ? Journal->State().Camp.Get() : nullptr;
                if (!IsValid(Camp)) return INVTEXT("请连接公共营地");
                return FText::Format(INVTEXT("{0}  {1}     {2}  {3}     下次耗尽 {4} 秒后刷新"),
                    GH::Pack::Label(GH::Pack::EEntry::Wood),Camp->Wood,
                    GH::Pack::Label(GH::Pack::EEntry::Metal),Camp->Metal,
                    GH::Debug::Read(Camp->GetWorld(),EGHParam::ResourceCooldownMs)/1000.);
            })
        ]
        + SVerticalBox::Slot().AutoHeight()[Commands(Journal,{A::Harvest,A::Mine,A::Open})]
        + SVerticalBox::Slot().VAlign(VAlign_Center)
        [
            SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12)).ColorAndOpacity(Gold)
            .Text_Lambda(StationText).ToolTipText_Lambda(StationText).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
        ]
        + SVerticalBox::Slot().AutoHeight()[SNew(SCampEntries, Journal, A::StartRecipe).WorkPreview(Work)]
        + SVerticalBox::Slot().AutoHeight()[Commands(Journal,{A::Collect},Work)];

    auto Encounter = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Quest = Journal->State().Quest;
                if (Quest.Stage == EGHQuest::Available) return INVTEXT("选择一份委托，完成目标后回营地交单");
                return FText::FromString(FString::Printf(TEXT("%s   ·   %s   %s %d/%d"),
                    *Quest.Label, QuestText(Quest.Stage), *QuestTarget(Journal->GetWorld(), Quest),
                    Quest.Progress, Quest.Target));
            },Gold)
        ]
        + SVerticalBox::Slot()[SNew(SCampEntries, Journal, A::Accept)]
        + SVerticalBox::Slot().AutoHeight()
        [
            GH::Debug::Enabled() ? Commands(Journal,{A::Hunt,A::Guard,A::MultiHit}) : Commands(Journal,{A::Hunt})
        ]
        + SVerticalBox::Slot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Quest = Journal->State().Quest;
                if (Quest.Kind == EGHQuestKind::Gather && Quest.Stage == EGHQuest::Active)
                    return INVTEXT("只计接单后亲自采集的数量，交单保留材料");
                const auto* Camp = Journal->State().Camp.Get();
                const auto* Beast = IsValid(Camp) ? Camp->Beast.Get() : nullptr;
                if (!IsValid(Beast)) return INVTEXT("同场接单并参战，每人各计一次");
                return FText::Format(INVTEXT("{0}  {1} / {2}    ·    {3} 米内无遮挡可攻击"),
                    FText::FromString(MonsterName(Beast->GetWorld(), Beast->MonsterId())), Beast->Health(),
                    Beast->HealthLimit(), GH::Debug::Read(Beast->GetWorld(), EGHParam::TrainingRangeCm)/100.);
            })
        ]
        + SVerticalBox::Slot().AutoHeight()[Commands(Journal,{A::TurnIn,A::Loot})]
        + SVerticalBox::Slot().AutoHeight()
        [
            Line([Journal]{
                if (!Journal.IsValid()) return FText::GetEmpty();
                const auto& Loot = Journal->State().Loot;
                return Loot.Pending ? FText::Format(INVTEXT("待领 {0} 份    ·    本份{1} ×{2}"),
                    FText::AsNumber(Loot.Pending), FText::FromString(GH::Inventory::MaterialName(Loot.Material)),
                    FText::AsNumber(Loot.Amount)) :
                    INVTEXT("击败后个人领取战利品，交单另领奖励");
            },Muted)
        ];

    auto Workshop = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)
        [
            Line([Bag]{
                if (!Bag.IsValid()) return FText::GetEmpty();
                const auto& Layout = Bag->GetSnapshot().Layout;
                return Layout.BonusSlots() > 0 ?
                    FText::Format(INVTEXT("背包容量 {0} 格    ·    已扩容 {1} 格"), Layout.Capacity(), Layout.BonusSlots()) :
                    FText::Format(INVTEXT("背包容量 {0} 格"), Layout.Capacity());
            })
        ]
        + SVerticalBox::Slot().AutoHeight()[SNew(SCampEntries, Journal, A::CraftRecipe)]
        + SVerticalBox::Slot().AutoHeight()
        [Line([]{return INVTEXT("在已接地的水平平台上建造设施，每人限一座");},Muted)]
        + SVerticalBox::Slot()[SNew(SCampEntries, Journal, A::BuildMill)];

    auto Shop = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()[SNew(SCampEntries, Journal, A::Trade)]
        + SVerticalBox::Slot()[SNew(SCampEntries, Journal, A::Learn)];

    return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(Ink.CopyWithNewOpacity(.52f)).Padding(16).Cursor(EMouseCursor::Default)
        .Visibility_Lambda([this]{return Modes.CampOpen() ? EVisibility::Visible : EVisibility::Collapsed;})
        [
            SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
            [
                SNew(SBox).WidthOverride(850).HeightOverride(650)
                [
                    SNew(SBorder).BorderImage(Frame()).Padding(18,12)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(5,4,5,6)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [SNew(STextBlock).Text(INVTEXT("地表营地")).ColorAndOpacity(Light)
                                .Font(FCoreStyle::GetDefaultFontStyle("Bold",20))]
                            + SHorizontalBox::Slot().VAlign(VAlign_Center).Padding(18,0)
                            [
                                Line([this,Journal]{
                                    const auto* Camp = Journal.IsValid() ? Journal->State().Camp.Get() : nullptr;
                                    if (!IsValid(Camp) || !Walker.IsValid()) return INVTEXT("尚未连接");
                                    return FText::FromString(Distance(*Walker.Get(),*Camp) +
                                        FString::Printf(TEXT("    ·    %g 米内可交互"),GH::Debug::Read(Camp->GetWorld(),EGHParam::CampReach)/100.));
                                },Cyan)
                            ]
                            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0)
                            [
                                SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle("Bold",15))
                                .Text_Lambda([Journal]{
                                    return Journal.IsValid() ? FText::Format(INVTEXT("{0} 星币"),
                                        FText::AsNumber(Journal->State().Wallet.Balance)) : FText::GetEmpty();
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                SNew(SButton).Tag("CampClose").IsFocusable(false).ButtonStyle(Button()).TextStyle(Action())
                                .ButtonColorAndOpacity(Ink).ForegroundColor(Light).ContentPadding(FMargin(12,7))
                                .Text_Lambda([this]{return Preferences->Hint(INVTEXT("J / Esc   关闭"),true);}).OnClicked(this,&SGHPlanetView::ToggleCamp)
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,4,6,9)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot()
                            [
                                SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular",12))
                                .ColorAndOpacity(Light).AutoWrapText(true)
                                .Text_Lambda([Bag]
                                {
                                    if (!Bag.IsValid()) return FText::GetEmpty();
                                    const auto Held = Bag->GetSnapshot().Layout.Materials();
                                    if (!Held) return INVTEXT("正在同步材料");
                                    const auto Items = MaterialSummary(MakeArrayView(Held->data(), GH::Inventory::MaterialCount()));
                                    return Items.IsEmpty() ? INVTEXT("暂无随身材料") : FText::FromString(Items);
                                })
                            ]
                            + SHorizontalBox::Slot().AutoWidth()
                            [
                                Line([this,Journal]{
                                    return Walker.IsValid() && Journal.IsValid() ?
                                        Vitals(*Walker.Get(),Journal->State()) : FText::GetEmpty();
                                })
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,0,6,5)[StockBench(Journal,Bag)]
                        + SVerticalBox::Slot().FillHeight(1.18f)
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("采集与加工"),Resources)]
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("协作委托"),Encounter)]
                        ]
                        + SVerticalBox::Slot()
                        [
                            SNew(SHorizontalBox)
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("装备与建造"),Workshop)]
                            + SHorizontalBox::Slot().Padding(4)[Section(INVTEXT("商店与技能"),Shop)]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(6,8,6,4)
                        [
                            Line([Journal]{
                                return Journal.IsValid() ? ReplyText(*Journal.Get()) : INVTEXT("正在同步营地信息");
                            },Gold)
                        ]
                    ]
                ]
            ]
        ];
}
