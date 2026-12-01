#!/usr/bin/env python3
# frank-xcom — play a scripted game on the board, with nobody at it.
#
#   tools/play.py tools/scripts/geoscape.txt [--board PGA] [--out DIR]
#
# The board is driven over its console (the debug probe's UART); frames come
# from the HDMI capture stick. Each run writes OUT (default
# build/play/<script>-<time>/): log.txt (the whole console), the snapshots,
# summary.md (the FPS table, the snapshots, the result). Exit 1 on a failure:
# a step that timed out, an "expect" that did not match, a panic or a reboot.
#
# Script lines (# starts a comment):
#   include FILE              FILE's steps here (relative to this script)
#   boot [manual]             ~RST~, through the welcome screen and the game selection
#                             (Enter, Enter: the last game); manual: stop at the welcome
#   reset                     ~RST~, nothing pressed (Start at boot starts the game)
#   restarted KEY...          KEYs pressed, then the board restarts by itself (Quit to
#                             games): left at the welcome screen
#   loop N ... endloop        the steps between, N times (loops nest)
#   waitstate SECS NAME       until the top screen (~C state~) is NAME
#   settle STATE SECS         Escape until STATE is on top (the game's popups:
#                             a sub detected, research done, ...)
#   awaitstate SECS TARGET [KEEP...]  let the game run until TARGET is on top;
#                             the KEEP screens are waited out, any other
#                             popup is answered with Escape
#   awaitwhere SECS REGEX     let the geoscape or the battlescape run (popups
#                             answered with Escape) until ~C where~ matches REGEX
#   wait SECS                 let the game run
#   run SECS                  likewise, every popup answered with Escape
#   click X Y [r]             the 320x200 screen's coordinates; r: right button
#   key NAME [down|up|tap]    SDL 1.2 key names: return, escape, up, f1, a, ...
#   type TEXT                 typed key by key
#   mouse X Y                 move the pointer
#   cmd TEXT                  any console command (~C TEXT~), its answer logged
#   expect REGEX              the last answer must match
#   snap NAME                 an HDMI frame -> OUT/NAME.png
#   fps SECS LABEL            frames shown in SECS and the game's work per frame,
#                             a row of the summary under LABEL
#   fpsstart SECS LABEL       the same, but the script goes on (keys meanwhile);
#   fpswait                   ... until its answer
#   profstart SECS LABEL, profwait   likewise for prof
#   prof SECS LABEL           core 0's PC sampled for SECS (frank-sdk's "prof"):
#                             OUT/prof-LABEL.txt, the functions by share
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
import datetime
import pathlib
import re
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "frank-sdk" / "mcp"))
sys.path.insert(0, str(ROOT / "tools"))
import serial  # noqa: E402
from frank_mcp.bench import board_cfg, grab_frame, uart_port  # noqa: E402


class Fail(Exception):
    pass


class Console:
    """the board's console: one reader thread, every line logged"""

    def __init__(self, port, log):
        self.s = serial.Serial(port, 115200, timeout=0.1)
        self.log = log
        self.lines = []
        self.lock = threading.Lock()
        self.alive = True
        self.reboots = 0
        self.expect_reboot = False
        self.panic = None
        self.t = threading.Thread(target=self._read, daemon=True)
        self.t.start()

    def _read(self):
        buf = b""
        while self.alive:
            try:
                buf += self.s.read(4096)
            except serial.SerialException:
                time.sleep(0.5)
                continue
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.replace(b"\0", b"").decode("utf-8", "replace").rstrip("\r")
                stamp = time.strftime("%H:%M:%S")
                self.log.write(f"{stamp} {line}\n")
                self.log.flush()
                with self.lock:
                    self.lines.append(line)
                    if line.startswith("==== frank-xcom"):
                        self.reboots += 1
                        if not self.expect_reboot and self.panic is None:
                            self.panic = "the board rebooted"
                    if "PANIC" in line or line.startswith("FATAL"):
                        self.panic = line

    def mark(self):
        with self.lock:
            return len(self.lines)

    def since(self, mark):
        with self.lock:
            return self.lines[mark:]

    def send(self, text):
        self.s.write(text.encode())
        self.s.flush()

    def wait_for(self, regex, secs, mark=None):
        """the first line after `mark` matching regex, or Fail"""
        rx = re.compile(regex)
        mark = self.mark() if mark is None else mark
        end = time.time() + secs
        while time.time() < end:
            for line in self.since(mark):
                if rx.search(line):
                    return line
            if self.panic:
                raise Fail(f"{self.panic} (waiting for /{regex}/)")
            time.sleep(0.05)
        raise Fail(f"no /{regex}/ in {secs} s")

    def command(self, cmd, secs=10):
        """~C cmd~ and its answer, the lines up to "OK name" """
        name = cmd.split()[0]
        mark = self.mark()
        self.send(f"~C {cmd}~")
        self.wait_for(rf"^OK {re.escape(name)}\b|^\? ", secs, mark)
        out = self.since(mark)
        if any(line.startswith("? ") or line.startswith("ERR") for line in out):
            raise Fail(f"the board does not know: {cmd}")
        return out

    def close(self):
        self.alive = False
        self.t.join(1)
        self.s.close()


