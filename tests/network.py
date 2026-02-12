"""Exercise the same loopback application in source, bytecode and AOT hosts."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading

APP = r'''
import http
import core
import env
import bytes
import process

fn expect<T>(result: core.Result<T, String>) -> T {
    match result {
        Ok(value) => { return value }
        Err(message) => { assert(false, message) }
    }
    return expect<T>(result)
}
fn failed<T>(result: core.Result<T, String>) -> Bool {
    return match result { Err(_) => true, Ok(_) => false }
}

async fn route(request: http.Request) -> http.Response {
    if request.url == "/fast" { return http.text(200, "fast") }
    assert(request.method == "POST" && request.url == "/echo?q=1", "request target")
    assert(core.valueOr(request.headers.get("x-request"), "") == "local", "header")
    for i in 0..12 { yield }
    let fields = http.headers()
    fields.set("X-Reply", "ok")
    return http.Response(201, fields, request.body)
}

async fn roundtrip(server: http.Server, base: String, ca: String) {
    let serving = http.serveN(server, route, 2)
    let fields = http.headers()
    fields.set("X-Request", "local")
    let raw = expect(bytes.fromArray([0, 128, 255, 1]))
    let slow = http.sendWithCA(http.Request("POST", base + "/echo?q=1", fields, raw), ca)
    let fast = http.sendWithCA(http.Request("GET", base + "/fast", http.headers(), raw), ca)
    var turns = 0
    while !serving.done() || !slow.done() || !fast.done() {
        if !slow.done() { slow.resume() }
        if !fast.done() { fast.resume() }
        if !serving.done() { serving.resume() }
        turns += 1
        assert(turns < 5000, "loopback timeout")
        yield
    }
    assert(expect(serving.value()) == 2 && server.closed, "both requests served")
    let response = expect(slow.value())
    assert(response.status == 201 && response.body == raw, "binary response")
    assert(core.valueOr(response.headers.get("x-reply"), "") == "ok", "response headers")
    let quick = expect(fast.value())
    assert(quick.status == 200 && expect(bytes.decodeUtf8(quick.body)) == "fast", "text")
}

class Routes {
    var pending: Task<core.Result<process.Completed, String>>
    var started: Bool = false

    async fn run(request: http.Request) -> http.Response {
        if request.url == "/fast" { return http.text(200, "ready") }
        this.started = true
        let child = expect(await this.pending)
        return http.text(200, str(child.exitCode))
    }
}

async fn cancelDuringRequest(python: String) {
    let server = expect(http.listen("127.0.0.1", 0))
    let url = "http://127.0.0.1:" + str(server.port)
    let pending = process.run(python, ["-c", "import time; time.sleep(30)"])
    let routes = Routes(pending)
    let serving = http.serve(server, routes.run)
    let slow = http.get(url + "/slow")
    while !routes.started {
        assert(slow.resume() && serving.resume(), "start the slow route")
        yield
    }
    let fast = http.get(url + "/fast")
    while fast.resume() { serving.resume(); yield }
    assert(expect(fast.value()).status == 200 && !pending.done(), "process wait blocked peer")
    serving.cancel()
    assert(pending.cancelled() && server.closed, "release handler and process on cancellation")
    assert(failed(await slow), "client observes closed connection")
    let reuse = expect(http.listen("127.0.0.1", server.port))
    reuse.close()
}

async fn main() {
    let args = env.args()
    await cancelDuringRequest(args[1])
    let server = expect(http.listen("127.0.0.1", 0))
    let address = "http://127.0.0.1:" + str(server.port)
    await roundtrip(server, address, "")
    assert(failed(await http.get(address)), "closed server")
    assert(failed(await http.get("bad url")), "invalid URL")
    let fields = http.headers()
    fields.set("Content-Length", "100")
    let empty = expect(bytes.fromArray([]))
    let invalid = http.Request("POST", address, fields, empty)
    assert(failed(await http.send(invalid)), "reserved framing header")
    let chunked = expect(await http.get(args[0]))
    assert(chunked.status == 404 && expect(bytes.decodeUtf8(chunked.body)) == "abcdef", "chunked")
    let idle = expect(http.listen("127.0.0.1", 0))
    let handle = http.serve(idle, route)
    assert(handle.resume(), "idle server")
    handle.cancel()
    assert(handle.cancelled() && idle.closed, "server cancellation updates status")
    let reuse = expect(http.listen("127.0.0.1", idle.port))
    reuse.close()
    if args.length > 2 {
        let secure = expect(http.listenTLS("127.0.0.1", 0, "cert.pem", "key.pem"))
        let url = "https://localhost:" + str(secure.port)
        await roundtrip(secure, url, "cert.pem")
        let peer = expect(http.listenTLS("127.0.0.1", 0, "cert.pem", "key.pem"))
        let serving = http.serve(peer, route)
        let wrong = http.Request("GET", "https://127.0.0.1:" + str(peer.port), http.headers(), empty)
        let wrongHost = http.sendWithCA(wrong, "cert.pem")
        while wrongHost.resume() { serving.resume(); yield }
        assert(failed(wrongHost.value()), "hostname mismatch")
        let untrusted = http.get("https://localhost:" + str(peer.port))
        while untrusted.resume() { serving.resume(); yield }
        assert(failed(untrusted.value()), "untrusted certificate")
        serving.cancel()
        assert(failed(http.listenTLS("127.0.0.1", 0, "missing", "missing")), "missing key")
    }
    print("ok")
}
'''


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        self.send_response(404)
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        self.wfile.write(b"3\r\nabc\r\n3\r\ndef\r\n0\r\n\r\n")

    def log_message(self, *args):
        pass


def main():
    rook, castle = sys.argv[1:]
    with tempfile.TemporaryDirectory() as folder, ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        root = Path(folder)
        source, rbc, exe = root / "app.rook", root / "app.rbc", root / "app"
        source.write_text(APP)
        args = ["--", f"http://127.0.0.1:{server.server_port}/chunked", sys.executable]
        if shutil.which("openssl"):
            subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                            "-keyout", "key.pem", "-out", "cert.pem", "-days", "1",
                            "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost"],
                           cwd=root, check=True, stderr=subprocess.PIPE)
            args.append("tls")
        else:
            print("openssl CLI unavailable, skipping TLS certificate tests", file=sys.stderr)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        subprocess.run([rook, "build", source, "-o", rbc], cwd=root, check=True)
        subprocess.run([rook, "build", rbc, "--native", "-o", exe], cwd=root, check=True)
        for cmd in ([rook, "run", source], [rook, "run", rbc], [castle, rbc], [exe]):
            proc = subprocess.run([*cmd, "--profile", *args], cwd=root, timeout=40,
                                  text=True, capture_output=True)
            assert proc.returncode == 0 and proc.stdout == "ok\n", (cmd, proc.stdout, proc.stderr)
            assert "Castle HTTP: completed=" in proc.stderr and "Castle HTTP: completed=0" not in proc.stderr
            assert "Castle async error: HTTP" in proc.stderr and "at async http::sendWithCA" in proc.stderr
            assert "at async main (" in proc.stderr
            assert "Castle tasks: resumes=" in proc.stderr and "awaits=0 " not in proc.stderr
            assert "queue_peak=0" not in proc.stderr and "Castle memory: allocations=" in proc.stderr
        subprocess.run([exe, *args], cwd=root, timeout=40, check=True)
        server.shutdown()


if __name__ == "__main__":
    main()
