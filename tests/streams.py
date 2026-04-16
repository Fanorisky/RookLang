"""Exercise TCP and WebSocket peers in source, bytecode and native hosts."""
import base64
import hashlib
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading

APP = r'''
import bytes
import collections
import core
import env
import tcp
import websocket

fn expect<T>(result: core.Result<T, String>) -> T {
    match result {
        Ok(value) => { return value }
        Err(message) => { assert(false, message) }
    }
    return expect<T>(result)
}
fn failure<T>(result: core.Result<T, String>) -> String {
    return match result { Err(message) => message, Ok(_) => "" }
}
fn textOf(result: core.Result<websocket.Message, String>) -> String {
    return match expect(result) {
        Text(value) => value
        Binary(data) => "binary ${data.length}"
        Closed(code, reason) => "closed ${code} ${reason}"
    }
}
fn block(size: Int) -> Bytes {
    var data = expect(bytes.fromArray([0, 128, 255, 10]))
    while data.length < size { data = bytes.concat(data, data) }
    return data
}
fn port(text: String) -> Int { return __rook_parse_int(text)[0] }

async fn echoLines(connection: tcp.Connection) {
    while true {
        match await connection.readLine() {
            Ok(line) => {
                match line {
                    Some(text) => {
                        if text == "leave" { return }
                        await connection.writeText("<${text}>\n")
                    }
                    None => {
                        await connection.writeText("bye\n")
                        return
                    }
                }
            }
            Err(_) => { return }
        }
    }
}
async fn echoMessages(connection: websocket.Connection) {
    while true {
        match await connection.receive() {
            Ok(message) => {
                match message {
                    Text(value) => { await connection.send(connection.target + " " + value) }
                    Binary(data) => { await connection.sendBytes(data) }
                    Closed(_, _) => { return }
                }
            }
            Err(_) => { return }
        }
    }
}
async fn exchange(connection: tcp.Connection, data: Bytes) {
    expect(await connection.write(data))
    expect(await connection.finish())
}
async fn sink(connection: tcp.Connection, size: Int) -> Bytes {
    let data = expect(await connection.readExact(size))
    assert(expect(await connection.read(1)).length == 0, "end of stream")
    assert(expect(await connection.read(1)).length == 0, "end of stream stays")
    expect(await connection.writeText("done"))
    return data
}

fn dial(port: Int, caFile: String) -> Task<core.Result<tcp.Connection, String>> {
    if caFile == "" { return tcp.connect("127.0.0.1", port) }
    return tcp.connectWithCA("localhost", port, caFile)
}
async fn pair(listener: tcp.Listener, caFile: String) {
    let connecting = dial(listener.port, caFile)
    let accepting = listener.accept()
    while accepting.resume() {
        if !connecting.done() { connecting.resume() }
        yield
    }
    let server = expect(accepting.value())
    let data = block(1000000)
    let receiving = sink(server, data.length)
    while !connecting.done() {
        connecting.resume()
        receiving.resume()
        yield
    }
    let client = expect(connecting.value())
    collect()
    let sending = exchange(client, data)
    while !receiving.done() || !sending.done() {
        if !receiving.done() { receiving.resume() }
        if !sending.done() { sending.resume() }
        yield
    }
    assert(receiving.value() == data, "binary transfer in both buffers")
    assert(failure(await client.writeText("late")) == "TCP: the sending side is closed", "finished")
    assert(expect(bytes.decodeUtf8(expect(await client.readExact(4)))) == "done", "half close")
    client.timeoutMillis = 20
    assert(failure(await client.read(1)) == "TCP: timeout" && !client.closed, "read timeout")
    server.close()
    client.timeoutMillis = 0
    assert(failure(await client.readExact(1)) != "" && client.closed, "early end")
    assert(failure(await client.read(1)) == "TCP: connection closed", "closed connection")
}

fn dropped() -> Int {
    return expect(tcp.listen("127.0.0.1", 0)).port
}

async fn lifetime() {
    let released = dropped()
    collect()
    let listener = expect(tcp.listen("127.0.0.1", released))
    assert(listener.port == released, "collected listener releases its port")
    assert(failure(tcp.listen("127.0.0.1", released)) != "", "port in use")
    let waiting = tcp.serve(listener, echoLines)
    let client = expect(await tcp.connect("127.0.0.1", released))
    waiting.resume()
    waiting.cancel()
    assert(waiting.cancelled() && listener.closed, "cancelled server")
    match await client.readLine() {
        Ok(line) => assert((line ?? "end") == "end", "server closed its connection")
        Err(_) => {}
    }
    assert(failure(await tcp.connect("127.0.0.1", released)) != "", "refused")
    assert(failure(await tcp.connect("", 80)) == "TCP: invalid address", "address")
    assert(failure(await websocket.connect("http://localhost/")) == "WebSocket: URL must use ws:// or wss://", "scheme")
}

async fn client(base: String, caFile: String) {
    let headers = collections.Map<String, String>()
    headers.set("Sec-WebSocket-Protocol", "chat.v2, chat.v1")
    headers.set("X-Player", "rani")
    let connection = expect(await websocket.connectWith(base + "/good?room=1", headers, caFile))
    assert(connection.protocol == "chat.v1", "subprotocol")
    assert((connection.headers.get("x-mode") ?? "") == "test", "response header")
    assert(textOf(await connection.receive()) == "early", "frame sent with the handshake")
    assert(textOf(await connection.receive()) == "héllo wörld", "fragments around a ping")
    for size in [0, 125, 126, 65535, 65536, 300000] {
        let data = bytes.slice(block(size), 0, size)
        expect(await connection.sendBytes(data))
        match expect(await connection.receive()) {
            Binary(reply) => assert(reply == data, "echo ${size}")
            _ => assert(false, "binary echo")
        }
    }
    assert(textOf(await connection.receive()) == "closed 4001 enough", "server close")
    assert(connection.stream.closed, "released after close")
    assert(failure(await connection.send("late")) == "WebSocket: connection closed", "send after close")
    assert(failure(await websocket.connectWith(base + "/refuse", collections.Map<String, String>(), caFile))
        == "WebSocket: server refused the upgrade with status 403", "refused upgrade")
    assert(failure(await websocket.connectWith(base + "/forged", collections.Map<String, String>(), caFile))
        == "WebSocket: invalid handshake response", "wrong accept key")
    let masked = expect(await websocket.connectWith(base + "/masked", collections.Map<String, String>(), caFile))
    assert(failure(await masked.receive()) == "WebSocket: invalid frame", "masked server frame")
}

async fn control(address: Int, lines: tcp.Listener, sockets: tcp.Listener) {
    let connection = expect(await tcp.connect("127.0.0.1", address))
    expect(await connection.writeText("${lines.port} ${sockets.port}\n"))
    assert((expect(await connection.readLine()) ?? "") == "stop", "control")
    lines.close()
    sockets.close()
    connection.close()
}

async fn main() {
    let args = env.args()
    await pair(expect(tcp.listen("127.0.0.1", 0)), "")
    await lifetime()
    await client("ws://127.0.0.1:" + args[0], "")
    if args.length > 2 {
        await pair(expect(tcp.listenTLS("127.0.0.1", 0, "cert.pem", "key.pem")), "cert.pem")
        await client("wss://localhost:" + args[2], "cert.pem")
        let listener = expect(tcp.listenTLS("127.0.0.1", 0, "cert.pem", "key.pem"))
        let serving = tcp.serve(listener, echoLines)
        let untrusted = tcp.connectTLS("localhost", listener.port)
        while untrusted.resume() { serving.resume(); yield }
        assert(failure(untrusted.value()) != "", "untrusted certificate")
        assert(serving.resume(), "a failed handshake keeps the server")
        serving.cancel()
    }
    let lines = expect(tcp.listen("127.0.0.1", 0))
    let sockets = expect(tcp.listen("127.0.0.1", 0))
    let echo = tcp.serve(lines, echoLines)
    let messages = websocket.serve(sockets, echoMessages)
    let stopping = control(port(args[1]), lines, sockets)
    while !stopping.done() || !echo.done() || !messages.done() {
        if !stopping.done() { stopping.resume() }
        if !echo.done() { echo.resume() }
        if !messages.done() { messages.resume() }
        yield
    }
    assert(expect(echo.value()) >= 3 && expect(messages.value()) >= 8, "served connections")
    print("ok")
}
'''


