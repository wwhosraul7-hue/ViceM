import socket, unittest
from broker import request
T='a'*64
def run(line):
    a,b=socket.socketpair()
    with a,b:
        a.sendall(line+b'\n'); a.shutdown(socket.SHUT_WR)
        return request(b,T)
class Wire(unittest.TestCase):
    def test_legacy(self): self.assertEqual(run((T+' 123').encode()),(123,None))
    def test_g1(self): self.assertEqual(run((T+' 65535 G1 2100 1500 0 2 0 0').encode()),(65535,(2100,1500,0,2,0,0)))
    def test_bad(self):
        for line in ['b'*64+' 150 G1 800 500 0 0 0 0',T+' 65536',T+' 1 G1 320 200 200 0 200 0', T+' 1 G1 800 500 0 -1 0 0',T+' 1 G2',T+' 1 G1 99999 500 0 0 0 0',T+' 1 G1 '+'9'*160]:
            with self.subTest():
                with self.assertRaises(ValueError):run(line.encode())
if __name__=='__main__':unittest.main()
