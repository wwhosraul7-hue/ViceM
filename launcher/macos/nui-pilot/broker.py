"""Prototype Mac-owned NUI transport. Renderer stays separate from the relay."""
import ctypes, hmac, os, re, secrets, socket, struct, subprocess, threading

MAX = 64 * 1024 * 1024
TOKEN_PORT = re.compile(rb"([0-9a-f]{64}) ([1-9][0-9]{0,4})\n")

def exact(s, n):
    buf = bytearray()
    while len(buf) < n:
        part = s.recv(n-len(buf))
        if not part:
            raise EOFError
        buf.extend(part)
    return bytes(buf)

def request(conn, token):
    conn.settimeout(0.5)
    frame = bytearray()
    while len(frame) < 144:
        ch = exact(conn, 1)
        frame.extend(ch)
        if ch == b"\n":
            break
    if not frame.endswith(b"\n"):
        raise ValueError("invalid frame")
    fields = frame[:-1].split(b" ")
    match = TOKEN_PORT.fullmatch(b" ".join(fields[:2])+b"\n")
    if not match or not hmac.compare_digest(match[1], token.encode()):
        raise ValueError("invalid token/request")
    port = int(match[2])
    if port > 65535:
        raise ValueError("invalid port")
    geometry = None
    if len(fields) != 2:
        if len(fields) != 9 or fields[2] != b"G1" or not all(re.fullmatch(rb"(?:0|[1-9][0-9]{0,4})", f) for f in fields[3:]):
            raise ValueError("invalid geometry frame")
        w,h,l,t,r,b = (int(f) for f in fields[3:])
        if max(w,h)>32768 or w-l-r<64 or h-t-b<64:
            raise ValueError("invalid geometry bounds")
        geometry = (w,h,l,t,r,b)
    conn.settimeout(None)
    return port, geometry

def control(conn, token):
    return request(conn, token)[0]

def peer_uid(conn):
    uid, gid = ctypes.c_uint(), ctypes.c_uint()
    result = ctypes.CDLL(None, use_errno=True).getpeereid(conn.fileno(), ctypes.byref(uid), ctypes.byref(gid))
    if result:
        raise OSError(ctypes.get_errno(), "getpeereid")
    return uid.value

def pump(src, dst):
    while True:
        head = exact(src, 4)
        size = struct.unpack("<I", head)[0]
        if not 0 < size <= MAX:
            raise ValueError("invalid NUI frame size")
        dst.sendall(head)
        while size:
            data = exact(src, min(size, 65536))
            dst.sendall(data)
            size -= len(data)

class Session:
    def __init__(self):
        self.token = secrets.token_hex(32)
        self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(4)
        self.listener.settimeout(30)

    def environment(self, geometry=False):
        return {**({"VIMP_NUI_MAC_GEOMETRY_V1": "1"} if geometry else {}), "VIMP_NUI_MAC_BROKER_PORT": str(self.listener.getsockname()[1]),
                "VIMP_NUI_MAC_BROKER_TOKEN": self.token}

    def serve(self, directory, host_argv, bounds=(), *, on_geometry=None, host_selection=None, deferred_window=None):
        # The caller owns a fresh mkdtemp/0700 directory. Neither path is supplied by the shim.
        info = os.stat(directory, follow_symlinks=False)
        if not os.path.isdir(directory) or os.path.islink(directory) or info.st_uid != os.getuid() or info.st_mode & 0o077:
            raise ValueError("private session directory required")
        path = os.path.join(directory, "nui.sock")
        for _attempt in range(8):
            conn, _ = self.listener.accept()
            try:
                port, crop = request(conn, self.token)
                break
            except (ValueError, OSError, EOFError):
                conn.close()
        else:
            raise ValueError("no authenticated helper")
        self.listener.close()
        # The native process never inherits the broker token or consumes user-controlled argv.
        native_env = {k: v for k, v in os.environ.items() if k in {"HOME", "USER", "LANG", "LC_ALL", "TMPDIR", "PATH"}}
        # Accept only enumerated developer choices from this local broker environment.
        # No values from the game or the resource protocol reach the child environment.
        for key, value in (("VIMP_NUI_RENDERER", "swiftui-webpage"), ("VIMP_NUI_TRACE_VIEWPORT", "1")):
            if os.environ.get(key) == value:
                native_env[key] = value
        # Let the game's listener become connected immediately after PSK authentication;
        # native window attestation can take seconds. A renderer with a deferred
        # viewport can send READY immediately but has no visible/interactive window yet.
        with conn, socket.create_connection(("127.0.0.1", port), 2) as game, socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as unix:
            game.settimeout(None)
            game.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            if crop is not None and on_geometry is not None:
                on_geometry(crop)  # receiver must independently attest native window, never use Wine PID
            if host_selection is not None:
                host_argv, bounds = host_selection(crop)
            unix.bind(path)
            os.chmod(path, 0o600)
            unix.listen(1)
            unix.settimeout(5)
            control = reader = attester = None
            host = None
            cancel=threading.Event()
            try:
                argv=[*host_argv, "--socket", path, *map(str, bounds)]
                pass_fds=()
                if deferred_window is not None:
                    control,reader=socket.socketpair()
                    pass_fds=(reader.fileno(),)
                    argv.extend(["--deferred-window-fd",str(reader.fileno())])
                host=subprocess.Popen(argv,env=native_env,pass_fds=pass_fds)
                if reader is not None: reader.close()
                with unix.accept()[0] as renderer:
                    if peer_uid(renderer) != os.getuid():
                        raise PermissionError("unexpected helper uid")
                    # Keep auth/control socket open so the Wine shim lifetime follows the renderer.
                    conn.sendall(b"\x01")
                    # Shutdown all peers on either direction's EOF or invalid frame.
                    def shutdown():
                        cancel.set()
                        for sock in (conn, game, renderer):
                            try: sock.shutdown(socket.SHUT_RDWR)
                            except OSError: pass
                    def bridge(src, dst):
                        try: pump(src, dst)
                        except (EOFError, OSError, ValueError): shutdown()
                    def watch():
                        try: conn.recv(1)
                        except OSError: pass
                        shutdown()
                    threads = [threading.Thread(target=bridge, args=(game, renderer)),
                               threading.Thread(target=bridge, args=(renderer, game)),
                               threading.Thread(target=watch)]
                    if deferred_window is not None:
                        def attest():
                            try:
                                deferred_window(crop,control,cancel)
                            except (OSError,ValueError):
                                pass  # viewport remains hidden
                            finally:
                                control.close() # one-shot evidence followed by EOF
                        attester=threading.Thread(target=attest,daemon=True)
                        attester.start()
                    for worker in threads: worker.start()
                    for worker in threads: worker.join()
            finally:
                cancel.set()
                if reader is not None: reader.close()
                if attester is not None: attester.join(1.5)
                if control is not None: control.close()
                if host is not None and host.poll() is None:
                    try: host.wait(timeout=0.5)
                    except subprocess.TimeoutExpired:
                        host.terminate()
                        try: host.wait(timeout=1)
                        except subprocess.TimeoutExpired: host.kill(); host.wait()