def read_exact(peer, count):
    data = b""
    while len(data) < count:
        part = peer.recv(count - len(data))
        if not part:
            raise EOFError("connection closed")
        data += part
    return data


def read_head(peer):
    data = b""
    while not data.endswith(b"\r\n\r\n"):
        data += read_exact(peer, 1)
    first, *lines = data.decode().strip().split("\r\n")
    return first, {k.lower(): v.strip() for k, v in (line.split(":", 1) for line in lines)}


def frame(opcode, payload, final=True, mask=b""):
    size = len(payload)
    bit = 0x80 if mask else 0
    head = bytes([opcode | (0x80 if final else 0)])
    if size < 126:
        head += bytes([bit | size])
    elif size < 65536:
        head += bytes([bit | 126]) + struct.pack(">H", size)
    else:
        head += bytes([bit | 127]) + struct.pack(">Q", size)
    if mask:
        payload = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
    return head + mask + payload


def read_frame(peer, masked):
    first, second = read_exact(peer, 2)
    assert first & 0x80 and bool(second & 0x80) == masked, (first, second)
    size = second & 0x7F
    if size == 126:
        size, = struct.unpack(">H", read_exact(peer, 2))
        assert size > 125
    elif size == 127:
        size, = struct.unpack(">Q", read_exact(peer, 8))
        assert size > 65535
    mask = read_exact(peer, 4) if masked else b"\0\0\0\0"
    data = read_exact(peer, size)
    return first & 15, bytes(b ^ mask[i & 3] for i, b in enumerate(data)) if masked else data


