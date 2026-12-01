"""Pal Studio as a desktop app: the editor in its own window (WebView2 through pywebview), served by
the Flask app on a free local port."""

from __future__ import annotations

import ctypes
import logging
import sys
import threading

from werkzeug.serving import make_server

from . import paths
from .ui import create_app

TITLE = "Pal Studio"
MB_YESNO = 0x4
MB_ICONWARNING = 0x30
IDYES = 6


class Api:
    """What the page reaches as window.pywebview.api."""

    def __init__(self) -> None:
        self.dirty = False

    def set_dirty(self, dirty: bool) -> None:
        self.dirty = bool(dirty)


def _confirm_close(api: Api) -> bool:
    if not api.dirty:
        return True
    if sys.platform != "win32":
        return True
    # A native box, since the page cannot be asked while the window is closing.
    answer = ctypes.windll.user32.MessageBoxW(None, "The pack has unsaved changes. Close Pal Studio anyway?", TITLE,
                                              MB_YESNO | MB_ICONWARNING)
    return answer == IDYES


def run(debug: bool = False) -> None:
    import webview

    paths.ensure_home()
    if sys.stderr is None:  # the windowed exe has no console
        log = open(paths.HOME / "studio.log", "w", encoding="utf-8", buffering=1)
        sys.stdout = sys.stderr = log
    logging.getLogger("werkzeug").setLevel(logging.WARNING)
    server = make_server("127.0.0.1", 0, create_app(), threaded=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    api = Api()
    window = webview.create_window(TITLE, f"http://127.0.0.1:{server.server_port}/", js_api=api,
                                   width=1440, height=920, min_size=(1000, 640), text_select=True)
    window.events.closing += lambda: _confirm_close(api)
    try:
        # A fixed profile keeps the recent packs list and remembered settings between runs.
        webview.start(debug=debug, private_mode=False, storage_path=str(paths.HOME / ".webview"))
    finally:
        server.shutdown()
