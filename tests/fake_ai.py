"""AI の画面を確かめるための、Claude API のふりをする小さなサーバー。決まった答えだけを返す。"""

import http.server
import json
import threading


def answer(body):
    """(中身のブロックの並び, 終わり方)。"""
    last = body["messages"][-1]["content"]
    if last[0]["type"] == "tool_result":
        return [("text", "three を THREE にしました。typed.txt:3 です。")], "end_turn"
    edit = {"path": "typed.txt", "old_text": "three\n", "new_text": "THREE\n"}
    return [("text", "調べます。"), ("propose_edit", edit)], "tool_use"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def event(self, value):
        self.wfile.write(f"event: {value['type']}\ndata: {json.dumps(value)}\n\n".encode())
        self.wfile.flush()

    def do_POST(self):
        blocks, stop = answer(json.loads(self.rfile.read(int(self.headers["content-length"]))))
        self.send_response(200)
        self.send_header("content-type", "text/event-stream")
        self.end_headers()
        self.event({"type": "message_start", "message": {"usage": {"input_tokens": 1}}})
        for i, (kind, value) in enumerate(blocks):
            if kind == "text":
                start, delta = {"type": "text", "text": ""}, {"type": "text_delta", "text": value}
            else:
                start = {"type": "tool_use", "id": f"c{i}", "name": kind, "input": {}}
                delta = {"type": "input_json_delta", "partial_json": json.dumps(value)}
            self.event({"type": "content_block_start", "index": i, "content_block": start})
            self.event({"type": "content_block_delta", "index": i, "delta": delta})
            self.event({"type": "content_block_stop", "index": i})
        self.event({"type": "message_delta", "delta": {"stop_reason": stop}, "usage": {}})
        self.event({"type": "message_stop"})


def start():
    """裏で動かし、URL を返す。"""
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return f"http://127.0.0.1:{server.server_port}"
