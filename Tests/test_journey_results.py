"""用小型日志验证联机验收的成功与拒绝路径，无需启动引擎。"""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import verify_journey
from journey_building import BUILDING, verify_race
from journey_catalog import catalog_size, published_version, verify_version
from journey_plan import select_cases, sessions
from verify_journey import JOURNEY, NETWORK_CASES, ROOT, SERVER_CASES, server_flags
from journey_peers import verify_results


SCENE = "GalaxyHaven home ready: radius=100m chunks=364 crc=a mesh=b\n"


class JourneyResultsTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.session = Path(folder.name)

    def write(self, actor, text):
        (self.session / f"{actor}.log").write_text(text, encoding="utf-8")

    def check(self, case):
        with redirect_stdout(StringIO()):
            return verify_results(self.session, case, ("Client1", "Client2"))

    def test_independent_offer_versions(self):
        shops, recipes, facilities = (catalog_size("JourneyCatalog", path)
            for path in ("Economy/Shops", "Economy/Recipes", "Building/Facilities"))
        header = f"Offers shops=11/{shops} recipes=22/{recipes} facilities=33/{facilities}\n"
        rejected = "".join(f"Journey id=5 action=27 owner={p} result=2 replay=0 revision=2 definition=1091 catalog=22\n"
                           f"Journey id=13 action=27 owner={p} result=1 replay=0 revision=2 definition=1012 catalog=11\n"
                           for p in ("A", "B"))
        versions = published_version("CatalogReject", header + rejected)
        self.assertEqual(versions, ("11", "22", "33"))
        result = "NetworkCatalogReject OK driver=1 rejected=12 shops=11 recipes=22 facilities=33"
        self.assertTrue(verify_version("CatalogReject", "Client1", result, versions))
        with redirect_stdout(StringIO()):
            self.assertFalse(verify_version("CatalogReject", "Client2", result.replace("recipes=22", "recipes=11"), versions))
            self.assertIsNone(published_version("CatalogReject", header + rejected.replace("owner=B", "owner=A")))
            self.assertIsNone(published_version("CatalogReject", header + rejected.replace("catalog=22", "catalog=11")))
            self.assertIsNone(published_version("CatalogReject", header + rejected.replace("result=1", "result=0", 1)))

    def test_trade_and_order_have_distinct_receipts(self):
        shops, recipes, facilities = (catalog_size("JourneyCatalog", path)
            for path in ("Economy/Shops", "Economy/Recipes", "Building/Facilities"))
        log = (f"Offers shops=1/{shops + 64} recipes=2/{recipes} facilities=3/{facilities}\n"
               "Journey id=1 action=27 owner=A result=0 replay=0 revision=2 definition=1091 catalog=1\n"
               "Journey id=2 action=28 owner=A result=0 replay=0 revision=3 definition=2091 catalog=2\n")
        self.assertEqual(published_version("Catalog", log), ("1", "2", "3"))
        with redirect_stdout(StringIO()):
            self.assertIsNone(published_version("Catalog", log.replace("catalog=2", "catalog=1")))

    def test_terrain_requires_six_edits_and_matching_collisions(self):
        edits = "".join(f"LogTemp: Display: GalaxyHaven terrain committed player={player} tool={tool}\n"
                        for player in ("A", "B") for tool in (0, 0, 1))
        result = ("region applied seq=1 total=12 rev=3 rocks=0\n"
                  "region applied seq=4 total=40 rev=6 rocks=0\n"
                  "NetworkTerrain both players collision OK samples=40 crc=abcd rocks=0\n")
        self.write("Server", edits)
        self.write("Client1", result)
        self.write("Client2", result)
        self.assertTrue(self.check("Terrain"))
        for invalid in (result.replace("abcd", "1234"), result.replace("rev=6 rocks=0", "rev=6 rocks=1")):
            self.write("Client2", invalid)
            self.assertFalse(self.check("Terrain"))
        self.write("Client2", result)
        self.write("Server", edits + edits)
        self.assertFalse(self.check("Terrain"))

    def test_public_flight_isolated_from_home_fixtures(self):
        def flags(case):
            return server_flags(case, "Automation Now;RunTests", SERVER_CASES.get(case), False)
        travel = flags("PlanetTravel")
        self.assertIn("-ExecCmds=Automation Now;RunTests ^GalaxyHaven.Server.FirstFlight$", travel)
        self.assertFalse(any(x.startswith(("-GHPlanet=", "-GHAllItems", "-GHFullBag")) for x in travel))
        self.assertIn("-GHPlanet=H1", flags("HomeReopen"))
        self.assertIn("-GHTestHome", flags("HomeReopen"))
        for case in ("HubProtection", "FieldProtection", "PlanetTravel"):
            self.assertNotIn("-GHTestHome", flags(case))
        self.assertIn("-GHPlanet=A1", flags("FieldProtection"))
        self.assertIn("-GHAllItems", flags("Firearms"))
        self.assertEqual(flags("AntiGravity"), ["-GHPlanet=A1", "-GHAllItems", "-GHWildPeace"])
        self.assertIn("Planet.GravityCell", SERVER_CASES["Server"])
        for case in ("ShipPilot", "FarmAuthority", "WorkTransfer"):
            self.assertEqual(flags(case), [f"-ExecCmds=Automation Now;RunTests ^GalaxyHaven.Server.{case}$"])
        self.assertNotIn("-GHPlanet=H1", flags("HubProtection"))

    def test_anti_gravity_requires_pilot_and_observer(self):
        self.write("Server", SCENE)
        self.write("Client1", SCENE + "NetworkAntiGravity OK pilot=1")
        self.write("Client2", SCENE + "NetworkAntiGravity OK pilot=0")
        self.assertTrue(self.check("AntiGravity"))
        self.write("Client2", SCENE + "NetworkAntiGravity OK pilot=1")
        self.assertFalse(self.check("AntiGravity"))

    def test_flight_reconnects_use_one_player(self):
        for case in ("FlightRecovery", "HomeTransfer"):
            with self.subTest(case=case), redirect_stdout(StringIO()), \
                    patch.object(verify_journey.workspace, "log_directory", return_value=self.session), \
                    patch.object(verify_journey.workspace, "wait_for_server", return_value="127.0.0.1:7777"), \
                    patch.object(verify_journey.subprocess, "Popen", side_effect=lambda *a, **kw: Mock()) as launch, \
                    patch.object(verify_journey, "wait_for_marker", return_value=True) as wait, \
                    patch.object(verify_journey, "wait_for_tests", return_value=True):
                self.assertTrue(verify_journey.run_case("Editor", case, 7777, quick=True))
                server, *clients = launch.call_args_list
                self.assertEqual(len(clients), 4)
                self.assertEqual([call.args[1] for call in wait.call_args_list],
                                 [f"FlightRecovery offline={n}" for n in range(1, 4)])
                ticket = server.kwargs["env"]["GH_PLAYER_TICKETS"]
                for client in clients:
                    self.assertEqual(client.kwargs["env"]["GH_PLAYER_TICKET"], ticket)
                for process in launch.call_args_list:
                    self.assertEqual("-GHTestHome" in process.args[0], case == "HomeTransfer")

    def test_inventory_shared_actions(self):
        tools = ROOT.parent / "GameTools"
        self.assertIn("Action", select_cases("inventory", 0, None, ROOT, tools))
        cases = select_cases("inventory", 3, None, ROOT, tools)
        for case in ("ItemServer", "FieldPack", "CraftAndWear", "TransactionReplay", "SkillServer",
                     "HubProtection", "FacilityVariant", "Terrain", "Mill", "WorkOrder", "ArcheryQuiver",
                     "ArcheryInterrupt", "HomeTransfer", "HomeReopen", "CharacterStore"):
            self.assertEqual(cases.count(case), 1, case)
        self.assertIn("Inventory.EquipmentSlots", SERVER_CASES["Server"])
        self.assertIn("Server.CombatGuard", SERVER_CASES["SkillServer"])
        self.assertIn("Server.Growth", SERVER_CASES["HubProtection"])

    def test_reopen_schedule(self):
        full = select_cases("building", 3, None, ROOT, ROOT.parent / "GameTools")
        self.assertEqual(full.count("HomeReopen"), 1)
        self.assertIn(["HomeReopen"], sessions(full, reuse=True))
        self.assertIn("HomeReopen", NETWORK_CASES)
        self.assertIn("PlanetTravel", NETWORK_CASES)
        self.assertIn("Server.PlanetTravel", SERVER_CASES["Server"])
        self.assertNotIn("HomeReopen", BUILDING)  # 重开单独验收，不参与建造性能基线。
        flags = server_flags("HomeReopen", "Automation RunTests", None, False)
        self.assertIn("-GHKeepReopenedHome", flags)
        self.assertIn("-GHBuildPageSize=1", flags)
        self.assertIn("-ExecCmds=Automation RunTests ^GalaxyHaven.Server.HomeScene$", flags)

    def test_reopen_requires_inflight_edit_and_identical_terrain_rocks_damage(self):
        state = "rev=4 terrain=12 samples=802 surface=ab12cdef rocks=1 damage=7 edits=1234abcd"
        self.write("Server", "ServerReopen final " + state)
        page = "LogTemp: Display: GalaxyHaven region applied seq=1 total=741 rev=11 rocks=1\n"
        final = "LogTemp: Display: GalaxyHaven region applied seq=2 total=802 rev=12 rocks=1\n"
        first = final + "NetworkHomeReopen OK player=1 peer=2 " + state
        second = final + "NetworkHomeReopen OK player=2 peer=1 " + state
        self.write("Client1", first)
        self.write("Client2", second)
        self.assertFalse(self.check("HomeReopen"))
        self.write("Client1", page + first)
        self.assertTrue(self.check("HomeReopen"))
        for invalid in (second + "0", second.replace("edits=1234abcd", "edits=1234abce"),
                        second.replace("damage=7", "damage=6"), second.replace("rocks=1", "rocks=2")):
            self.write("Client2", invalid)
            self.assertFalse(self.check("HomeReopen"))
        self.write("Server", "ServerReopen final " + state.replace("damage=7", "damage=0"))
        self.write("Client1", page + first.replace("damage=7", "damage=0"))
        self.write("Client2", second.replace("damage=7", "damage=0"))
        self.assertFalse(self.check("HomeReopen"))

    def test_work_order_is_personal_and_finishes_once(self):
        flags = server_flags("WorkOrder", "Automation RunTests", None, False)
        self.assertIn("-GHWorkOrder", flags)
        self.assertIn("-GHWildPeace", flags)
        self.assertIn("-ExecCmds=Automation RunTests ^GalaxyHaven.Server.WorkBoard$", flags)
        ready = "Journey ready owner=pc1 order=1 revision=4 definition=2001\n"
        self.assertIn("Server.WorkSelection", SERVER_CASES["FacilityServer"])
        server = SCENE + ready + "ServerWorkBoard OK owner=7 order=1 wood=2 plank=1 retry=1 replay=1 race=1\n"
        observer = SCENE + "NetworkWorkOrder OK first=0 owner=7 order=0 wood=0 plank=0 cycle=1\n"
        self.write("Server", server)
        self.write("Client1", SCENE + "NetworkWorkOrder OK first=1 owner=7 order=1 wood=2 plank=1 cycle=1\n")
        self.write("Client2", observer)
        self.assertTrue(self.check("WorkOrder"))
        self.write("Server", server + ready)
        self.assertFalse(self.check("WorkOrder"))
        self.write("Server", server)
        for original, changed in (("owner=7", "owner=8"), ("plank=0", "plank=1"), ("order=0", "order=1")):
            self.write("Client2", observer.replace(original, changed))
            self.assertFalse(self.check("WorkOrder"))

    def test_work_travel_covers_retries_returns_and_both_owners(self):
        self.assertEqual(select_cases("work", 2, None, ROOT, ROOT.parent / "GameTools"),
                         ["FacilityServer", "WildServer", "WorkOrder", "WorkTravel", "HomeTransfer"])
        flags = server_flags("WorkTravel", "Automation RunTests", None, False)
        self.assertIn("-ExecCmds=Automation RunTests ^GalaxyHaven.Server.WorkTravel$", flags)
        for flag in ("-GHWorkTravel", "-GHWildPeace", "-GHTestHome", "-GHPlanet=H1", "-GHJourneyTest"):
            self.assertIn(flag, flags)
        ready = "Journey ready owner=pc1 order=1 revision=4 definition=2001 place=0\n"
        travel = ("ServerWorkTravel OK workers=2 trips=5 cancelled=3 returned=2 probes=8 replans=1 "
                  "dispatch_us=51.210 travel_us=730.031\n")
        server = SCENE + ready + ready.replace("pc1", "pc2") + travel
        client = SCENE + "NetworkWorkTravel OK owner=7 order=1 wood=2\n"
        self.write("Server", server)
        self.write("Client1", client)
        self.write("Client2", client.replace("owner=7", "owner=9"))
        self.assertTrue(self.check("WorkTravel"))
        for old, new in ((travel, ""), (travel, travel * 2), ("returned=2", "returned=1"),
                         ("probes=8", "probes=7"), ("probes=8", "probes=49"), ("replans=1", "replans=0"),
                         ("probes=8 replans=1", "probes=20 replans=8"), ("51.210", "0.000"), ("730.031", "0.000"),
                         ("pc2", "pc1"), (ready, ready * 2)):
            with self.subTest(new=new):
                self.write("Server", server.replace(old, new))
                self.assertFalse(self.check("WorkTravel"))
        self.write("Server", server)
        for invalid in (client, client + client.replace("owner=7", "owner=9")):
            self.write("Client2", invalid)
            self.assertFalse(self.check("WorkTravel"))

    def test_gather_quest_replay_rejection_and_ownership(self):
        self.assertIn("Server.GatherCredit", SERVER_CASES["QuestServer"])
        self.assertIn("GatherQuest", JOURNEY)
        self.assertIn("-GHGatherQuest", server_flags("GatherQuest", "Automation RunTests", None, False))
        server = SCENE + "".join(
            f"Journey id={key} action={action} owner={owner} result={result} replay={replay} "
            f"revision={revision} inventory=3 layout=3 order=0 definition={definition} catalog=0\n"
            for owner, key, action, result, replay, revision, definition in [
                ("A", 2, 9, 0, 0, 2, 5291), ("B", 2, 9, 0, 0, 2, 5291), ("B", 3, 1, 0, 0, 2, 0),
                ("A", 3, 2, 0, 0, 3, 0), ("A", 3, 2, 0, 1, 3, 0), ("A", 4, 2, 2, 0, 3, 0),
                ("A", 4, 12, 1, 0, 0, 0), ("A", 5, 2, 0, 0, 4, 0), ("A", 6, 12, 0, 0, 5, 0),
                ("A", 7, 12, 10, 0, 5, 0), ("A", 8, 1, 0, 0, 5, 0), ("B", 4, 12, 7, 0, 2, 0)])
        observer = SCENE + "NetworkGatherQuest OK first=0 quest=5291 progress=0 metal=0 stored=0 balance=0\n"
        self.write("Server", server)
        self.write("Client1", observer)
        self.write("Client2", SCENE + "NetworkGatherQuest OK first=1 quest=5291 progress=5 metal=6 stored=0 balance=75\n")
        self.assertTrue(self.check("GatherQuest"))
        self.write("Client1", observer.replace("progress=0", "progress=3"))
        self.assertFalse(self.check("GatherQuest"))
        self.write("Client1", observer)
        for old, wrong in (("replay=1", "replay=0"), ("replay=1 revision=3", "replay=1 revision=4"),
                           ("result=2 replay=0 revision=3", "result=2 replay=0 revision=4"),
                           ("owner=B", "owner=A"), ("result=10", "result=0")):
            self.write("Server", server.replace(old, wrong))
            self.assertFalse(self.check("GatherQuest"))

    def test_gather_off_preserves_trade_and_private_storage(self):
        self.assertIn("GatherOff", JOURNEY)
        self.assertNotIn("-GHGatherQuest", server_flags("GatherOff", "Automation RunTests", None, False))
        steps = [
            f"Journey id={key} action={action} owner={owner} result={result} replay=0 "
            f"revision=2 inventory={version} layout={version} order=0 definition={definition} catalog=0\n"
            for owner, key, action, result, version, definition in [
                ("B", 2, 1, 0, 2, 0), ("A", 2, 2, 0, 2, 0), ("A", 3, 27, 0, 3, 1001),
                ("A", 4, 1, 0, 6, 0), ("B", 3, 12, 7, 2, 0)]]
        server = SCENE + "".join(steps)
        miner = SCENE + "NetworkGatherOff OK first=1 quest=0 progress=0 metal=0 stored=1 balance=20 camp=6\n"
        observer = SCENE + "NetworkGatherOff OK first=0 quest=0 progress=0 metal=0 stored=0 balance=0 camp=7\n"
        self.write("Server", server)
        self.write("Client1", miner)
        self.write("Client2", observer)
        self.assertTrue(self.check("GatherOff"))
        for bad in (server.replace("action=27", "action=9"), server.replace(steps[3], ""),
                    SCENE + "".join(steps[:3] + steps[3:][::-1]), server.replace("inventory=6", "inventory=5"),
                    server.replace(steps[4], steps[4].replace("layout=2", "layout=3"))):
            self.write("Server", bad)
            self.assertFalse(self.check("GatherOff"))
        self.write("Server", server)
        for old, wrong in (("camp=7", "camp=5"), ("stored=0", "stored=1"), ("balance=0", "balance=20")):
            self.write("Client2", observer.replace(old, wrong))
            self.assertFalse(self.check("GatherOff"))
        self.write("Client2", observer)
        for old, wrong in (("quest=0", "quest=5291"), ("stored=1", "stored=0"), ("balance=20", "balance=0")):
            self.write("Client1", miner.replace(old, wrong))
            self.assertFalse(self.check("GatherOff"))

    def test_hunt_scenarios_use_independent_fixtures(self):
        pack = server_flags("PackHunt", "Automation RunTests", None, False)
        field = server_flags("FieldHunt", "Automation RunTests", None, False)
        self.assertIn("-GHPackHunt", pack)
        self.assertNotIn("-GHWildPeace", pack)
        self.assertNotIn("-GHFieldHunt", pack)
        self.assertIn("-GHFieldHunt", field)
        self.assertIn("-GHFieldTargets", field)
        self.assertNotIn("-GHPackHunt", field)
        self.assertNotIn("-GHQuestVariantTest", field)

    def test_pack_hunt_requires_same_target_and_exclusive_windup(self):
        server = (SCENE + "ServerPackHunt OK pin=1 flank=2 blocked=1 reopened=2\n"
                  "PackHunt warn member=1 target=17 serial=1\n"
                  "PackHunt release member=1 serial=1\n"
                  "PackHunt warn member=2 target=17 serial=2\n")
        for i in (1, 2):
            self.write(f"Client{i}", SCENE + f"NetworkPackHunt OK victim={i % 2} target=17 warned=2\n")
        self.write("Server", server)
        self.assertTrue(self.check("PackHunt"))
        self.write("Server", server.replace("PackHunt release member=1 serial=1\n", ""))
        self.assertFalse(self.check("PackHunt"))
        self.write("Server", server)
        self.write("Client2", SCENE + "NetworkPackHunt OK victim=0 target=18 warned=2\n")
        self.assertFalse(self.check("PackHunt"))

    def test_field_hunt_requires_one_drop_per_kill_and_distinct_serials(self):
        server = SCENE
        for n in (1, 2):
            for player in (1, 2):
                drop = int(n == player)
                server += (f"Quest defeat player={player} encounter=1 monster=6101 table={7101 * drop} version={drop} "
                           f"quest=5191 progress={n} pending={int(n >= player)} serial={n} drop={drop} credit=1\n")
        for i in (1, 2):
            self.write(f"Client{i}", SCENE + f"NetworkFieldHunt OK first={i % 2} quest=5191 ready=2 loot=1 "
                       "table=7101 down=2 generation=1 retry=1\n")
        self.write("Server", server)
        self.assertTrue(self.check("FieldHunt"))
        for bad in (server.replace("serial=2", "serial=1"), server.replace("drop=0", "drop=1"),
                    server.replace("progress=2", "progress=1"), server + server):
            self.write("Server", bad)
            self.assertFalse(self.check("FieldHunt"))

    def test_unified_race_requires_receipts_and_single_charge(self):
        lines = ["GalaxyHaven building committed id=2 floor=1 kind=1 rev=2 collision=1"]
        for op, kind in ((1, 0), (2, 1)):
            lines.append(f"GalaxyHaven building decision player=p1 op={op} target=0 kind={kind} "
                         "expected=0 terrain=0 result=10 id=0 rev=0 replay=0")
        for player in (1, 2):
            first, win = int(player == 1), int(player == 2)
            self.write(f"Client{player}", f"NetworkUnifiedRace OK player={player} first={first} won={win} "
                       f"revision=2 parts=2 cubes={win} replay=1 tamper=1 stale=1 recovered={1-first} inventory_stale=1 hit_stale=1 range=1"
                       + ("\nNetworkUnifiedRace rejected category=1 layout=1 rev=0 unchanged=1" if first else "")
                       + (f"\nNetworkUnifiedRace expired player={player} op=1 retained=63 evicted=64 revision=2" if win else ""))
            race = 4 if first else 1
            for op, status, part, replay in ((race, 0 if win else 9, win*2, 0), (race+1, 9, 0, 0),
                                             (race, 0 if win else 9, win*2, 1), (race, 10, 0, 1)):
                lines.append(f"GalaxyHaven building decision player=p{player} op={op} target=1 kind=1 "
                             f"expected=1 terrain=0 result={status} id={part} rev=2 replay={replay}")
            for op, (target, status) in enumerate(((2, 9), (2, 9), (0, 2)), race+2):
                lines.append(f"GalaxyHaven building decision player=p{player} op={op} target={target} kind=1 "
                             f"expected=2 terrain=0 result={status} id=0 rev=2 replay=0")
        for rows, expected in ((lines, True), (lines[1:], False), (lines+[lines[0]], False),
                               (lines[:-1]+[lines[-1].replace("target=0", "target=2")], False),
                               (lines[:-2]+[lines[-2].replace("result=9", "result=3"), lines[-1]], False),
                               (lines[:6]+lines[7:], False), (lines[:1]+lines[2:], False)):
            self.write("Server", "\n".join(rows))
            self.assertEqual(verify_race(self.session), expected)
        self.write("Server", "\n".join(lines))
        self.write("Client1", "NetworkUnifiedRace OK player=1 first=1 won=0 revision=2 parts=2 cubes=1 "
                   "replay=1 tamper=1 stale=1 recovered=0 inventory_stale=1 hit_stale=1 range=1")
        self.assertFalse(verify_race(self.session))

    def test_roles_and_surface_must_both_match(self):
        self.write("Server", SCENE)
        self.write("Client1", SCENE + "NetworkTraversal local OK")
        self.write("Client2", SCENE + "NetworkTraversal remote OK")
        self.assertTrue(self.check("Traversal"))
        self.write("Client2", SCENE + "NetworkTraversal local OK")
        self.assertFalse(self.check("Traversal"))
        self.write("Client2", SCENE.replace("crc=a", "crc=c") + "NetworkTraversal remote OK")
        self.assertFalse(self.check("Traversal"))

    def test_passive_skill_replay_and_private_balance(self):
        count = catalog_size("SkillVariant", "Combat/Skills")
        rows = [(5, 18, 0, 5, 3091), (5, 18, 1, 5, 3091), (7, 18, 0, 6, 3092),
                (8, 18, 0, 7, 3093), (8, 18, 1, 7, 3093), (11, 19, 0, 7, 3091), (11, 19, 1, 7, 3091)]
        log = SCENE + f"Skill catalog version=42 entries={count}\n" + "".join(
            f"Journey id={seq} action={action} owner=A result=0 replay={replay} revision={rev} "
            f"inventory=4 definition={skill} catalog=42\n" for seq, action, replay, rev, skill in rows)
        driver = SCENE + "NetworkSkillVariant OK driver=1 balance=8 skill=3091 version=42"
        self.write("Client1", driver)
        self.write("Client2", SCENE + "NetworkSkillVariant OK driver=0 balance=0 skill=3091 version=42")
        self.write("Server", log)
        self.assertTrue(self.check("SkillVariant"))
        self.write("Client1", driver.replace("balance=8", "balance=5"))
        self.assertFalse(self.check("SkillVariant"))
        self.write("Client1", driver)
        for before, after in (("replay=1 revision=7", "replay=1 revision=8"), ("id=8", "id=9"),
                              ("owner=A", "owner=B"), ("definition=3093", "definition=3092")):
            self.write("Server", log.replace(before, after, 1))
            self.assertFalse(self.check("SkillVariant"))

    def test_two_pack_cycle(self):
        header = SCENE + "Item catalog version=42\n"
        # 故意换容量与目录编号，商品和配方共用一个编号。
        steps = [(27, 0, 1002), (27, 0, 501), (29, 0, 502), (6, 0, 0), (29, 0, 501),
                 (6, 0, 0), (7, 4, 0), (6, 4, 0), (6, 0, 0), (7, 0, 0)]
        log = header + "".join(f"Journey id={i} action={op} owner={owner} result={result} replay=0 "
                               f"revision=1 layout={i} definition={key} catalog=8\n"
                               for owner in ("A", "B") for i, (op, result, key) in enumerate(steps, 1))
        self.write("Server", log)
        for i in range(2):
            self.write(f"Client{i+1}", SCENE + f"Pack cycle first={i} small=3 large=7 version=42 rollback=2\n"
                       f"NetworkCraftAndWear OK first={i}\n")
        self.assertTrue(self.check("CraftAndWear"))
        for before, after in (("result=4", "result=0"), ("owner=A", "owner=B"), ("definition=502", "definition=501"),
                              ("layout=8 ", "layout=7 "), ("action=7 owner=A result=4", "action=6 owner=A result=4")):
            self.write("Server", log.replace(before, after, 1))
            self.assertFalse(self.check("CraftAndWear"))
        self.write("Server", header)
        status = SCENE + "NetworkAllItems OK base=33 bonus=7 removed=1 version=42"
        self.write("Client1", status)
        self.write("Client2", status)
        self.assertTrue(self.check("AllItems"))
        for before, after in (("bonus=7", "bonus=4"), ("version=42", "version=43"), ("removed=1", "removed=0")):
            self.write("Client2", status.replace(before, after))
            self.assertFalse(self.check("AllItems"))

    def test_item_version_on_both_clients(self):
        self.write("Server", SCENE + "Item catalog version=42\n" + "".join(
            f"Equipment authority entry={item} version=42 accepted=1\n" for item in (128, 40, 128)))
        self.write("Client1", SCENE + "NetworkItemVariant OK driver=0 entry=128 window=110-230 healed=4+6 version=42")
        other = SCENE + "NetworkItemVariant OK driver=1 entry=128 window=110-230 healed=4+6 version=42"
        self.write("Client2", other)
        self.assertTrue(self.check("ItemVariant"))
        self.write("Client2", other.replace("version=42", "version=43"))
        self.assertFalse(self.check("ItemVariant"))
        self.write("Client2", other.replace("healed=4+6", "healed=4+4"))
        self.assertFalse(self.check("ItemVariant"))

    def test_replay_checks_every_receipt(self):
        collected = "".join(f"Journey id=1 action=4 owner={player} result=0 replay=0 \n" for player in ("a", "b"))
        stale = collected.replace("result=0", "result=2")
        opens = "".join(f"Journey id={i} action=0 owner={player} result=0 replay=0 "
                        "revision=2 inventory=3 layout=4 order=1 \n"
                        for player in ("a", "b") for i in range(4, 36))
        self.write("Server", collected + opens)
        self.assertFalse(self.check("TransactionReplay"))
        self.write("Server", collected + stale + opens)
        self.assertFalse(self.check("TransactionReplay"))
        records = collected + opens + stale
        self.write("Server", records)
        self.assertTrue(self.check("TransactionReplay"))
        self.write("Server", records.replace("result=2 replay=0", "result=2 replay=1", 1))
        self.assertFalse(self.check("TransactionReplay"))
        self.write("Server", records.replace("inventory=3", "inventory=4", 1))
        self.assertFalse(self.check("TransactionReplay"))


    def stock_scene(self, count, revision):
        return (SCENE + "GalaxyHaven placement tuning stock=20\n" +
                "".join(f"GalaxyHaven building state rev={i+1} parts={count} crc=ca11 pose=deed\n"
                        for i in range(revision)))

    def test_stock_edit_requires_identical_geometry_and_unique_refund(self):
        prefix = self.stock_scene(1, 3)
        self.write("Server", prefix)
        self.write("Client1", prefix + "NetworkStockEdit OK player=1 builder=1 rev=3 rod=1 wood=10")
        observer = prefix + "NetworkStockEdit OK player=2 builder=0 rev=3 rod=0 wood=0"
        self.write("Client2", observer)
        self.assertTrue(self.check("StockEdit"))
        for bad in (observer.replace("deed", "baad"), observer.replace("rod=0", "rod=1"),
                    observer.replace("wood=0", "wood=10"), observer.replace("player=2","player=1")):
            self.write("Client2", bad)
            self.assertFalse(self.check("StockEdit"))

    def test_group_requires_all_members_and_billing(self):
        report = "NetworkStockGroup OK player={} builder={} revision=2 parts=144 nested=2 cubes={}"
        for count, paid, expected in ((144,144,True), (128,144,False), (144,128,False)):
            prefix = self.stock_scene(count,2)
            self.write("Server", prefix)
            self.write("Client1", prefix + report.format(1,1,paid))
            self.write("Client2", prefix + report.format(2,0,0))
            self.assertEqual(self.check("StockGroup"),expected)
        for count in (128,129):
            case = f"StockGroup{count}"
            prefix = self.stock_scene(count,2)
            self.write("Server", prefix)
            result = report.replace("StockGroup",case).replace("144",str(count))
            self.write("Client1", prefix + result.format(1,1,count))
            self.write("Client2", prefix + result.format(2,0,0))
            self.assertTrue(self.check(case))

    def test_house_starts_without_supplies(self):
        flags = server_flags("StockHouse", "", None, True)
        self.assertFalse(set(flags).intersection(("-GHAllItems","-GHFullBag","-GHPlatformStock")))
        self.assertNotIn("-GHFullBag", server_flags("StockHouseCraft", "", None, True))
        prefix = self.stock_scene(7,2)
        self.write("Server",prefix)
        self.write("Client1",prefix + "NetworkStockHouse OK player=1 rev=2 parts=7 paid=4 crafted=5")
        for paid, expected in ((2,False), (4,False), (3,True)):
            self.write("Client2",prefix + f"NetworkStockHouse OK player=2 rev=2 parts=7 paid={paid} crafted=5")
            self.assertEqual(self.check("StockHouse"),expected)
        self.write("Server",prefix + "GalaxyHaven full bag player=1")
        self.assertFalse(self.check("StockHouse"))

    def test_house_requires_crafting_and_both_walks(self):
        prefix = self.stock_scene(265,1)
        self.write("Server",prefix)
        for view in ("house","upstairs"):
            (self.session / f"StockHouseCraft-{view}.png").write_bytes(bytes(1024))
        result = ("NetworkStockHouseCraft OK player={} rev=1 parts=265 paid={} "
                  "floor=20 door=1 stair=1 walk=1 return=1 window=14 replaced=0")
        supply = "StockHouseCraft harvested=8 crafted=265 woodLeft=35\n"
        def walk(player, count):
            return "".join(f"LogTemp: Display: House walk player={player} waypoint={i} height=39\n" for i in range(count))
        for report, steps, passed in ((supply,10,True), ("",10,False), (supply.replace("265","264"),10,False),
                                      (supply,9,False), (supply,12,True)):
            self.write("Client1",prefix + report + walk(1,10) + result.format(1,265))
            self.write("Client2",prefix + walk(2,steps) + result.format(2,0))
            self.assertEqual(self.check("StockHouseCraft"),passed)

    def test_strong_impact_requires_real_split(self):
        prefix = self.stock_scene(6,4)
        self.write("Server",prefix)
        for i in (1,2):
            self.write(f"Client{i}",prefix + f"NetworkStockFall OK player={i} builder={i-1} revision=4 "
                                           "parts=6 weak=2 strong=2 groups=3 broken=1")
        self.assertFalse(self.check("StockFall"))
        self.write("Server",prefix + "GalaxyHaven debris split group=5 target=6 speed=400 members=2 groups=2")
        self.assertTrue(self.check("StockFall"))


if __name__ == "__main__":
    unittest.main()
