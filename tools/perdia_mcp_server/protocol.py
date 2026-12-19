"""perdia_mcp_server/protocol.py: the Model Context Protocol over stdio, as much of it as a tool server needs.

Checked against the specification at modelcontextprotocol.io on 2026-12-19 (revision 2026-07-28 and the
legacy revision 2025-11-25). The server is DUAL-ERA ("Versioning and Compatibility"):

  LEGACY (2025-11-25, 2025-06-18, 2025-03-26, 2024-11-05): the client opens with "initialize"; the answer
    names the client's version when it is one of those, else 2025-11-25, with the capabilities
    {"tools": {}}, serverInfo and instructions. "notifications/initialized" is taken and needs nothing.
    Later requests without a version in their _meta are served under the version agreed.
  MODERN (2026-07-28): no handshake; every request carries in params._meta
    "io.modelcontextprotocol/protocolVersion" and "io.modelcontextprotocol/clientCapabilities" (a request
    missing either is refused, -32602), and every result says "resultType": "complete" and names the
    server in _meta["io.modelcontextprotocol/serverInfo"]. "server/discover" answers the versions, the
    capabilities and the instructions. An unknown version is refused with -32022 and data
    {"supported": [...], "requested": "..."}.
  A request before "initialize" that names no version is refused (-32602), the message naming both ways in.

Implemented: initialize, notifications/initialized, server/discover, ping, tools/list (one page, the
tools in a fixed order), tools/call (text and image content, isError for a tool that failed: a refused
argument, a program that failed or ran out of time), notifications/cancelled (the call's programs are
killed and no answer is sent for it), notifications/progress for a call whose _meta has a progressToken
(a build's [n/m] lines). JSON-RPC errors: -32700 a line that is not JSON, -32600 not a request (a batch
too: batches left JSON-RPC in 2025-06-18), -32601 an unknown method, -32602 bad params or an unknown tool.
Not implemented (a tool server needs none of them): resources, prompts, completion, logging, the
subscriptions/listen stream (the tools never change: listChanged is not offered), multi round-trip
input requests, tasks, structuredContent and outputSchema, pagination cursors (one page holds all tools).

Framing (stdio): one JSON message a line, UTF-8, no newline inside (json.dumps escapes them); nothing but
messages on stdout; the server's own log on stderr. The server ends when stdin ends, after killing what its
calls still run. Each tools/call runs on its own thread, so a cancellation or a ping is read while a
build runs; the writes to stdout are one at a time (a lock).
"""
import json
import sys
import threading
import traceback

from .run import Job, Stopped

LEGACY = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]
MODERN = ["2026-07-28"]
META_VERSION = "io.modelcontextprotocol/protocolVersion"
META_CAPS = "io.modelcontextprotocol/clientCapabilities"
META_SERVER = "io.modelcontextprotocol/serverInfo"

PARSE_ERROR, INVALID_REQUEST, NO_METHOD, INVALID_PARAMS, INTERNAL = -32700, -32600, -32601, -32602, -32603
UNSUPPORTED_VERSION = -32022


class Tool:
    """One tool: its name, title, description, input schema (JSON Schema 2020-12) and fn(job, args, ctx)."""

    def __init__(self, name, title, description, schema, fn):
        self.name, self.title, self.description, self.schema, self.fn = name, title, description, schema, fn

    def listing(self):
        return {"name": self.name, "title": self.title, "description": self.description, "inputSchema": self.schema}