def top_state(con):
    try:
        answer = con.command("state")
    except Fail:
        if con.panic:
            raise
        return "(busy)"   # loading: the console answers later
    for line in answer:
        if line.startswith("STATE"):
            names = line.split()[1:]
            return names[-1] if names else ""
    return ""


def run(script, con, out, results):
    steps = []
    for n, raw in enumerate(script.read_text().splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if line:
            steps.append((n, line))
    run_steps(steps, script, con, out, results)


def run_steps(steps, script, con, out, results):
    last = []
    k = 0
    while k < len(steps):
        n, line = steps[k]
        k += 1
        op, _, arg = line.partition(" ")
        arg = arg.strip()
        print(f"[{n}] {line}", flush=True)
        if op == "loop":
            depth, body = 1, []
            while k < len(steps):
                sn, sl = steps[k]
                k += 1
                w = sl.split()[0]
                depth += 1 if w == "loop" else -1 if w == "endloop" else 0
                if depth == 0:
                    break
                body.append((sn, sl))
            for i in range(int(arg)):
                print(f"    loop {i + 1}/{arg}", flush=True)
                run_steps(body, script, con, out, results)
            continue
        if op == "include":
            run(script.parent / arg, con, out, results)
            continue
        if op == "boot":
            con.expect_reboot = True
            mark = con.mark()
            con.send("~RST~")
            con.wait_for(r"^==== frank-xcom", 20, mark)
            # the welcome screen and the game selection (the last game preselected): Enter,
            # Enter; "boot manual": left at the welcome screen, for the script to go on
            con.wait_for(r"^XUI welcome", 60, mark)
            if arg == "manual":
                con.expect_reboot = False
                time.sleep(1)
                continue
            con.command("key return")
            con.wait_for(r"^XUI select", 20, mark)
            con.command("key return")
            con.wait_for(r"OpenXcom started successfully", 240, mark)
            con.expect_reboot = False
            time.sleep(2)
        elif op == "reset":
            # ~RST~ and nothing pressed: Start at boot must bring the game up by itself
            con.expect_reboot = True
            mark = con.mark()
            con.send("~RST~")
            con.wait_for(r"^==== frank-xcom", 20, mark)
            con.wait_for(r"^XUI start", 30, mark)
            con.wait_for(r"OpenXcom started successfully", 240, mark)
            con.expect_reboot = False
            time.sleep(2)
        elif op == "restarted":
            # the board restarts by itself now (the settings' Quit to games): its banner,
            # then left at the welcome screen as "boot manual" leaves it
            con.expect_reboot = True
            mark = con.mark()
            for name in arg.split():
                con.command(f"key {name}")
            con.wait_for(r"^==== frank-xcom", 40, mark)
            con.wait_for(r"^XUI welcome", 60, mark)
            con.expect_reboot = False
            time.sleep(1)
        elif op == "waitstate":
            secs, name = arg.split(None, 1)
            end = time.time() + float(secs)
            while True:
                top = top_state(con)
                if top == name:
                    break
                if time.time() > end:
                    raise Fail(f"line {n}: the screen is {top}, not {name}")
                time.sleep(1)
        elif op == "settle":
            name, secs = arg.split()
            end = time.time() + float(secs)
            while (top := top_state(con)) != name:
                if time.time() > end:
                    raise Fail(f"line {n}: still {top}, not {name}")
                print(f"    {top}: escape")
                con.command("key escape")
                time.sleep(1.5)
        elif op == "awaitstate":
            secs, target, *keep = arg.split()
            end = time.time() + float(secs)
            while (top := top_state(con)) != target:
                if time.time() > end:
                    raise Fail(f"line {n}: no {target} in {secs} s (now {top})")
                if top not in keep and top != "(busy)":
                    print(f"    {top}: escape")
                    con.command("key escape")
                time.sleep(1.5)
        elif op == "awaitwhere":
            secs, rx = arg.split(None, 1)
            end = time.time() + float(secs)
            while True:
                top = top_state(con)
                if top not in ("GeoscapeState", "BattlescapeState", "(busy)"):
                    print(f"    {top}: escape")
                    con.command("key escape")
                    time.sleep(1.5)
                    continue
                where = next((l for l in con.command("where") if l.startswith("WHERE")), "")
                if re.search(rx, where):
                    print("    " + where)
                    break
                if time.time() > end:
                    raise Fail(f"line {n}: no /{rx}/ in {secs} s ({where})")
                time.sleep(1)
        elif op == "run":
            # the game left running for SECS, every popup answered with Escape
            end = time.time() + float(arg)
            while time.time() < end:
                if con.panic:
                    raise Fail(con.panic)
                top = top_state(con)
                if top not in ("GeoscapeState", "BattlescapeState", "(busy)"):
                    print(f"    {top}: escape")
                    con.command("key escape")
                time.sleep(0.7)
        elif op == "wait":
            end = time.time() + float(arg)
            while time.time() < end:
                if con.panic:
                    raise Fail(con.panic)
                time.sleep(0.2)
        elif op in ("click", "key", "type", "mouse"):
            last = con.command(f"{op} {arg}")
            time.sleep(0.4 if op != "type" else 0.1 * len(arg) + 0.3)
        elif op == "cmd":
            last = con.command(arg, 60)
            for l in last:
                print("    " + l)
        elif op == "expect":
            if not any(re.search(arg, l) for l in last):
                raise Fail(f"line {n}: no /{arg}/ in the last answer")
        elif op == "snap":
            path = out / f"{arg}.png"
            grab_frame(str(path))
            results["snaps"].append(arg)
        elif op == "fpsstart":
            # as fps, but the script goes on meanwhile (keys while measuring); fpswait takes the answer
            secs, _, label = arg.partition(" ")
            results["pending_fps"] = (con.mark(), float(secs), label or f"line {n}")
            con.command(f"fps {secs}")
        elif op in ("fps", "fpswait"):
            if op == "fps":
                secs, _, label = arg.partition(" ")
                mark = con.mark()
                con.command(f"fps {secs}")   # answers when the time is up
            else:
                mark, secs, label = results.pop("pending_fps")
            row = con.wait_for(r"^FPS ", float(secs) + 15, mark)
            m = re.match(r"FPS ([\d.]+) frames (\d+) in (\d+) ms, work (\d+) us/frame \((\d+)% busy, "
                         r"could do ([\d.]+)\), worst (\d+) us", row)
            if not m:
                raise Fail(f"line {n}: no FPS answer")
            results["fps"].append((label or f"line {n}", top_state(con)) + m.groups())
            print("    " + row)
        elif op in ("prof", "profstart", "profwait"):
            if op == "profwait":
                mark, secs, label = results.pop("pending_prof")
            else:
                secs, _, label = arg.partition(" ")
                label = re.sub(r"\W+", "_", label or f"line{n}")
                us = max(100, int(float(secs) * 1e6 / 4096))   # 4096 samples over SECS
                mark = con.mark()
                con.command(f"prof {us}")
                if op == "profstart":   # the script goes on meanwhile; profwait takes the samples
                    results["pending_prof"] = (mark, secs, label)
                    continue
            con.wait_for(r"^PROF END", float(secs) + 60, mark)
            import prof
            text = prof.table(con.since(mark), str(ROOT / "build-m2" / "m2_frank-xcom.elf"), 30)
            (out / f"prof-{label}.txt").write_text(text)
            results["profs"].append(label)
            print("    " + "\n    ".join(text.splitlines()[:12]))
        else:
            raise Fail(f"line {n}: unknown step {op}")
        if con.panic:
            raise Fail(con.panic)


def summary(out, script, results, error):
    s = [f"# {script.name}: {'FAILED' if error else 'passed'}", ""]
    s.append(f"{datetime.datetime.now():%Y-%m-%d %H:%M}, board {results['board']}")
    if error:
        s += ["", f"**{error}**"]
    if results["fps"]:
        s += ["", "| scene | screen | fps | work/frame | busy | could do | worst frame |",
              "|---|---|---|---|---|---|---|"]
        for label, state, fps, frames, ms, work, busy, could, worst in results["fps"]:
            s.append(f"| {label} | {state} | {fps} | {int(work) / 1000:.1f} ms | {busy}% | {could} | "
                     f"{int(worst) / 1000:.1f} ms |")
    if results["profs"]:
        s += ["", "Profiles: " + ", ".join(f"[{n}](prof-{n}.txt)" for n in results["profs"])]
    if results["snaps"]:
        s += ["", "Snapshots: " + ", ".join(f"[{n}]({n}.png)" for n in results["snaps"])]
    (out / "summary.md").write_text("\n".join(s) + "\n")
    print("\n".join(s))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("script", type=pathlib.Path)
    ap.add_argument("--board", default="PGA", help="the bench name in ~/.config/frank/bench.yaml")
    ap.add_argument("--out", type=pathlib.Path)
    a = ap.parse_args()
    out = a.out or ROOT / "build" / "play" / f"{a.script.stem}-{datetime.datetime.now():%Y%m%d-%H%M%S}"
    out.mkdir(parents=True, exist_ok=True)
    port = uart_port(board_cfg(a.board))
    if not port:
        sys.exit(f"{a.board}: no probe UART")
    results = {"fps": [], "snaps": [], "profs": [], "board": a.board}
    error = None
    with open(out / "log.txt", "w") as log:
        con = Console(port, log)
        try:
            run(a.script, con, out, results)
        except Fail as e:
            error = str(e)
        except KeyboardInterrupt:
            error = "interrupted"
        finally:
            con.close()
    summary(out, a.script, results, error)
    print(f"\n{out}")
    sys.exit(1 if error else 0)


if __name__ == "__main__":
    main()
