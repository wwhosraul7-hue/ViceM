import unittest
from check_pilot import evaluate

def streams():
    server = [{"stage":"begin","actor_count":1}, {"stage":"go_sent","actor":"sync-shoot","id":7,"ms":100}]
    client = [{"stage":"begin","actor_count":1}]
    for n in (1, 2, 3):
        row = {"stage":"actor_sample","actor":"sync-shoot","id":7,"seq":n,"ms":500*n}
        server.append({**row,"connected":True})
        client.append({**row,"replica_present":True})
    server.append({"stage":"end","reason":"duration_elapsed"})
    client.append({"stage":"end","reason":"duration_elapsed"})
    return server, client

class Calibration(unittest.TestCase):
    def test_matching_replicas(self):
        self.assertTrue(evaluate(*streams())[0])

    def test_missing_replica(self):
        server, client = streams()
        client[2]["replica_present"] = False
        self.assertFalse(evaluate(server, client)[0])

    def test_wrong_id_or_bad_end(self):
        server, client = streams()
        client[1]["id"] = 9
        self.assertFalse(evaluate(server, client)[0])
        server, client = streams()
        client[-1]["reason"] = "end_not_received"
        self.assertFalse(evaluate(server, client)[0])

    def test_extra_actor(self):
        server, client = streams()
        client[0]["actor_count"] = 2
        self.assertFalse(evaluate(server, client)[0])

if __name__ == "__main__":
    unittest.main()
