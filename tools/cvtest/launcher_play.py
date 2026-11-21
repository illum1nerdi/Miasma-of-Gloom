"""A fan translation chosen in the launcher, then Play: the game it starts plays with it.

usage: python -I tools/cvtest/launcher_play.py <release .zip or .tar.xz, or a build folder> <USA disc> <mods folder>
       [--keep]

The release is installed as launcher_test.py installs it (outside this repository, in TEMP or /tmp), with the USA disc
in its assets and the mods folder's packs in mods beside the game (as a player unpacks a pack there; no CV_MODS). A
build folder's game code goes in too, so the game plays past its first start; a package's first start builds it, Start
pressed. The launcher in Russian (its own language, launcher_language, no game's), then, driven as launcher_test.py
drives it (its own clicks, behind the other windows, never the real mouse or keyboard):
  - Game page: the Translation list opened and the pack chosen (translation = "PTBR-PS2" saved, the launcher's
    language still Russian, the game's language English, 1)
  - Home page: Play. The game it starts (Castlevania, the USA disc's own executable, no handover) reads the settings
    file the launcher wrote and the pack from mods: its log says the pack was opened with its catalog's texts, its
    string table is the English one and so translated, the title's pictures read from the pack (data\\titleue.dar),
    and its telemetry (CV_TELEMETRY, every 30 frames) says the translation is active on an English table. The game
    window's picture is kept (game.png). The launcher's Russian is no game locale: the settings file keeps
    launcher_language "ru", the game's own settings say game_language 1 (English), its texts are the pack's.
The report is in out/test/launcher-play-<time>; the install is deleted after a run that passed, unless --keep.
"""
import json
import shutil
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # beside this (python -I leaves it off)
import cvtest  # noqa: E402
import install  # noqa: E402
import launcher_test as lt  # noqa: E402

PACK = "PTBR-PS2"


