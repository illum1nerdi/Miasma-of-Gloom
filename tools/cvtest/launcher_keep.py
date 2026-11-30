"""The launcher kept open beside the game it started, through a second Play: neither undoes what the other saved.

usage: python -I tools/cvtest/launcher_keep.py <release .zip or .tar.xz, or a build folder> <USA disc> [--keep]

The release is installed as launcher_test.py installs it (outside this repository, in TEMP or /tmp), with the USA disc
in its assets and a build folder's game code staged, so the game plays at once (a package's first start builds
the game code first, and Start is pressed on its window). The settings file has Keep the
launcher open on, a key no release knows (future_setting) and a comment. ONE launcher, driven as launcher_test.py
drives it (its own clicks, behind the other windows), and the games it starts driven turn by turn through
CV_PAD_LIVE (the launcher's environment, which the game it starts inherits) as cvtest drives a game:
  - Play: the game starts. In its settings menu (F10) the FPS counter is turned on (Game) and Attack's first key is
    changed from J to P (Controls): the file says fps_counter = true and key_x = [80, 1] at once
  - then the launcher, still open with the file as it was when it read it, changes another setting (Lament of
    Innocence save, its Game page): the file has the launcher's change and the game's both (the launcher used to
    write its whole snapshot back: fps_counter false again, key_x taken out)
  - the game's settings menu then changes another (the pause on focus loss): the launcher's change stays (the game
    writes only what it changed)
  - the game closed; Play again in the SAME launcher (which saves before it starts the game): the file still has
    fps_counter = true, key_x = [80, 1], the launcher's change, the game's last change and future_setting; the second
    game plays with P on Attack (its log); a picture of the launcher's Game page then (launcher-shows.png)
The report is in out/test/launcher-keep-<time>; the install is deleted after a run that passed, unless --keep.
"""
import os
import shutil
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # beside this (python -I leaves it off)
import cvtest  # noqa: E402
import launcher_test as lt  # noqa: E402


class Live:
    """the game the launcher started, driven turn by turn (keyboard.cpp's CV_PAD_LIVE) as cvtest.Game.play drives one"""

    def __init__(self, folder):
        self.dir, self.n = folder, 0

    def restart(self):  # a new game reads its commands from 1 again: the last one's files gone
        for f in self.dir.iterdir():
            f.unlink()
        self.n = 0

    def play(self, entries, alive, timeout=60, tick=None):
        self.n += 1
        tmp = self.dir / "cmd.tmp"
        tmp.write_text("\n".join(e.strip() for e in entries.split(",") if e.strip()) + "\n")
        os.replace(tmp, self.dir / f"cmd-{self.n}.txt")
        done = self.dir / f"done-{self.n}.txt"
        end = time.time() + cvtest.command_ms(entries) / 1000 + timeout
        while not done.exists():
            if tick:
                tick()
            if not alive():
                return "the game exited"
            if time.time() > end:
                return f"command {self.n} ({entries}) did not finish in time"
            time.sleep(0.05)
        return None


