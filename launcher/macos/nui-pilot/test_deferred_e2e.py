"""Keep a real, uninspectable WebKit renderer alive under delayed invalid viewport evidence."""
import socket
import tempfile
import threading
from test_derby_e2e import ROOT, res, fr, recv, send_json, call
from broker import Session, exact

def main():
    signal_ready=threading.Event()
    delivered=threading.Event()
    failures=[]
    with tempfile.TemporaryDirectory(prefix="vnde.",dir="/tmp") as d, socket.socket() as game:
        game.bind(("127.0.0.1",0));game.listen(1);game.settimeout(10)
        broker=Session()
        def attest(crop, control, cancel):
            # Neither this fixture nor the app can see/activate any actual game window.
            if not signal_ready.wait(8) or cancel.is_set():
                failures.append("renderer did not start while probe was waiting")
                return
            control.sendall(b'["not","a","native","proof"]')
            control.shutdown(socket.SHUT_WR)
            delivered.set()
        def serve():
            try: broker.serve(d,[str(ROOT/"Host")],deferred_window=attest)
            except BaseException as error: failures.append(error)
        worker=threading.Thread(target=serve,daemon=True);worker.start()
        with socket.create_connection(broker.listener.getsockname(),2) as shim:
            shim.settimeout(10);shim.sendall(f"{broker.token} {game.getsockname()[1]}\n".encode())
            assert exact(shim,1)==b"\x01"
            with game.accept()[0] as conn:
                conn.settimeout(10);assert recv(conn)==(11,[])
                page=b"<!doctype html><script>addEventListener('message',e=>fetch('https://vimp-derby/event',{method:'POST',body:JSON.stringify(e.data)}));fetch('https://vimp-derby/ready',{method:'POST'});</script>"
                conn.sendall(fr(1,res,b"html/index.html",page)+fr(2,res,b"html/index.html"))
                _,idx=call(conn,"ready");send_json(conn,6,idx,document={})
                assert not delivered.is_set()
                signal_ready.set()
                assert delivered.wait(2)
                send_json(conn,4,res,document={"still":"routed"})
                data,idx=call(conn,"event");assert data=={"still":"routed"},data
                send_json(conn,6,idx,document={})
        worker.join(5);assert not worker.is_alive() and not failures,failures
    print("PASS: real native-only host starts without foreground proof and keeps its page after invalid private evidence")
if __name__=="__main__": main()
