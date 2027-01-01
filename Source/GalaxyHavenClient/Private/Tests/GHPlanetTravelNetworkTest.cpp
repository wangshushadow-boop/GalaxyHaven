#include "Galaxy/GHPlanetTravel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Abilities/GHSkillCatalog.h"
#include "Components/BoxComponent.h"
#include "Data/GHOfferCatalog.h"
#include "EngineUtils.h"
#include "Facility/GHFieldStation.h"
#include "Galaxy/GHGalaxyGameState.h"
#include "GHJourneyTest.h"
#include "Journey/GHCampView.h"
#include "Quest/GHQuestCatalog.h"
#include "Settings/GHPlayerSettings.h"
#include "Tests/GHCampTest.h"
#include "Tests/GHMeleeApproach.h"
#include "Tests/GHSlateTest.h"
#include "UI/Journey/GHCampWidgets.h"
#include "Tests/AutomationCommon.h"

namespace GH::JourneyTests
{
    // 甲去初林，乙留守交易。交换角色后乙去苔谷出售石材并讨伐，最后两人从铜丘一起返港。
    struct FFirstFlight final : FJourneyTest
    {
        explicit FFirstFlight(FAutomationTestBase& InTest) : FJourneyTest(InTest, TEXT("PlanetTravel"), 420.)
        {
            bFirst = !FParse::Param(FCommandLine::Get(), TEXT("GHSecondPlayer"));
        }

        TWeakObjectPtr<AGHPlanetCharacter> Resident;
        MeleeTests::FApproach Melee;
        bool bAtGuide = false;
        double ReturnAt = 0.;
        TArray<FGHBagSlot> Slots;
        int32 Copper = 0;
        int32 DepartJournal = 0, DepartStock = 0;

