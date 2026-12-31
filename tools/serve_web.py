"""Serves a game exported for the browser on this computer, with the headers its threads need.

    python tools/serve_web.py ../MyGame/Export/Web [--port 8600] [--open]

Only this computer can reach it. When the port is taken it tries the next ones; saved games
belong to the address, so another port starts without them. --open shows it in the default browser. Prints the address as its first line, then what went wrong.
"""
import argparse
import functools
import http.server
import pathlib
import sys
import threading
import webbrowser


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".wasm": "application/wasm", ".js": "text/javascript", ".data": "application/octet-stream"}

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()

    def log_request(self, code="-", size="-"):
        if str(int(code) if hasattr(code, "real") else code)[:1] in "45":
            super().log_request(code, size)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    # Windows: without this a second server could share the port, and answer half the requests.
    allow_reuse_address = sys.platform != "win32"

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):   # a closed tab
            super().handle_error(request, client_address)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=pathlib.Path)
    parser.add_argument("--port", type=int, default=8600)
    parser.add_argument("--open", action="store_true")
    options = parser.parse_args()
    if not (options.folder / "index.html").is_file():
        parser.error(f"{options.folder} holds no index.html: export the game for Web first")
    handler = functools.partial(Handler, directory=str(options.folder.resolve()))
    for port in range(options.port, options.port + 20):
        try:
            server = Server(("127.0.0.1", port), handler)
            break
        except OSError as error:
            reason = error
    else:
        sys.exit(f"No free port from {options.port} on ({reason}).")
    address = f"http://localhost:{server.server_port}/"
    print(address, flush=True)
    if options.open:   # beside the serving: some browsers' start waits for the page
        threading.Thread(target=webbrowser.open, args=(address,), daemon=True).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
