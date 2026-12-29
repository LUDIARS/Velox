"""画面を立ち上げ、1 フレームに何回も届くほど速くキーを送って、結果の保存で確かめる。

使い方: xvfb-run -a python3 tests/ui_smoke.py build/verify/bin/velox  (xdotool が要る)
"""

import os
import pathlib
import subprocess
import sys
import tempfile
import time

import fake_ai


def tool(*args):
    return subprocess.run(["xdotool", *args], capture_output=True, text=True, timeout=30).stdout.split()


def wait(what, ready, seconds=20):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if found := ready():
            return found
        time.sleep(0.1)
    sys.exit(f"{what}を待ちきれませんでした")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as folder:
        path = pathlib.Path(folder) / "typed.txt"
        path.write_text("one\ntwo\nthree\nfour\n")
        settings = pathlib.Path(folder) / "settings.toml"
        settings.write_text(f'[ai]\nurl = "{fake_ai.start()}"\n')
        (pathlib.Path(folder) / ".git").mkdir()  # プロジェクトとして開かれるようにする
        environment = os.environ | {"ANTHROPIC_API_KEY": "test"}
        app = subprocess.Popen(
            [sys.argv[1], str(path), "--settings", str(settings)], env=environment
        )
        try:
            window = wait("ウィンドウ", lambda: tool("search", "--pid", str(app.pid)))[-1]
            time.sleep(1)

            def expect(name, keys, text):
                tool("key", "--delay", "0", "--window", window, *keys, "ctrl+s")
                wait(name, lambda: path.read_text() == text or app.poll() is not None, 5)
                if app.poll() is not None:
                    sys.exit(f"{name}: 途中で終わりました")
                print(f"{name}: ok")

            expect("続けて打った文字がすべて入る", list("abcdefgh"), "abcdefghone\ntwo\nthree\nfour\n")
            expect(
                "開いたばかりの窓に打った文字が抜けず、閉じたあとは本文に入る",
                ["ctrl+g", "4", "colon", "3", "Return", "X", "Y"],
                "abcdefghone\ntwo\nthree\nfoXYur\n",
            )
            tool("key", "--delay", "0", "--window", window, "ctrl+l", *"abc", "Return")
            time.sleep(2)
            tool("key", "--delay", "0", "--window", window, "ctrl+shift+Return")
            time.sleep(0.5)
            expect(
                "AI の提案を採用すると、開いている本文に入る",
                ["ctrl+Tab"],
                "abcdefghone\ntwo\nTHREE\nfoXYur\n",
            )
        finally:
            app.kill()
            app.wait()


main()