def game_pid(la):
    for pid, name in lt.family_names(la.proc.pid).items():
        if name in (lt.USA + lt.EXE, lt.EU + lt.EXE) and pid != la.proc.pid:
            return pid
    return None


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        print(__doc__)
        return 2
    release, usa = (Path(a).resolve() for a in args)
    lt.DISCS.update({lt.USA: usa.name})
    out = cvtest.REPO / "out" / "test" / f"launcher-keep-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    installed = lt.setup(release, "launcher-keep", built_code=True)
    if not installed:
        return 2
    root, pkg, env, link = installed
    link(usa)
    results = []
    lt.set_settings(pkg, display_mode="windowed", width=960, height=540, launcher_keep_open=True,
                    pause_on_focus_loss=True, fps_counter=False, lament_save=False, future_setting="kept")
    path = pkg / "castlevania.toml"
    path.write_text("# a player's note\n" + path.read_text(encoding="utf-8"), encoding="utf-8")
    live = Live(pkg / "live")
    live.dir.mkdir()
    menu_state = pkg / "menu-state.json"
    more = {"CV_PAD_LIVE": str(live.dir), "CV_MENU_STATE": str(menu_state), "XBE_NO_PADS": "1", "CV_NO_OPEN": "1"}
    s = lt.settings
    la = lt.Launcher(pkg, env, out, more_env=more)
    try:
        # 1. Play, and the game's settings menu: the FPS counter on, Attack's first key P
        errors = []
        if not la.click("play"):
            errors.append("Play could not be clicked")
        pid = lt.wait(lambda: game_pid(la), 900, poll=1)  # a first start prepares the shaders first: minutes
        alive = lambda: pid in lt.family_names(la.proc.pid)  # noqa: E731
        steps = ["0f:l3+r3:5f,20f:wait:20f", "0:click=tab.Game,0f:wait:10f", "0:click=fpsc,0f:wait:10f",
                 "0:click=tab.Controls,0f:wait:10f", "0:click=key.x.0,0f:wait:10f", "0:menukey=80,0f:wait:10f"]
        pressed = [0.0]

        def start():
            # a package's first start builds the game code behind a window of its own: Start, once it is ready
            # (the game's own windows only: on Linux the build window is known by its small size alone)
            if time.time() - pressed[0] < 1:
                return
            pressed[0] = time.time()
            for p, name in lt.family_names(la.proc.pid).items():
                for h in cvtest.windows(p) if name in (lt.USA + lt.EXE, lt.EU + lt.EXE) else []:
                    if cvtest.window_class(h).endswith("GameCode"):
                        cvtest.press_enter(h)

        for e in steps if pid else []:
            # a package's first start builds the game code first: minutes
            err = live.play(e, alive, timeout=900 if live.n == 0 else 30, tick=start if live.n == 0 else None)
            if err:
                errors.append(err)
                break
        if not pid:
            errors.append("Play started no game")
        elif not lt.wait(lambda: s(pkg).get("fps_counter") is True and s(pkg).get("key_x") == [80, 1], 10):
            errors.append(f"the game's settings menu did not save: fps_counter {s(pkg).get('fps_counter')!r}, key_x "
                          f"{s(pkg).get('key_x')!r}")
        results.append(lt.result("Play; in the game's settings menu the FPS counter on and Attack's key P, saved", errors))

        # 2. the launcher, open all along, changes another setting: the game's two stay
        errors = []
        if not (la.click("page.5") and lt.wait(lambda: la.read().get("page") == 5, 4)):
            errors.append("the launcher's Game page did not open")
        elif not la.set_by_click("lament", lambda: s(pkg).get("lament_save") is True):
            errors.append(f"the launcher's Lament of Innocence save was not saved: {s(pkg).get('lament_save')!r}")
        now = s(pkg)
        if now.get("fps_counter") is not True or now.get("key_x") != [80, 1]:
            errors.append(f"the launcher's save undid the game's: fps_counter {now.get('fps_counter')!r}, key_x "
                          f"{now.get('key_x')!r}")
        if now.get("future_setting") != "kept":
            errors.append(f"future_setting is {now.get('future_setting')!r}")
        la.shot("launcher-after-game")
        results.append(lt.result("the launcher kept open changes another setting: the game's changes stay", errors))

        # 3. the game's settings menu changes another: the launcher's stays
        errors = []
        for e in ["0:click=tab.Game,0f:wait:10f", "0:click=pause,0f:wait:10f"] if pid else []:
            err = live.play(e, alive)
            if err:
                errors.append(err)
                break
        if not lt.wait(lambda: s(pkg).get("pause_on_focus_loss") is False, 10):
            errors.append(f"the game did not save the pause: {s(pkg).get('pause_on_focus_loss')!r}")
        if s(pkg).get("lament_save") is not True:
            errors.append(f"the game's save undid the launcher's: lament_save {s(pkg).get('lament_save')!r}")
        results.append(lt.result("the game's settings menu changes another: the launcher's change stays", errors))

        # 4. the game closed, Play again in the same launcher
        errors = []
        if pid:
            lt.end_family(pid)
            lt.wait(lambda: not alive(), 15)
        live.restart()
        shutil.rmtree(pkg / "logs", ignore_errors=True)
        if not (la.click("page.0") and lt.wait(lambda: la.read().get("page") == 0, 4)):
            errors.append("the launcher's home page did not open")
        elif not la.click("play"):
            errors.append("the second Play could not be clicked")
        pid = lt.wait(lambda: game_pid(la), 120, poll=0.5)
        if not pid:
            errors.append("the second Play started no game")
        else:
            live.play("0f:wait:30f", lambda: pid in lt.family_names(la.proc.pid), timeout=120)
        now = s(pkg)
        want = {"fps_counter": True, "key_x": [80, 1], "lament_save": True, "pause_on_focus_loss": False,
                "future_setting": "kept", "launcher_keep_open": True}
        for k, v in want.items():
            if now.get(k) != v:
                errors.append(f"after the second Play {k} is {now.get(k)!r}, not {v!r}")
        if pid and not lt.wait(lambda: "keyboard: key_x = 80, 1" in lt.log_text(pkg), 20):
            errors.append("the second game's log has no key_x = 80, 1: it plays without P on Attack")
        if (pkg / "castlevania.toml.new").exists():
            errors.append("castlevania.toml.new was left beside the file")
        results.append(lt.result("the game closed, Play again in the same launcher: the file keeps both programs' "
                                 "changes and the unknown key, the second game plays with P", errors))
        # the launcher shows the file's FPS counter: its Game page's toggle, from the save it made on Play
        if pid:
            lt.end_family(pid)
        errors = []
        if not (la.click("page.5") and lt.wait(lambda: la.read().get("page") == 5, 4)):
            errors.append("the launcher's Game page did not open again")
        la.shot("launcher-shows")
        results.append(lt.result("the launcher's Game page after the second Play (launcher-shows.png)", errors))
    finally:
        la.close()
    failed = any(not r["ok"] for r in results)
    cvtest.report(out, "launcher-keep", results, failed)
    for r in results:
        print(f"{'ok  ' if r['ok'] else 'FAIL'} {r['label']}" + "".join(f"\n       {e}" for e in r["errors"]))
    print(f"{'FAILED' if failed else 'passed'}: {out / 'report.md'}")
    if not failed and "--keep" not in sys.argv:
        shutil.rmtree(root, ignore_errors=True)
    else:
        print(f"kept: {pkg}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