        bool Advance(AGHPlanetCharacter* Pawn, UGHJourney* Journey, UGHInventoryComponent* PackComponent, double Now) override
        {
            auto* World = Pawn->GetWorld();
            auto* Game = World->GetGameState<AGHGalaxyGameState>();
            auto* Travel = Pawn->GetController()->FindComponentByClass<UGHPlanetTravel>();
            if (!Game || !Travel || !Game->Planet().Terrain() || !Game->Catalogs().Quests().Version ||
                !Game->Catalogs().Offers().Shops.Version) return false;
            const auto& Chart = Game->GetChart();
            const auto& Id = Chart.Generation.PlanetId;
            const auto& Stock = PackComponent->GetSnapshot();
            const auto& Log = Journey->State();
            // 新世界的角色、日志与背包可能分帧到达，先等到出发时的账户版本。
            if (Log.Revision < DepartJournal || Stock.Revision < DepartStock) return false;
            const auto& Task = Log.Quest.Get(Quests::FirstVoyage);
            const int32 Wood = Stock.Quantity(Inventory::Wood);
            const auto& Hunt = Log.Quest.Get(Quests::DefaultQuest);
            const int32 Stone = Stock.Quantity(Inventory::Stone);
            AGHPlanetCharacter* Peer = nullptr;
            for (TActorIterator<AGHPlanetCharacter> It(World); It; ++It)
                if (*It != Pawn && It->GetPlayerState()) Peer = *It;
            if (Now < Resume || !AGHFieldStation::Ready(*World)) return false;
            const auto Equip = [&](Pack::EEntry Tool)
            {
                if (Pawn->Hands().HeldEntry() == uint8(Tool)) return true;
                Pawn->Hands().EquipEntry(Tool);
                return false;
            };
            const Camp::FVisit Visit{Journey, FGHActorIntent(*Pawn)};
            const auto& Sites = Game->Planet().Terrain()->Landmarks();
            const auto* Plaza = AGHFieldStation::StationAt(*World, EGHStationSite::Service);
            const auto* Port = AGHFieldStation::StationAt(*World, EGHStationSite::Port);
            if (Id != TEXT("C"))
            {
                if (!UGHHubStaff::At(*Plaza).IsEmpty() || !UGHHubStaff::At(*Port).IsEmpty() || UGHHubStaff::TalkTarget(*Pawn))
                    return Fail(TEXT("主星服务角色跨星泄漏"));
                const auto* Node = Chart.Planets.FindByPredicate([&](const auto& P){ return P.Id == Id; });
                const int32 Yield = Game->Planet().Terrain()->TreeWood();
                if (!Node || Yield != (Id == TEXT("B1") ? 3 : 5) || Node->DiameterM != Chart.Generation.DiameterM ||
                    !Node->Resources.Contains(FString::Printf(TEXT("木材 %d 份/株"), Yield)))
                    return Fail(TEXT("本地地表与星图产量或直径不符"));
            }
            // 只遮挡本端到站点的视线，保持角色位置不变，撤掉后继续走真实输入。
            const auto Occluded = [&](const AGHFieldStation& Station, auto Available)
            {
                auto* Wall = NewObject<UBoxComponent>(Game);
                Wall->SetBoxExtent(FVector(30.));
                Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
                Wall->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
                Wall->SetWorldLocation((Pawn->GetActorLocation() + Pawn->GetActorUpVector() * 50. +
                    Station.GetActorLocation() + Station.GetActorUpVector() * 95.) * .5);
                Wall->RegisterComponent();
                const bool bBlocked = Station.InRange(*Pawn) && !Available();
                Wall->DestroyComponent();
                return bBlocked;
            };
            const auto Depart = [&](const TCHAR* To)
            {
                DepartJournal = Log.Revision;
                DepartStock = Stock.Revision;
                Travel->Visit(To);
                ++Step;
                return false;
            };
            const auto Fly = [&](const TCHAR* To)
            {
                if (!ApproachMarker(*Pawn, Sites.Port, 190.) || !AGHFieldStation::AtPort(*Pawn)) return false;
                return Depart(To);
            };
            const auto Open = [&]
            {
                // 两人分别通过同一个主星接引官进入任务面板，返航后沿用原请求路径。
                if (Id == TEXT("C") && Step == (bFirst ? 0 : 1))
                {
                    const auto* Guide = UGHHubStaff::At(*Plaza).FindByPredicate(
                        [](const auto& Person){ return Person.Service == EGHHubService::Guide; });
                    if (!Guide || UGHHubStaff::At(*Port).IsEmpty()) return Fail(TEXT("主星缺少接引官或星港管理员"));
                    // 分站两侧，两个胶囊都能停在接引官的选择范围内。
                    const auto Goal = Plaza->GetActorTransform().TransformPosition(Guide->At(95.) + FVector(bFirst ? -42. : 42.,-65,0));
                    if (!ApproachMarker(*Pawn, Game->Planet().Frame().ToLocal(Goal), 28.) || !Plaza->InReach(*Pawn))
                        return false;
                    if (UGHHubStaff::TalkTarget(*Pawn) != Guide) return Fail(TEXT("未选中最近的接引官"));
                    const auto View = SlateTests::PlanetView();
                    if (!View) return false;
                    const auto Talk = []
                    {
                        SlateTests::SendWalkKey(EKeys::E, true);
                        SlateTests::SendWalkKey(EKeys::E, false);
                    };
                    const int32 Before = Journey->LastRequest().Id;
                    if (!Occluded(*Plaza, [&]
                    {
                        Talk();
                        return UGHHubStaff::TalkTarget(*Pawn) || Journey->LastRequest().Id != Before ||
                            SlateTests::FindWidget(View.ToSharedRef(), "CampTitle").IsValid();
                    })) return Fail(TEXT("遮挡后仍能选中或打开接引官面板"));
                    Talk();
                    bAtGuide = true;
                    if (Journey->LastRequest().Id > Before)
                        return Wait(*Journey, Journey->LastRequest().Id, Step + 1);
                    if (!IsValid(Log.Camp)) return Fail(TEXT("交谈未连接主星服务站"));
                    ++Step;
                    return false;
                }
                if (!ApproachMarker(*Pawn, Sites.Service, 310.) || !AGHFieldStation::Nearby(*Pawn)) return false;
                return Send(*Journey, Action::Open, Step + 1);
            };
            const auto Order = [&](Action Command, int32 Definition, EExpect Expect = EExpect::Success)
            {
                if (!bAtGuide) return Wait(*Journey, Journey->SendDefinition(Command, Definition), Step + 1, Expect);
                const auto View = SlateTests::PlanetView();
                if (!View) return false;
                const auto Root = View.ToSharedRef();
                const auto Heading = StaticCastSharedPtr<STextBlock>(SlateTests::FindWidget(Root, "CampTitle"));
                if (!Heading) return Fail(TEXT("缺少主星交谈面板"));
                Heading->UpdateAllAttributes();
                if (Heading->GetText().ToString() != Camp::Title(EGHHubService::Guide).ToString())
                    return Fail(TEXT("交谈未打开接引官面板"));
                const int32 Before = Journey->LastRequest().Id;
                if (!(bFirst ? Camp::ClickQuest(Root, Definition) : Camp::ClickDefinition(Root, Command, Definition)))
                    return false;
                if (Journey->LastRequest().Id <= Before || Journey->LastRequest().Action != Command)
                    return Fail(TEXT("接引官没有走原服务站操作"));
                SlateTests::SendWalkKey(EKeys::J, true);
                SlateTests::SendWalkKey(EKeys::J, false);
                bAtGuide = false;
                return Wait(*Journey, Journey->LastRequest().Id, Step + 1, Expect);
            };
            // 星港两侧分别集合，双方均看到对方在登船范围后再发出返航请求。
            if (Id == TEXT("B1") && ((bFirst && Step == 14) || (!bFirst && Step == 20)))
            {
                if (bFirst && Copper <= 0)
                {
                    if (!Equip(Pack::EEntry::Tunnel)) return false;
                    Copper = Stock.Quantity(Inventory::CopperOre);
                    if (Copper <= 0) return false;
                }
                const FVector Side = (Sites.Port - Sites.Plateau).GetSafeNormal();
                if (!ApproachMarker(*Pawn, Sites.Port + Side * (bFirst ? -1.2 : 1.2), 125.) ||
                    !AGHFieldStation::AtPort(*Pawn) || !Equip(Pack::EEntry::Sword)) return false;
                if (!ReturnAt)
                {
                    if (!Peer || Peer->HeldItem() != EGHHeldItem::Sword || !AGHFieldStation::AtPort(*Peer)) return false;
                    ReturnAt = Now + .7;
                }
                if (Now < ReturnAt) return false;
                auto* Prefs = UGHPlayerSettings::For(World);
                if (!Prefs || !Prefs->Set(Options::EId::CombatFeedback, bFirst ? 1 : 2, false))
                    return Fail(TEXT("未能设置返航前的战斗反馈"));
                return Depart(TEXT("C"));
            }
            if (Id == TEXT("C") && ((bFirst && Step == 15) || (!bFirst && Step == 21)))
            {
                if (!Peer) return false;
                const auto* Prefs = UGHPlayerSettings::For(World);
                if (!Prefs || Prefs->ComfortScale() != (bFirst ? .3f : 0.f))
                    return Fail(TEXT("换星后丢失或串用战斗反馈偏好"));
                if (FVector::Dist(Pawn->GetActorLocation(), Peer->GetActorLocation()) < 100.)
                    return Fail(TEXT("两人同时返港落点重叠"));
                if (bFirst)
                    return (Copper > 0 && Stock.Quantity(Inventory::CopperOre) == Copper && Wood == 8 &&
                        Log.Wallet.Balance == 4 && Log.Skills.Knows(Skills::DefaultDash) &&
                        Task.Stage == EGHQuest::Claimed && !Hunt.Id) || Fail(TEXT("采矿返航未保留物资或成长"));
                return (Wood == 1 && !Stone && !Stock.Quantity(Inventory::CopperOre) && Log.Wallet.Balance == 102 &&
                    Hunt.Stage == EGHQuest::Claimed && !Task.Id && !Log.Skills.Knows(Skills::DefaultDash)) ||
                    Fail(TEXT("乙返港后个人账目不符"));
            }
            if (!bFirst)
            {
                if (Id == TEXT("C"))
                {
                    switch (Step)
                    {
                    case 0:
                        if (!Peer || !Equip(Pack::EEntry::Fill)) return false;
                        Resident = Pawn;
                        ++Step;
                        return false;
                    case 1:
                        if (Peer) return false;
                        if (Pawn != Resident.Get() || Wood != 5 || Stone || Log.Wallet.Balance || Task.Id)
                            return Fail(TEXT("甲离开后留守角色或资产变化"));
                        return Open();
                    case 2: case 3: return Order(Action::Trade, 1002);
                    case 4: return Order(Action::Accept, Quests::DefaultQuest);
                    case 5: return Order(Action::Trade, 1009);
                    case 6:
                    {
                        // 先核对只读异星报价，再绕开客户端直接向 C 提交有效版本和足量石材。
                        const auto List = Camp::Entries(Visit, Action::Trade);
                        const auto Row = SlateTests::FindWidget(List, Camp::DefinitionTag(Action::Trade, 1012));
                        const auto Label = Row ? StaticCastSharedPtr<STextBlock>(
                            SlateTests::FindWidget(Row.ToSharedRef(), TEXT("STextBlock"))) : nullptr;
                        if (Stone != 2 || Wood != 1 || Log.Wallet.Balance || !Label ||
                            !Label->GetText().ToString().Contains(TEXT("A2")) ||
                            Camp::ClickDefinition(List, Action::Trade, 1012) || Journey->SendDefinition(Action::Trade, 1012))
                            return Fail(TEXT("C 未正确预告异星收购或允许本地下单"));
                        auto Forged = Journey->LastRequest();
                        ++Forged.Id;
                        Forged.DefinitionId = 1012;
                        Forged.Journal = Log.Revision;
                        Forged.Inventory = Stock.Revision;
                        Forged.Layout = Stock.Layout.Version;
                        return Resend(*Journey, Forged, 7, EExpect::WrongStation);
                    }
                    case 7:
                        if (Pawn != Resident.Get() || Stone != 2 || Wood != 1 || Log.Wallet.Balance || Task.Id ||
                            Hunt.Stage != EGHQuest::Active) return Fail(TEXT("C 异星拒单后账目变化"));
                        if (!ApproachMarker(*Pawn, Sites.Port, 190.) || !Peer || Peer->HeldItem() != EGHHeldItem::Drill ||
                            !AGHFieldStation::AtPort(*Pawn)) return false;
                        return Depart(TEXT("A2"));
                    case 16:
                        if (!Peer) return false;
                        if (Hunt.Stage != EGHQuest::Ready || Hunt.Progress != 1 || Log.Wallet.Balance != 2)
                            return Fail(TEXT("返港丢失讨伐进度或收购收入"));
                        return Open();
                    case 17: return Order(Action::TurnIn, Quests::DefaultQuest);
                    case 18:
                        if (Hunt.Stage != EGHQuest::Claimed || Log.Wallet.Balance != 102)
                            return Fail(TEXT("C 讨伐交单结算错误"));
                        if (Equip(Pack::EEntry::Fill)) ++Step;
                        return false;
                    case 19: return Peer ? false : Fly(TEXT("B1"));
                    default: return false;
                    }
                }
                if (Id != TEXT("A2")) return false;
                const auto Trail = Game->Planet().Terrain()->ApproachTrail();
                if (Trail.Num() < 3) return Fail(TEXT("训练场步道缺失"));
                switch (Step)
                {
                case 8: return Open();
                case 9:
                    if (Wood != 1 || Stone != 2 || Log.Wallet.Balance || Hunt.Stage != EGHQuest::Active ||
                        !Camp::ClickDefinition(Camp::Entries(Visit, Action::Trade), Action::Trade, 1012))
                        return Fail(TEXT("A2 实际收购未能发起"));
                    return Wait(*Journey, Journey->LastRequest().Id, 10);
                case 10:
                    if (Stone || Log.Wallet.Balance != 2) return Fail(TEXT("A2 石材收购结算错误"));
                    if (Equip(Pack::EEntry::Empty) && ApproachMarker(*Pawn, Trail[1], 175.)) ++Step;
                    return false;
                case 11:
                    if (!ApproachMarker(*Pawn, Sites.Training, 200.) || !AGHFieldStation::AtTraining(*Pawn)) return false;
                    return Send(*Journey, Action::Open, 12);
                case 12:
                {
                    const auto* Field = AGHFieldStation::StationAt(*World, EGHStationSite::Training);
                    if (!Field || !IsValid(Log.Camp) || !AGHFieldStation::AtTraining(*Pawn)) return false;
                    const auto CanSummon = [&] { return Visit.CanCommand(Action::Hunt, nullptr, Quests::DefaultQuest); };
                    if (!CanSummon()) return Fail(TEXT("无遮挡时训练场召唤按钮不可用"));
                    const bool bBlocked = Occluded(*Field, [&]{ return AGHFieldStation::AtTraining(*Pawn) || CanSummon(); });
                    if (!bBlocked) return Fail(TEXT("训练场遮挡时召唤按钮仍可用"));
                    const auto Before = Journey->LastRequest().Id;
                    if (!Camp::ClickQuest(Camp::Entries(Visit, Action::Accept), Quests::DefaultQuest) ||
                        Journey->LastRequest().Id <= Before || Journey->LastRequest().Action != Action::Hunt)
                        return Fail(TEXT("移除遮挡后未能通过委托按钮召唤"));
                    return Wait(*Journey, Journey->LastRequest().Id, 13);
                }
                case 13:
                {
                    if (Hunt.Stage == EGHQuest::Ready) { ++Step; return false; }
                    auto* Beast = IsValid(Log.Camp) ? Log.Camp->Beast.Get() : nullptr;
                    if (!IsValid(Beast) || !Beast->Health() || !Pawn->Actions().Allows(EGHMotion::Interact) ||
                        !Melee.Ready(*Pawn, *Beast)) return false;
                    if (!Journey->Send(Action::Charge, 0, Beast)) return Fail(TEXT("未能攻击训练兽"));
                    Resume = Now + .65;
                    return Send(*Journey, Action::ReleaseCharge, 13);
                }
                case 14:
                    if (ApproachMarker(*Pawn, Trail[1], 175.)) ++Step;
                    return false;
                case 15: return Fly(TEXT("C"));
                default: return false;
                }
            }
            if (Id == TEXT("A1") && Step == 3)
            {
                if (!Equip(Pack::EEntry::Tunnel) || Wood != 10 || Task.Stage != EGHQuest::Ready) return false;
                return Fly(TEXT("C"));
            }
            if (Id != TEXT("C")) return false;
            switch (Step)
            {
            case 0:
            {
                if (!Peer || Peer->HeldItem() != EGHHeldItem::Shovel) return false;
                const auto* Hill = Chart.Planets.FindByPredicate([](const auto& P){ return P.Id == TEXT("B1"); });
                const auto* Valley = Chart.Planets.FindByPredicate([](const auto& P){ return P.Id == TEXT("A2"); });
                if (!Chart.Homes.IsEmpty() || !Hill || !Hill->Resources.Contains(TEXT("富铜")) ||
                    !Valley || !Valley->Resources.Contains(TEXT("石材")) || Wood != 5 || Log.Wallet.Balance ||
                    AGHFieldStation::AtPort(*Pawn)) return Fail(TEXT("主星落点、初始资产或星图错误"));
                return Open();
            }
            case 1: return Order(Action::Accept, Quests::FirstVoyage);
            case 2:
                if (Task.Stage != EGHQuest::Active || Task.Progress) return Fail(TEXT("初始木材抵扣了进度"));
                return Fly(TEXT("A1"));
            case 4:
                if (!Peer) return false;
                if (Wood != 10 || Task.Stage != EGHQuest::Ready || Task.Progress != 5) return Fail(TEXT("返航进度丢失"));
                return Open();
            case 5: return Order(Action::TurnIn, Quests::FirstVoyage);
            case 6:
                if (Log.Wallet.Balance != 10 || Wood != 10) return Fail(TEXT("交单扣料或发奖错误"));
                return Order(Action::TurnIn, Quests::FirstVoyage, EExpect::Refusal);
            case 7: return Order(Action::Learn, Skills::DefaultDash);
            case 8: return Order(Action::Learn, Skills::DefaultDash, EExpect::Refusal);
            case 9: return Order(Action::Trade, 1002);
            case 10:
                if (Wood != 8 || Log.Wallet.Balance != 4 || !Log.Skills.Knows(Skills::DefaultDash))
                    return Fail(TEXT("首航结算不符"));
                if (!Pawn->KnowsDash(Skills::DefaultDash) || !Pawn->Actions().Allows(EGHMotion::Dash)) return false;
                return Order(Action::Dash, Skills::DefaultDash);
            case 11:
                if (Journey->Last().Motion.Motion != EGHMotion::Dash || Journey->Last().Motion.SkillId != Skills::DefaultDash)
                    return Fail(TEXT("主星疾步未实际施放"));
                if (!Equip(Pack::EEntry::Tunnel)) return false;
                Resident = Pawn;
                Slots = Stock.Layout.Slots;
                ++Step;
                return false;
            case 12:
                if (!Peer) ++Step;
                return false;
            case 13:
                if (Pawn != Resident.Get() || Stock.Layout.Slots != Slots || Log.Wallet.Balance != 4 || Hunt.Id)
                    return Fail(TEXT("乙外出时甲的资产或角色发生变化"));
                if (!Peer || Peer->HeldItem() != EGHHeldItem::Shovel) return false;
                return Fly(TEXT("B1"));
            default: return false;
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGHPlanetTravelNetworkTest, "GalaxyHaven.Network.PlanetTravel",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FGHPlanetTravelNetworkTest::RunTest(const FString&)
{
    const auto Run = MakeShared<GH::JourneyTests::FFirstFlight>(*this);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Run] { return Run->Tick(); }));
    return true;
}
#endif
