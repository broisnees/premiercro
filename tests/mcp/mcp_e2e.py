#!/usr/bin/env python3
"""End-to-end test of `a1edit mcp`: spawns the server on a scratch project,
speaks JSON-RPC 2.0 to it over stdio and over localhost HTTP, and checks the
project file the edits leave behind.

    A1EDIT_BIN=build-speech/a1edit python3 tests/mcp/mcp_e2e.py

Needs ffmpeg (for a test clip). Exits 0 when every check passes.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

BIN = os.environ.get("A1EDIT_BIN", "build/a1edit")
failures = 0


def check(ok, what):
    global failures
    print(("  pass  " if ok else "  FAIL  ") + what, flush=True)
    if not ok:
        failures += 1


class Stdio:
    def __init__(self, *args):
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
        self.proc = subprocess.Popen([BIN, "mcp", *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, text=True, env=env)
        self.next_id = 0
        self.notifications = []

    def send(self, message):
        self.proc.stdin.write(json.dumps(message) + "\n")
        self.proc.stdin.flush()

    def request(self, method, params=None, meta=None):
        self.next_id += 1
        message = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        if params is not None:
            message["params"] = params
        if meta:
            message.setdefault("params", {})["_meta"] = meta
        self.send(message)
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("server closed: " + self.proc.stderr.read())
            reply = json.loads(line)
            if "id" in reply and reply["id"] == self.next_id:
                return reply
            self.notifications.append(reply)

    def call(self, name, arguments=None, meta=None):
        reply = self.request("tools/call", {"name": name, "arguments": arguments or {}}, meta)
        return reply.get("result", reply)

    def close(self):
        self.proc.stdin.close()
        return self.proc.wait(timeout=20)


def project_clips(path):
    with open(path) as f:
        doc = json.load(f)
    return sequence_state(doc).get("clips", []), doc


def sequence_state(doc):
    entry = doc["sequences"][0]
    return entry.get("sequence", entry)


def attach(work, project):
    """Attach mode: the window, under Xvfb, serves the same tools on a local
    socket; `a1edit run --attach` and `a1edit mcp --attach` reach it."""
    print("attach")
    name = "a1edit-test-%d" % os.getpid()
    home = os.path.join(work, "home")
    os.makedirs(home, exist_ok=True)
    # The script keeps the window up and says yes to any confirm prompt
    # (answer() before a prompt is forgotten when the prompt opens).
    steps = []
    for _ in range(240):
        steps += [{"eval": "agentBridge.answer(true)"}, {"wait": 500}]
    script = os.path.join(work, "keep.json")
    with open(script, "w") as f:
        json.dump(steps + [{"quit": 0}], f)
    env = dict(os.environ, HOME=home, XDG_STATE_HOME=home + "/state", XDG_CONFIG_HOME=home + "/config",
               XDG_CACHE_HOME=home + "/cache", QT_QPA_PLATFORM="xcb", A1EDIT_SCRIPT=script, A1EDIT_AGENT_SOCKET=name)
    app = subprocess.Popen(["xvfb-run", "-a", "-s", "-screen 0 1920x1200x24", BIN, project], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def run(*args):
        out = subprocess.run([BIN, "run", *args, "--attach", "--socket", name, "--json"], capture_output=True, text=True,
                             timeout=60, env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))
        text = out.stdout.strip() or out.stderr.strip()
        return json.loads(text.splitlines()[-1]) if text else {"ok": False}

    try:
        deadline = time.time() + 150
        ready = False
        while time.time() < deadline and not ready:
            ready = run("project_info").get("ok", False)
            if not ready:
                time.sleep(1)
        check(ready, "the window serves the agent socket")
        if not ready:
            return
        before = run("sequence_get")["result"]
        split = run("clip_split", "--frame", "15")
        check(split.get("ok") and split.get("undo", "").startswith("Agent: "), "a split in the window is one Agent: step")
        after = run("sequence_get")["result"]
        check(len(after["clips"]) > len(before["clips"]), "the window's timeline has the new clips")
        listed = run("commands_list", "--filter", "edit.undo")["result"]
        check(any(c["id"] == "ui:edit.undo" for c in listed), "the menu commands are listed (ui:edit.undo)")
        undo = run("ui_run", "--id", "edit.undo")
        check(undo.get("ok"), "ui_run runs the window's Undo")
        undone = run("sequence_get")["result"]
        check(len(undone["clips"]) == len(before["clips"]), "Undo in the window takes the agent's split back")
        selection = run("command_run", "--id", "timeline.selection")
        check(selection.get("ok"), "properties read as commands (timeline.selection)")
        removed = run("media_remove", "--paths", json.dumps([os.path.join(work, "nothing.mp4")]))
        check(removed.get("ok"), "a destructive tool runs once allowed in the window")
        # The stdio relay speaks MCP to the same window.
        relay = subprocess.Popen([BIN, "mcp", "--attach", "--socket", name], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                 text=True, env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))
        relay.stdin.write(json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}) + "\n")
        relay.stdin.flush()
        tools = json.loads(relay.stdout.readline())["result"]["tools"]
        check(any(t["name"] == "ui_run" for t in tools), "mcp --attach lists the window-only tools")
        relay.stdin.close()
        relay.wait(timeout=10)
    finally:
        app.terminate()
        try:
            app.wait(timeout=10)
        except subprocess.TimeoutExpired:
            app.kill()
        subprocess.run(["pkill", "-f", "A1EDIT_AGENT_SOCKET=" + name], capture_output=True)


def main():
    work = tempfile.mkdtemp(prefix="a1edit-mcp-")
    clip = os.path.join(work, "clip.mp4")
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "color=blue:s=320x180:r=25:d=4",
                    "-f", "lavfi", "-i", "sine=f=440:d=4",
                    "-filter_complex", "[1]volume=enable='between(t,1.5,2.5)':volume=0[a]",
                    "-map", "0:v", "-map", "[a]", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", clip],
                   check=True)
    project = os.path.join(work, "p.a1edit")
    subprocess.run([BIN, "new", project, clip], check=True, capture_output=True,
                   env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))

    print("stdio")
    s = Stdio(project)
    init = s.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "test", "version": "1"}})
    check(init["result"]["protocolVersion"] == "2025-06-18", "initialize agrees on 2025-06-18")
    check("tools" in init["result"]["capabilities"], "initialize declares tools")
    s.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    check(s.request("ping")["result"] == {}, "ping answers")

    tools = s.request("tools/list")["result"]["tools"]
    names = {t["name"]: t for t in tools}
    for name in ["sequence_get", "clip_split", "clip_trim", "clip_move", "effect_add", "effect_setParam", "keyframe_add",
                 "caption_add", "preset_apply", "media_import", "clip_place", "range_delete", "frame_render",
                 "frame_contactSheet", "audio_summary", "transcript_cut", "export_run", "job_start", "commands_list"]:
        check(name in names, "tools/list has " + name)
    split = names.get("clip_split", {})
    check(split.get("inputSchema", {}).get("properties", {}).get("frame", {}).get("type") == "integer",
          "clip_split's schema types frame as integer")
    check("dryRun" in split.get("inputSchema", {}).get("properties", {}), "editing tools take dryRun")
    check(names.get("media_remove", {}).get("annotations", {}).get("destructiveHint") is True, "media_remove is marked destructive")

    seq = json.loads(s.call("sequence_get")["content"][0]["text"])["result"]
    check(len(seq["clips"]) == 2 and seq["fps"] == 25, "sequence_get reads two clips at 25 fps")

    dry = s.call("clip_split", {"frame": 50, "dryRun": True})
    payload = dry["structuredContent"]
    check(payload["dryRun"] and payload["changed"] and len(payload["diff"]) > 0, "a dry run returns a diff")
    check(len(project_clips(project)[0]) == 2, "a dry run leaves the file alone")

    bad = s.call("clip_split", {"frame": "soon"})
    check(bad["isError"] and "number" in bad["content"][0]["text"], "a mistyped argument is an error result")
    unknown = s.request("tools/call", {"name": "no_such_tool", "arguments": {}})
    check(unknown.get("error", {}).get("code") == -32602, "an unknown tool is a protocol error")

    done = s.call("clip_split", {"frame": 50})
    check(not done["isError"] and done["structuredContent"]["undo"].startswith("Agent: "),
          "the split is one undo step named Agent: ...")
    check(len(project_clips(project)[0]) == 4, "the split is saved to the project file")

    trim = s.call("clip_trim", {"clip": 1, "edge": "tail", "delta": -10})
    check(not trim["isError"], "clip_trim trims")
    added = s.call("effect_add", {"clips": [1], "type": "tint"})
    check(not added["isError"], "effect_add adds an effect")
    index = added["structuredContent"]["result"]["added"][0]["index"]
    param, value = "amount", 40
    setp = s.call("effect_setParam", {"clip": 1, "effect": index, "param": param, "value": 70})
    check(not setp["isError"], "effect_setParam sets a value")
    key = s.call("keyframe_add", {"clip": 1, "effect": index, "param": param, "frame": 5, "value": value})
    check(not key["isError"], "keyframe_add sets a key")
    clip1 = json.loads(s.call("clip_get", {"clip": 1})["content"][0]["text"])["result"]
    check("keys" in clip1["effects"][index]["params"][param], "the parameter is animated afterwards")
    cap = s.call("caption_add", {"start": 0, "duration": 25, "text": "Hello"})
    check(not cap["isError"], "caption_add adds a caption")
    marker = s.call("marker_add", {"frame": 12, "name": "Look here"})
    check(not marker["isError"], "marker_add adds a marker")

    frame = s.call("frame_render", {"frame": 10, "width": 160})
    check(any(c["type"] == "image" and c["mimeType"] == "image/png" for c in frame["content"]), "frame_render returns a PNG image")
    sheet = s.call("frame_contactSheet", {"count": 4, "columns": 2, "width": 80}, {"progressToken": "sheet"})
    check(any(c["type"] == "image" for c in sheet["content"]), "frame_contactSheet returns an image")
    progress = [n for n in s.notifications if n.get("method") == "notifications/progress"
                and n["params"]["progressToken"] == "sheet"]
    check(len(progress) > 0, "a long tool sends notifications/progress")

    audio = json.loads(s.call("audio_summary", {"minSeconds": 0.3})["content"][0]["text"])["result"]
    check(audio["integratedLufs"] < 0 and len(audio["silences"]) == 1, "audio_summary finds the one silence")

    job = json.loads(s.call("job_start", {"kind": "silences", "args": {"minSeconds": 0.3}})["content"][0]["text"])["result"]
    check(job["state"] in ("running", "done"), "job_start returns a job at once")
    waited = json.loads(s.call("job_wait", {"id": job["id"]})["content"][0]["text"])["result"]
    check(waited["state"] == "done" and len(waited["result"]["silences"]) == 1, "job_wait returns the job's result")
    kinds = names["job_start"]["inputSchema"]["properties"]["kind"].get("enum", [])
    check(all(k in kinds for k in ["matte", "autozoom", "track"]), "job_start offers matte, autozoom and track")
    bad = s.call("job_start", {"kind": "matte", "args": {"clip": 99999}})
    check(bad["isError"] and "media clip" in bad["content"][0]["text"], "a matte job on no clip says what it needs")

    out = os.path.join(work, "cut.mp4")
    exported = s.call("export_run", {"output": out, "start": 0, "end": 30}, {"progressToken": "export"})
    check(not exported["isError"] and os.path.getsize(out) > 0, "export_run writes the file")
    again = s.call("export_run", {"output": out, "start": 0, "end": 30})
    check(again["isError"], "export_run won't replace a file without overwrite and confirm")

    history = json.loads(s.call("history_list")["content"][0]["text"])["result"]
    check(all(step.startswith("Agent: ") for step in history["steps"]), "every agent request is one Agent: step")
    undo = s.call("edit_undo")
    check(not undo["isError"] and "Agent: Add a marker" in undo["content"][0]["text"], "edit_undo takes back the last request")
    template = json.loads(s.call("sequence_applyTemplate", {"template": "short"})["content"][0]["text"])["result"]
    check(template["template"]["id"] == "short" and template["clips"] >= 1, "sequence_applyTemplate sets the sequence up as a Short")
    shaped = json.loads(s.call("sequence_get")["content"][0]["text"])["result"]
    check(json.dumps(shaped).find("1920") >= 0, "the sequence is 1080 x 1920 after it")
    s.call("edit_undo")

    destroy = s.call("media_remove", {"paths": [clip]})
    check(destroy["isError"] and "confirm" in destroy["content"][0]["text"], "a destructive tool wants confirm: true")

    listed = json.loads(s.call("commands_list", {"filter": "timeline.split"})["content"][0]["text"])["result"]
    check(any(c["id"] == "timeline.splitClip" for c in listed), "the app's own methods are listed (timeline.splitClip)")
    run = s.call("command_run", {"id": "timeline.addMarker", "args": {"frame": 40}})
    check(not run["isError"], "command_run runs a reflected method")
    check(s.close() == 0, "the server exits when stdin closes")

    clips, doc = project_clips(project)
    state = sequence_state(doc)
    check(len(clips) == 4, "the file has the split clips")
    check(any(c.get("text") == "Hello" for c in state.get("captions", [])), "the file has the caption")
    check(any(m.get("frame") == 40 for m in state.get("markers", [])), "the file has the reflected marker")
    check(not any(m.get("name") == "Look here" for m in state.get("markers", [])), "the undone marker is gone from the file")

    print("read-only")
    r = Stdio(project, "--read-only")
    r.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "t", "version": "1"}})
    ro_tools = {t["name"] for t in r.request("tools/list")["result"]["tools"]}
    check("clip_split" not in ro_tools and "sequence_get" in ro_tools, "read-only lists only reading tools")
    blocked = r.call("clip_split", {"frame": 10})
    check(blocked["isError"] and "read-only" in blocked["content"][0]["text"], "read-only refuses edits")
    r.close()

    print("http")
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    server = subprocess.Popen([BIN, "mcp", project, "--http", str(port), "--token", "secret"], stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, env=env)
    url = "http://127.0.0.1:%d/mcp" % port

    def post(body, token="secret", session=None, accept="application/json, text/event-stream"):
        headers = {"Content-Type": "application/json", "Accept": accept}
        if token:
            headers["Authorization"] = "Bearer " + token
        if session:
            headers["Mcp-Session-Id"] = session
        req = urllib.request.Request(url, data=json.dumps(body).encode(), headers=headers, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=30) as res:
                return res.status, res.headers, res.read().decode()
        except urllib.error.HTTPError as e:
            return e.code, e.headers, e.read().decode()

    for _ in range(100):
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                break
        except OSError:
            time.sleep(0.1)
    status, _, _ = post({"jsonrpc": "2.0", "id": 1, "method": "ping"}, token="wrong")
    check(status == 401, "HTTP without the token is refused")
    status, headers, body = post({"jsonrpc": "2.0", "id": 1, "method": "initialize",
                                  "params": {"protocolVersion": "2025-06-18", "capabilities": {},
                                             "clientInfo": {"name": "t", "version": "1"}}})
    session = headers.get("Mcp-Session-Id")
    check(status == 200 and json.loads(body)["result"]["serverInfo"]["name"] == "a1edit" and session, "HTTP initialize gives a session")
    status, _, _ = post({"jsonrpc": "2.0", "method": "notifications/initialized"}, session=session)
    check(status == 202, "HTTP notifications are accepted with 202")
    status, _, body = post({"jsonrpc": "2.0", "id": 2, "method": "tools/call",
                            "params": {"name": "clip_split", "arguments": {"frame": 30}}}, session=session)
    check(status == 200 and not json.loads(body)["result"]["isError"], "HTTP tools/call edits")
    status, headers, body = post({"jsonrpc": "2.0", "id": 3, "method": "tools/call",
                                  "params": {"name": "audio_summary", "arguments": {}, "_meta": {"progressToken": 7}}},
                                 session=session)
    events = [json.loads(line[6:]) for line in body.splitlines() if line.startswith("data: ")]
    check("text/event-stream" in headers.get("Content-Type", "") and any(e.get("id") == 3 for e in events),
          "HTTP streams progress and the result as server-sent events")
    server.terminate()
    server.wait(timeout=10)
    check(len(project_clips(project)[0]) == 6, "the HTTP split is saved too")

    if shutil.which("xvfb-run") and os.environ.get("A1EDIT_MCP_ATTACH", "1") != "0":
        attach(work, project)

    shutil.rmtree(work, ignore_errors=True)
    print("mcp: " + ("FAILED (%d)" % failures if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