def check_args(schema, args):
    """The arguments held to the tool's schema (the subset its schemas use); '' or what is wrong."""
    if not isinstance(args, dict):
        return "arguments must be an object"
    props = schema.get("properties", {})
    for key in args:
        if key not in props:
            return f"unknown argument {key!r}; the arguments are: {', '.join(props) or 'none'}"
    for key in schema.get("required", []):
        if key not in args:
            return f"missing argument {key!r}"
    kinds = {"string": str, "integer": int, "number": (int, float), "boolean": bool, "array": list, "object": dict}
    for key, value in args.items():
        p = props[key]
        kind = p.get("type")
        if kind and (not isinstance(value, kinds[kind]) or (kind in ("integer", "number") and isinstance(value, bool))):
            return f"{key} must be a{'n' if kind[0] in 'aeio' else ''} {kind}"
        if "enum" in p and value not in p["enum"]:
            return f"{key} must be one of {', '.join(map(str, p['enum']))}"
        if kind in ("integer", "number"):
            if "minimum" in p and value < p["minimum"] or "maximum" in p and value > p["maximum"]:
                return f"{key} must be from {p.get('minimum')} to {p.get('maximum')}"
        if kind == "array":
            item = p.get("items", {}).get("type")
            if "maxItems" in p and len(value) > p["maxItems"]:
                return f"{key} holds at most {p['maxItems']} items"
            if item and not all(isinstance(v, kinds[item]) and not isinstance(v, bool) for v in value):
                return f"{key} must hold {item}s"
        if kind == "object":
            if not all(isinstance(v, str) for v in value.values()):
                return f"{key} must map names to strings"
    return ""