def accept_key(key):
    return base64.b64encode(hashlib.sha1(
        (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()


def serve_peer(peer, errors):
    """Act as an independent WebSocket server for one client connection."""
    try:
        first, headers = read_head(peer)
        path = first.split()[1]
        assert first.startswith("GET ") and headers["sec-websocket-version"] == "13"
        assert len(base64.b64decode(headers["sec-websocket-key"])) == 16
        if path == "/refuse":
            peer.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 2\r\n\r\nno")
            return
        key = "forged" if path == "/forged" else accept_key(headers["sec-websocket-key"])
        reply = ("HTTP/1.1 101 Switching Protocols\r\nUpgrade: WebSocket\r\n"
                 f"Connection: keep-alive, Upgrade\r\nSec-WebSocket-Accept: {key}\r\n")
        if path == "/forged":
            peer.sendall((reply + "\r\n").encode())
            return
        if path == "/masked":
            peer.sendall((reply + "\r\n").encode() + frame(1, b"x", mask=b"abcd"))
            assert read_frame(peer, True) == (8, struct.pack(">H", 1002))
            return
        assert path == "/good?room=1" and headers["x-player"] == "rani"
        reply += "Sec-WebSocket-Protocol: chat.v1\r\nX-Mode: test\r\n\r\n"
        hints = b"HTTP/1.1 103 Early Hints\r\nLink: </a>\r\n\r\n"
        data = hints + reply.encode() + frame(1, b"early")
        peer.sendall(data[:40])
        peer.sendall(data[40:])
        text = "héllo wörld".encode()
        peer.sendall(frame(1, text[:2], final=False) + frame(9, b"beat"))
        assert read_frame(peer, True) == (10, b"beat")
        peer.sendall(frame(0, text[2:9], final=False) + frame(0, text[9:]))
        for _ in range(6):
            opcode, payload = read_frame(peer, True)
            assert opcode == 2
            peer.sendall(frame(2, payload))
        peer.sendall(frame(8, struct.pack(">H", 4001) + b"enough"))
        assert read_frame(peer, True) == (8, struct.pack(">H", 4001))
    except Exception as error:
        errors.append(error)
    finally:
        peer.close()


def listen(errors, context=None):
    server = socket.create_server(("127.0.0.1", 0))

    def run():
        while True:
            try:
                peer, _ = server.accept()
            except OSError:
                return
            if context:
                peer = context.wrap_socket(peer, server_side=True)
            peer.settimeout(20)
            serve_peer(peer, errors)

    threading.Thread(target=run, daemon=True).start()
    return server


def join(port, extra="", path="/room"):
    peer = socket.create_connection(("127.0.0.1", port), timeout=20)
    key = base64.b64encode(b"0123456789abcdef").decode()
    peer.sendall((f"GET {path} HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
                  f"Connection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                  f"Sec-WebSocket-Key: {key}\r\n{extra}\r\n").encode())
    first, headers = read_head(peer)
    assert first.startswith("HTTP/1.1 101 ") and headers["sec-websocket-accept"] == accept_key(key)
    return peer


def check_server(lines, sockets):
    """Act as independent clients of the Rook servers."""
    first = socket.create_connection(("127.0.0.1", lines), timeout=20)
    second = socket.create_connection(("127.0.0.1", lines), timeout=20)
    first.sendall(b"a")
    second.sendall(b"one\ntwo\r\n")
    assert read_exact(second, 12) == b"<one>\n<two>\n"
    first.sendall(b"b\nrest")
    first.shutdown(socket.SHUT_WR)
    assert read_exact(first, 16) == b"<ab>\n<rest>\nbye\n" and first.recv(1) == b""
    second.sendall(b"leave\n")
    assert second.recv(1) == b""
    third = socket.create_connection(("127.0.0.1", lines), timeout=20)
    third.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack(LINGER, 1, 0))
    third.close()

    mask = b"\x01\x80\xff\x37"
    idle = join(sockets)
    peer = join(sockets, "Sec-WebSocket-Protocol: other\r\n")
    peer.sendall(frame(1, "hé".encode(), mask=mask))
    assert read_frame(peer, False) == (1, "/room hé".encode())
    peer.sendall(frame(9, b"p", mask=mask))
    assert read_frame(peer, False) == (10, b"p")
    large = bytes(range(256)) * 1024
    peer.sendall(frame(2, large[:100], final=False, mask=mask) + frame(0, large[100:], mask=mask))
    assert read_frame(peer, False) == (2, large)
    peer.sendall(frame(8, b"", mask=mask))
    assert read_frame(peer, False) == (8, b"") and peer.recv(1) == b""

    for data, code in ((frame(1, b"unmasked"), 1002), (frame(1, b"\xff", mask=mask), 1007),
                       (frame(0, b"stray", mask=mask), 1002), (frame(3, b"", mask=mask), 1002),
                       (b"\xc1\x80" + mask, 1002), (frame(9, b"x" * 126, mask=mask), 1002),
                       (frame(8, b"\x03", mask=mask), 1002),
                       (frame(8, struct.pack(">H", 1005), mask=mask), 1002),
                       (b"\x82\xff" + struct.pack(">Q", 1 << 40) + mask, 1009)):
        bad = join(sockets)
        bad.sendall(data)
        assert read_frame(bad, False) == (8, struct.pack(">H", code)), data[:20]
        bad.close()
    for request, status in ((b"GET / HTTP/1.1\r\nHost: a\r\n\r\n", b" 426 "),
                            (b"GET / HTTP/1.1\r\nHost: a\r\nUpgrade: websocket\r\nConnection: upgrade\r\n"
                             b"Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: short\r\n\r\n", b" 400 ")):
        plain = socket.create_connection(("127.0.0.1", sockets), timeout=20)
        plain.sendall(request)
        assert status in read_exact(plain, 30)
        plain.close()
    join(sockets).close()
    idle.sendall(frame(1, b"still here", mask=mask))
    assert read_frame(idle, False) == (1, b"/room still here")
    idle.close()


def await_peer(control, app):
    for _ in range(40):
        try:
            return control.accept()[0]
        except TimeoutError:
            if app.poll() is not None:
                break
    raise AssertionError("the application did not reach its server test")


LINGER = "hh" if sys.platform in ("win32", "cygwin", "msys") else "ii"


def main():
    rook, castle = sys.argv[1:]
    errors = []
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        source, rbc, exe = root / "app.rook", root / "app.rbc", root / "app"
        source.write_text(APP, encoding="utf-8")
        plain = listen(errors)
        control = socket.create_server(("127.0.0.1", 0))
        control.settimeout(1)
        args = [str(plain.getsockname()[1]), str(control.getsockname()[1])]
        if shutil.which("openssl"):
            import ssl
            subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                            "-keyout", "key.pem", "-out", "cert.pem", "-days", "1",
                            "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost"],
                           cwd=root, check=True, stderr=subprocess.PIPE)
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(root / "cert.pem", root / "key.pem")
            args.append(str(listen(errors, context).getsockname()[1]))
        else:
            print("openssl CLI unavailable, skipping TLS tests", file=sys.stderr)
        subprocess.run([rook, "build", source, "-o", rbc], cwd=root, check=True)
        subprocess.run([rook, "build", rbc, "--native", "-o", exe], cwd=root, check=True)
        for command in ([rook, "run", source], [castle, rbc], [exe]):
            with subprocess.Popen([*command, "--", *args], cwd=root, text=True,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE) as app:
                try:
                    peer = await_peer(control, app)
                    with peer, peer.makefile("rw") as channel:
                        check_server(*map(int, channel.readline().split()))
                        channel.write("stop\n")
                        channel.flush()
                    out, err = app.communicate(timeout=40)
                except BaseException:
                    app.kill()
                    print(app.communicate(), errors, file=sys.stderr)
                    raise
            assert app.returncode == 0 and out == "ok\n" and not errors, (command, out, err, errors)


if __name__ == "__main__":
    main()