def telemetry(path):
    """the telemetry's states so far"""
    out = []
    try:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    except OSError:
        pass
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 3:
        print(__doc__)
        return 2
    release, usa, mods = (Path(a).resolve() for a in args)
    lt.DISCS.update({lt.USA: usa.name})
    out = cvtest.REPO / "out" / "test" / f"launcher-play-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    installed = lt.setup(release, "launcher-play")
    if not installed:
        return 2
    root, pkg, env, link = installed
    if release.is_dir():  # a build's game code: no first start builds it
        for code in ("Castlevania", "CastlevaniaEU"):
            f = release / (code + cvtest.CODE)
            if f.is_file():
                shutil.copy2(f, pkg / f.name)
    link(usa)
    install.put_mods(mods, pkg)
    results = []

    # the launcher in Russian, kept open by Play (the game its child); the game in a window behind the others, playing
    # there (pause_on_focus_loss off, the player's own setting: a game started by Play is no scripted run, and would
    # stop at its first pad read until it had the focus)
    lt.set_settings(pkg, display_mode="windowed", width=960, height=540, launcher_keep_open=True,
                    launcher_language="ru", translation="", pause_on_focus_loss=False)
    errors = []
    la = lt.Launcher(pkg, env, out, ["--page", "game"])
    if not la.click_until("translation", lambda: la.control("translation.1", timeout=1)):
        errors.append(f"the Translation list did not open with {PACK} in it")
    elif not la.set_by_click("translation.1", lambda: lt.settings(pkg).get("translation") == PACK):
        errors.append(f"translation.1: translation is {lt.settings(pkg).get('translation')!r}, not {PACK!r}")
    la.shot("chosen")
    la.close()
    s = lt.settings(pkg)
    if s.get("launcher_language") != "ru":
        errors.append(f"launcher_language is {s.get('launcher_language')!r}, not 'ru'")
    if s.get("game_language", 1) != 1:  # the game's own language (English), as the launcher saves it unchosen
        errors.append(f"game_language is {s.get('game_language')!r}, not 1 (English)")
    results.append(lt.result(f"Game page in Russian: {PACK} chosen and saved, the launcher's language and the game's "
                             "kept (chosen.png)", errors))

    # Play: the game started by the launcher, with its telemetry
    errors = []
    tele = pkg / "telemetry.jsonl"
    shutil.rmtree(pkg / "logs", ignore_errors=True)
    la = lt.Launcher(pkg, env, out, more_env={"CV_TELEMETRY": str(tele), "CV_TELEMETRY_EVERY": "30",
                                              "CV_NO_OPEN": "1"})
    try:
        if not la.click("play"):
            errors.append("Play could not be clicked")
        names = lt.wait(lambda: (set(lt.family_names(la.proc.pid).values()) & {lt.USA + lt.EXE, lt.EU + lt.EXE}) or None,
                        20) or set()

        def started():
            # a package's first start builds the game code behind a window of its own: Start, once it is ready
            if not lt.LINUX:
                for p in lt.family_names(la.proc.pid):
                    for h in cvtest.windows(p):
                        if cvtest.window_class(h).endswith("GameCode"):
                            cvtest.press_enter(h)
            # up once its title's menu is (telemetry ui), whatever it plays with
            return any((st.get("ui") or {}).get("screen") == "title" for st in telemetry(tele))

        # a package's first start builds the game code first: minutes
        titled = lt.wait(started, 900, poll=1)
        if not titled:  # a stall: what the game showed last, never taken for a game that played
            last = telemetry(tele)[-1:]
            errors.append(f"the game's title did not come within 900 s (last ui: {last[0].get('ui') if last else None!r})")
        time.sleep(2)  # the title's menu drawn a moment
        log, states = lt.log_text(pkg), telemetry(tele)
        game_win = None
        for p in lt.family_names(la.proc.pid):
            for h in cvtest.windows(p):
                if cvtest.window_class(h) in ("game", "Castlevania"):
                    game_win = h
        if game_win and not lt.LINUX:
            time.sleep(2)
            img = cvtest.capture(game_win)
            if img:
                cvtest.write_png(out / "game.png", *img)
        if not lt.LINUX and not (out / "game.png").is_file():  # the picture this test promises
            errors.append("no picture of the game window (game.png)")
    finally:  # the launcher and the game it started end, whatever happened (an exception too)
        la.close()
    lines = [l.split("] ", 1)[-1] for l in log.splitlines()]
    if names != {lt.USA + lt.EXE}:
        errors.append(f"Play started {sorted(names) or 'nothing'}")
    if not lt.plays_disc(log, lt.USA):
        errors.append("the game's log has no USA disc played")
    if any("handed to" in l for l in lines):
        errors.append("the game was handed to another executable")
    opened = [l for l in lines if l.startswith(f"translation: {PACK}, ")]
    if not opened or opened[-1].endswith(", 0 texts") or "files in place" not in opened[-1]:
        errors.append(f"the pack was not opened with its texts: {opened[-1:] or [l for l in lines if l.startswith('translation: ')][:2]}")
    if not any(l.startswith("translation: the string table at ") and l.endswith("English: translated") for l in lines):
        errors.append("no English string table translated")
    if "translation: data\\titleue.dar from the pack" not in lines:
        errors.append("the title's pictures were not read from the pack")
    active = [st for st in states if st.get("translation", {}).get("active")]
    if not active:
        errors.append(f"the telemetry never had the translation active ({len(states)} states)")
    elif not active[-1]["translation"].get("english"):
        errors.append("the translation active on a table that is not the English one")
    if not any(l.strip() == f"translation = '{PACK}'" for l in lines):
        errors.append(f"the game's settings do not say translation = '{PACK}'")
    # the launcher's Russian is its own: the settings file the game read keeps it, the game's language is English
    if lt.settings(pkg).get("launcher_language") != "ru":
        errors.append(f"launcher_language is {lt.settings(pkg).get('launcher_language')!r} after Play, not 'ru'")
    if not any(l.strip() == "game_language = 1" for l in lines):
        errors.append("the game's settings do not say game_language = 1")
    results.append(lt.result(f"Play: Castlevania plays the USA disc with {PACK} from mods, its catalog's texts on the "
                             "English table, the title's pictures from the pack (game.png)", errors))

    failed = any(not r["ok"] for r in results)
    cvtest.report(out, "launcher-play", results, failed)
    for r in results:
        print(f"{'ok  ' if r['ok'] else 'FAIL'} {r['label']}" + "".join(f"\n       {e}" for e in r["errors"]))
    print(f"{'FAILED' if failed else 'passed'}: {out / 'report.md'}")
    if not failed and "--keep" not in sys.argv:
        shutil.rmtree(root, ignore_errors=True)  # the links go, the player's disc and pack stay
    else:
        print(f"kept: {pkg}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
