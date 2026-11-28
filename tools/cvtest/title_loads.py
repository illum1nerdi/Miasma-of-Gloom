"""Weekly fresh/returned Load comparisons and repeated native returns."""
import json
import struct
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cvtest
from return_memory import MemoryGame


def steps(name):
    return cvtest.load(HERE / "scenarios" / (name + ".json"))["steps"]


def go_back():
    return {"press": "0:back+start:1850,1950:wait:100",
            "expect": ["found(log, 'title: Back and Start held, returning')"]}


def enter_title():
    page = steps("title-continue")[0].copy()
    page["until"] += " and ui.title.since >= 1"
    # one start of the game in the whole log: a restart's log has two whatever the platform, window or verbosity
    page["expect"] = ["same_window", "not found(runlog, 'Relaunched')",
                      "len(found(runlog, '^tests: a test drives this game')) == 1"]
    return page


def load_slot(clock, label):
    pages = steps("title-continue")
    pages[0] = enter_title()
    return [*pages, {"until": f"play_time == {clock} and ui.screen != 'load_confirm'",
                     "poll": "1f:wait", "timeout": 20, "why": "[ui,play_time]", "shot": label + "-clock"},
            {"until": "slot_matches_disk", "poll": "1f:wait", "timeout": 20,
             "why": "[ui,play_time,slot_matches_disk]", "shot": label + "-restored"},
            {"until": "player.active and not loading and not cutscene and not menu and not modal",
             "poll": "5f:wait", "poll_by": [["cutscene", "0:start,40f:wait"]],
             "timeout": 75, "shot": label}]


# Live spans copied by the slot serializer (0x33E050 / EU 0x33FBE0).
SIZES = (0x70C, 0xAF20, 0xC10, 0x134, 0x7A40, 0x70)
USA = (0xB23700, 0xB2A350, 0xAFD220, 0xB01C20, 0xB1B900, 0xB24310)
EU = (0xB2B060, 0xB31CB0, 0xB04830, 0xB09230, 0xB23258, 0xB2BC70)


def compare(save):
    disk = next(save.rglob("C2Save.dat")).read_bytes()
    clock, = struct.unpack_from("<I", disk, 0x1B8)
    fresh, returned = load_slot(clock, "fresh"), load_slot(clock, "returned")
    fields = ["name", "mode", "map", "room", "player.hp", "player.hp_max", "player.mp",
              "player.mp_max", "player.exp", "player.gold"]
    returned[-1]["expect"] = [f"{field} == shots['fresh'].state.{field}" for field in fields]
    returned[-1]["expect"].append("[r._d for r in evo.devils] == [r._d for r in shots['fresh'].state.evo.devils]")
    blocks = EU if "eu" in save.name else USA
    dump = ",".join(f"{addr:#x}:{size:#x}" for addr, size in zip(blocks, SIZES))
    settings = {"title_combo": True}
    if save.name == "pt999":
        settings["translation"] = "PTBR-PS2"
    return {"dump": dump, "name": "title-load-" + save.name, "save": save.name, "settings": settings,
            "release": "eu" if "eu" in save.name else "usa",
            "steps": [*fresh, go_back(), *returned]}


def endurance():
    load = steps("load-save")
    route = list(load)
    for lap in range(20):
        room = (1, 12, 27, 2, 3)[lap % 5]
        route.extend([{"press": f"0:warp=5.{room},15f:wait"},
                      {"until": f"map == 5 and room == {room} and player.active and not loading and not cutscene",
                       "timeout": 60, "poll_by": [["cutscene", "0:start,45f:wait"]]},
                      go_back(), enter_title(), *load[1:]])
    minute = ",".join(f"{t + start}:{action}" for t in range(0, 60000, 5000)
                      for start, action in [(0, "lsu:600"), (900, "a:120"), (1400, "lsd:600"), (2400, "heal")])
    route.extend([{"press": minute + ",60000:wait:5", "expect": ["player.active and player.hp > 0 and not menu"]}] * 10)
    return {"name": "title-endurance", "settings": {"title_combo": True}, "save": "first-save",
            "clean_exit": True, "watchdog": 2100, "steps": route}


class SaveGame(cvtest.Game):
    """The clock and inventory are restored on different frames of the same Load."""

    def __init__(self, build, folder, scenario, **kwargs):
        super().__init__(build, folder, scenario, **kwargs)
        slot = next((cvtest.SAVES / scenario["save"]).rglob("C2Save.dat")).read_bytes()
        # The six regions in the slot start at offset 0x1B0; the clock is at +8.
        self.saved = slot[0x1B0:0x1B0 + sum(SIZES)]
        self.clock, = struct.unpack_from("<I", self.saved, 8)
        self.regions = EU if scenario["release"] == "eu" else USA

    def play(self, entries, limit=None):
        state, seconds, error = super().play(entries, limit)
        if state:
            state["slot_matches_disk"] = False
            if state.get("play_time", 0) >= self.clock:
                live = b"".join((self.live / f"mem-{self.n}-{addr:08X}.bin").read_bytes() for addr in self.regions)
                # The previous step checks all four clock bytes when the clock is restored.
                # Play may already have advanced by the time inventory restoration finishes.
                state["slot_matches_disk"] = live[:8] == self.saved[:8] and live[12:] == self.saved[12:]
        return state, seconds, error


def main():
    mode, build = sys.argv[1:3]
    if mode == "endurance":
        cases = [endurance()]
    else:
        cases = [compare(save) for save in sorted(cvtest.SAVES.iterdir()) if any(save.rglob("C2Save.dat"))]
        if not cases:
            raise ValueError("No playable save fixtures")
    ok = True
    with tempfile.TemporaryDirectory() as scratch:
        for case in cases:
            path = Path(scratch) / (case["name"] + ".json")
            path.write_text(json.dumps(case), encoding="utf-8")
            passed = cvtest.run(path, Path(build), False, review="none",
                                game_type=MemoryGame if mode == "endurance" else SaveGame)
            ok = ok and passed
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