class Server:
    def __init__(self, tools, info, instructions, out=None, log=None):
        self.tools = {t.name: t for t in tools}
        self.order = [t.name for t in tools]
        self.info, self.instructions = info, instructions
        self.out = out or sys.stdout.buffer
        self.log = log or sys.stderr
        self.legacy = None            # the version agreed by "initialize", or None
        self.jobs = {}                # {request id (as JSON text): Job} of the calls running
        self.lock = threading.Lock()  # one write to stdout at a time; guards self.jobs
        self.threads = []

    # ---- writing ------------------------------------------------------------------------------

    def send(self, message):
        line = json.dumps(message, ensure_ascii=False, separators=(",", ":")) + "\n"
        with self.lock:
            self.out.write(line.encode("utf-8"))
            self.out.flush()

    def error(self, rid, code, message, data=None):
        err = {"code": code, "message": message}
        if data is not None:
            err["data"] = data
        self.send({"jsonrpc": "2.0", "id": rid, "error": err})

    def result(self, rid, result, modern):
        if modern:
            result = dict(result, resultType="complete")
            result["_meta"] = {META_SERVER: self.info}
        self.send({"jsonrpc": "2.0", "id": rid, "result": result})

    # ---- reading ------------------------------------------------------------------------------

    def serve(self, inp=None):
        """Reads messages until stdin ends; then stops every call still running and waits for its thread."""
        inp = inp or sys.stdin.buffer
        for raw in inp:
            line = raw.decode("utf-8", errors="replace").strip()
            if line:
                self.take(line)
        with self.lock:
            jobs = list(self.jobs.values())
        for job in jobs:
            job.cancel()
        for t in self.threads:
            t.join(timeout=10)

    def take(self, line):
        try:
            msg = json.loads(line)
        except json.JSONDecodeError as e:
            self.error(None, PARSE_ERROR, f"Parse error: {e.msg}")
            return
        if not isinstance(msg, dict) or msg.get("jsonrpc") != "2.0" or not isinstance(msg.get("method", ""), str):
            rid = msg.get("id") if isinstance(msg, dict) else None
            self.error(rid if isinstance(rid, (str, int)) else None, INVALID_REQUEST,
                       "Invalid Request: one JSON-RPC 2.0 object a line (no batches)")
            return
        if "method" not in msg:
            return   # a response to nothing this server asked: ignored
        method, params = msg["method"], msg.get("params", {})
        if not isinstance(params, dict):
            if "id" in msg:
                self.error(msg["id"], INVALID_PARAMS, "params must be an object")
            return
        if "id" not in msg:
            self.notified(method, params)
            return
        rid = msg["id"]
        if not isinstance(rid, (str, int)) or isinstance(rid, bool):
            self.error(None, INVALID_REQUEST, "Invalid Request: the id must be a string or an integer")
            return
        self.request(rid, method, params)

    def notified(self, method, params):
        if method == "notifications/cancelled":
            key = json.dumps(params.get("requestId"))
            with self.lock:
                job = self.jobs.get(key)
            if job is not None:
                job.cancel()
        # notifications/initialized and any other notification need nothing

    def era(self, rid, params):
        """(serve, modern): whether to serve the request and in which era; refuses it itself when not."""
        meta = params.get("_meta") if isinstance(params.get("_meta"), dict) else {}
        version = meta.get(META_VERSION)
        if version is None:
            if self.legacy is not None:
                return True, False
            self.error(rid, INVALID_PARAMS, "no protocol version: send initialize first (" + ", ".join(LEGACY)
                       + f") or name {META_VERSION} and {META_CAPS} in _meta (" + ", ".join(MODERN) + ")",
                       {"supported": MODERN + LEGACY})
            return False, False
        if version in MODERN:
            if not isinstance(meta.get(META_CAPS), dict):
                self.error(rid, INVALID_PARAMS, f"Invalid params: _meta must hold {META_CAPS}")
                return False, True
            return True, True
        if version in LEGACY and self.legacy is not None:
            return True, False
        self.error(rid, UNSUPPORTED_VERSION, "Unsupported protocol version",
                   {"supported": MODERN + LEGACY, "requested": version})
        return False, False

    def request(self, rid, method, params):
        if method == "initialize":
            asked = params.get("protocolVersion")
            self.legacy = asked if asked in LEGACY else LEGACY[0]
            self.result(rid, {"protocolVersion": self.legacy, "capabilities": {"tools": {}},
                              "serverInfo": self.info, "instructions": self.instructions}, False)
            return
        if method == "ping":
            meta = params.get("_meta") if isinstance(params.get("_meta"), dict) else {}
            self.result(rid, {}, meta.get(META_VERSION) in MODERN)
            return
        serve, modern = self.era(rid, params)
        if not serve:
            return
        if method == "server/discover":
            self.result(rid, {"supportedVersions": MODERN + LEGACY, "capabilities": {"tools": {}},
                              "instructions": self.instructions}, modern)
        elif method == "tools/list":
            self.result(rid, {"tools": [self.tools[n].listing() for n in self.order]}, modern)
        elif method == "tools/call":
            self.call(rid, params, modern)
        else:
            self.error(rid, NO_METHOD, f"Method not found: {method}")

    # ---- tools --------------------------------------------------------------------------------

    def call(self, rid, params, modern):
        name = params.get("name")
        tool = self.tools.get(name) if isinstance(name, str) else None
        if tool is None:
            self.error(rid, INVALID_PARAMS, f"Unknown tool: {name}")
            return
        args = params.get("arguments", {})
        token = (params.get("_meta") or {}).get("progressToken") if isinstance(params.get("_meta"), dict) else None
        job = Job(self.progress_sender(token) if isinstance(token, (str, int)) else None)
        key = json.dumps(rid)
        with self.lock:
            self.jobs[key] = job
        t = threading.Thread(target=self.work, args=(rid, key, tool, args, job, modern), daemon=True)
        self.threads = [x for x in self.threads if x.is_alive()] + [t]
        t.start()

    def progress_sender(self, token):
        state = {"n": 0}

        def progress(done, total, message):
            state["n"] = max(state["n"] + 1e-6, float(done))   # strictly increasing, as the protocol asks
            note = {"progressToken": token, "progress": state["n"], "message": message}
            if total:
                note["total"] = float(total)
            self.send({"jsonrpc": "2.0", "method": "notifications/progress", "params": note})
        return progress

    def work(self, rid, key, tool, args, job, modern):
        try:
            wrong = check_args(tool.schema, args)
            if wrong:
                content, failed = [{"type": "text", "text": f"{tool.name}: {wrong}"}], True
            else:
                content, failed = tool.fn(job, args)
        except Stopped:
            content = None
        except Exception as e:   # a fault in the server itself: said to the caller, the trace to stderr
            traceback.print_exc(file=self.log)
            content, failed = [{"type": "text", "text": f"{tool.name}: the server failed: {e!r}"}], True
        with self.lock:
            self.jobs.pop(key, None)
        if content is None or job.cancelled.is_set():
            return   # cancelled: the protocol sends nothing more for it
        self.result(rid, {"content": content, "isError": bool(failed)}, modern)
