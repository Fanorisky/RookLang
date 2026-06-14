"""Check that HTTPS uses the certificates of Windows. Adds a root for the machine while it runs."""
import http.server
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading

SOURCE = """
import env
import http
async fn main() {
    for url in env.args() {
        match await http.get(url) {
            Ok(reply) => { print(reply.status) }
            Err(error) => { print(error) }
        }
    }
}
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def log_message(self, *args):
        pass


class Server(http.server.ThreadingHTTPServer):
    def handle_error(self, *args):  # Clients that distrust the server hang up.
        pass


def main(rook, root):
    def openssl(*args):
        subprocess.run(["openssl", *map(str, args)], cwd=root, check=True, capture_output=True)

    def serve(name):
        server = Server(("127.0.0.1", 0), Handler)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(root / f"{name}.crt", root / "server.key")
        server.socket = context.wrap_socket(server.socket, server_side=True,
                                            do_handshake_on_connect=False)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        return server.server_port

    openssl("req", "-newkey", "rsa:2048", "-nodes", "-keyout", "server.key", "-out", "server.csr",
            "-subj", "/CN=localhost")
    (root / "names").write_text("subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth")
    for name in ("known", "unknown"):
        openssl("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", f"{name}-root.key",
                "-out", f"{name}-root.crt", "-days", 30, "-subj", f"/CN=Rook test {name}",
                "-addext", "keyUsage=critical,keyCertSign")
        openssl("x509", "-req", "-in", "server.csr", "-CA", f"{name}-root.crt", "-CAkey",
                f"{name}-root.key", "-CAcreateserial", "-days", 30, "-out", f"{name}.crt",
                "-extfile", "names")
    known, unknown = serve("known"), serve("unknown")
    urls = [f"https://localhost:{known}/", f"https://127.0.0.1:{known}/",
            f"https://localhost:{unknown}/"]
    (root / "main.rook").write_text(SOURCE)

    def ask():
        return subprocess.run([rook, "run", root / "main.rook", "--", *urls], check=True,
                              capture_output=True, text=True, timeout=120).stdout.splitlines()

    refused = "HTTP: TLS certificate: Windows does not trust the server"
    assert ask() == [refused] * 3, ask()
    subprocess.run(["certutil", "-addstore", "Root", root / "known-root.crt"], check=True)
    try:
        assert ask() == ["200", refused, refused], ask()
    finally:
        subprocess.run(["certutil", "-delstore", "Root", "Rook test known"], check=True)


with tempfile.TemporaryDirectory() as folder:
    main(Path(sys.argv[1]).resolve(), Path(folder))
print("trust ok")
