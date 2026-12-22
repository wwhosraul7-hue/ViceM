import unittest
from check_scope import evaluate

ACTOR = "sync-turn"

def baseline(mode="arm"):
    server = [{"stage": "begin", "actor_count": 1, "mode": mode},
              {"stage": "actor_present", "actor": ACTOR, "id": 7, "ms": 10},
              {"stage": "go_sent", "actor": ACTOR, "id": 7, "ms": 20}]
    client = [{"stage": "begin", "actor_count": 1}]
    return server, client

def epoch(pair, start, distance, seen, connected=True, probe=7):
    server, client = pair
    for n in range(start, start+3):
        base = {"stage": "actor_sample", "seq": n, "actor": ACTOR, "ms": n*500}
        server.append({**base, "connected": connected,
                       **({"id": 7, "distance_m": distance} if connected else {})})
        client.append({**base, "id": 7 if connected else 0,
                       "probe_id": probe, "replica_probe": probe != 0, "listed": seen, "replica_present": seen})

def finish(pair):
    for rows in pair:
        rows.append({"stage":"end", "reason":"duration_elapsed"})
    return pair

class TestScope(unittest.TestCase):
    def test_r5_join_precedes_first_stable_presence(self):
        pair = baseline()
        epoch(pair, 1, 8, True)
        self.assertTrue(evaluate("R5", *finish(pair))[0])
        pair[0][0]["mode"] = "start"
        self.assertFalse(evaluate("R5", *pair)[0])

    def test_r6_leave_scope_requires_real_distance_and_reentry(self):
        pair = baseline("start")
        epoch(pair, 1, 10, True)
        epoch(pair, 4, 365, False)
        epoch(pair, 7, 275, True)
        self.assertTrue(evaluate("R6", *finish(pair))[0])
        for row in pair[0][6:9]:
            row["distance_m"] = 330
        self.assertFalse(evaluate("R6", *pair)[0])

    def test_r7_probes_old_nonzero_id(self):
        for probe, present, outcome in [(7, False, True), (0, False, False), (7, True, False)]:
            with self.subTest(probe=probe, present=present):
                pair = baseline()
                epoch(pair, 1, 10, True)
                pair[0].append({"stage":"actor_dropped","actor":ACTOR,"id":7,"ms":1750})
                epoch(pair, 4, float("inf"), present, connected=False, probe=probe)
                self.assertEqual(evaluate("R7", *finish(pair))[0], outcome)

if __name__ == "__main__":
    unittest.main()
