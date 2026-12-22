import json, os, socket, struct, sys, tempfile, threading, unittest
from broker import Session, MAX, exact

def frame(kind, *fields):
    body = bytes([kind]) + b"".join(struct.pack("<I", len(f)) + f for f in fields)
    return struct.pack("<I",len(body)) + body

MESSAGE = frame(4,b"derby",b'{"visible":true}')
CALL = frame(10,b"derby",b"ready",b"{}",b"1")

if sys.argv[1:2] == ["--socket"]:
    with socket.socket(socket.AF_UNIX) as renderer:
        renderer.settimeout(3)
        renderer.connect(sys.argv[2])
        renderer.sendall(frame(11))
        if exact(renderer,len(MESSAGE)) != MESSAGE:
            sys.exit(1)
        renderer.sendall(CALL)
        if "--deferred-window-fd" in sys.argv:
            fd=int(sys.argv[sys.argv.index("--deferred-window-fd")+1])
            with socket.socket(fileno=fd) as control:
                control.settimeout(2)
                data=bytearray()
                while chunk:=control.recv(512): data.extend(chunk)
            # Report back along the fake renderer data channel only in this fixture.
            renderer.sendall(frame(6, bytes(data)))
        if renderer.recv(1):
            sys.exit(1)
    sys.exit(0)

class BridgeTests(unittest.TestCase):
    def test_no_game_connection_until_auth_and_frame_roundtrip(self):
        with tempfile.TemporaryDirectory(prefix="vnb.",dir="/tmp") as d, socket.socket() as game:
            game.bind(("127.0.0.1",0)); game.listen(1); game.settimeout(0.15)
            broker = Session()
            self.assertEqual(broker.listener.getsockname()[0],"127.0.0.1")
            failures=[]
            def run():
                try: broker.serve(d, [sys.executable, __file__])
                except BaseException as e: failures.append(e)
            thread=threading.Thread(target=run); thread.start()
            with socket.create_connection(broker.listener.getsockname(), 1) as wrong:
                wrong.sendall(b"z"*64+f" {game.getsockname()[1]}\n".encode())
                self.assertEqual(wrong.recv(1),b"")
            with self.assertRaises(TimeoutError):
                game.accept()
            with socket.create_connection(broker.listener.getsockname(), 2) as shim:
                shim.sendall(f"{broker.token} {game.getsockname()[1]}\n".encode())
                self.assertEqual(exact(shim,1),b"\x01")
                game.settimeout(2)
                with game.accept()[0] as client:
                    client.settimeout(2)
                    self.assertEqual(exact(client,5),frame(11))
                    client.sendall(MESSAGE[:2]); client.sendall(MESSAGE[2:])
                    self.assertEqual(exact(client,len(CALL)),CALL)
                    client.sendall(struct.pack("<I",MAX+1))
                    self.assertEqual(client.recv(1),b"")
                self.assertEqual(shim.recv(1),b"")
            thread.join(3)
            self.assertFalse(thread.is_alive())
            self.assertEqual(failures,[])

    def test_authenticated_game_connect_does_not_wait_for_window_probe(self):
        with tempfile.TemporaryDirectory(prefix="vnb.",dir="/tmp") as d, socket.socket() as game:
            game.bind(("127.0.0.1",0)); game.listen(1); game.settimeout(1)
            requesting=threading.Event()
            unblock=threading.Event()
            failures=[]
            broker=Session()
            argv=[sys.executable,__file__]
            def geometry(_):
                requesting.set()
                if not unblock.wait(3):
                    raise TimeoutError("fixture never unblocked geometry selection")
                return argv,()
            def root():
                try:
                    broker.serve(d,argv,host_selection=geometry)
                except Exception as error:
                    failures.append(error)
            worker=threading.Thread(target=root); worker.start()
            try:
                with socket.create_connection(broker.listener.getsockname(),2) as shim:
                    shim.settimeout(2)
                    shim.sendall(f"{broker.token} {game.getsockname()[1]}\n".encode())
                    self.assertTrue(requesting.wait(1))
                    # This accept must not wait for a native window/probe/WebKit.
                    with game.accept()[0] as client:
                        client.settimeout(2)
                        shim.settimeout(.15)
                        with self.assertRaises(TimeoutError):
                            shim.recv(1)
                        shim.settimeout(2)
                        unblock.set()
                        self.assertEqual(exact(shim,1),b"\x01")
                        self.assertEqual(exact(client,5),frame(11))
                        client.sendall(MESSAGE)
                        self.assertEqual(exact(client,len(CALL)),CALL)
            finally:
                unblock.set()
                worker.join(4)
            self.assertFalse(worker.is_alive())
            self.assertEqual(failures,[])

    def test_native_renderer_ready_before_deferred_attestation(self):
        with tempfile.TemporaryDirectory(prefix="vnd.",dir="/tmp") as d, socket.socket() as game:
            game.bind(("127.0.0.1",0)); game.listen(1); game.settimeout(2)
            gate=threading.Event()
            failures=[]
            broker=Session()
            evidence=json.dumps(["private", "native proof"]).encode()
            def attest(crop, control, cancel):
                if crop != (1600,900,4,48,4,4) or not gate.wait(4) or cancel.is_set():
                    failures.append("probe was not reached with a live connection")
                    return
                control.sendall(evidence)
            def root():
                try: broker.serve(d,[sys.executable,__file__],deferred_window=attest)
                except Exception as error: failures.append(error)
            worker=threading.Thread(target=root); worker.start()
            try:
                with socket.create_connection(broker.listener.getsockname(),2) as shim:
                    shim.settimeout(2)
                    shim.sendall(f"{broker.token} {game.getsockname()[1]} G1 1600 900 4 48 4 4\n".encode())
                    self.assertEqual(exact(shim,1),b"\x01")
                    with game.accept()[0] as client:
                        client.settimeout(2)
                        self.assertFalse(gate.is_set())
                        self.assertEqual(exact(client,5),frame(11))
                        client.sendall(MESSAGE)
                        self.assertEqual(exact(client,len(CALL)),CALL)
                        # Resume exact native attestation after NUI is already running.
                        gate.set()
                        proof=frame(6,evidence)
                        self.assertEqual(exact(client,len(proof)),proof)
                self.assertTrue(gate.is_set())
            finally:
                gate.set();worker.join(4)
            self.assertFalse(worker.is_alive())
            self.assertEqual(failures,[])

unittest.main()
