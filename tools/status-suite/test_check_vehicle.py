import unittest
from check_vehicle import evaluate

def paired(case, actor, states):
    server, client = [{"stage":"begin","actor_count":1}, {"stage":"go_sent","actor":actor,"id":9}], [{"stage":"begin","actor_count":1}]
    for seq, state in enumerate(states,1):
        server.append({"stage":"actor_sample","actor":actor,"id":9,"connected":True,"seq":seq})
        client.append({"stage":"vehicle_sample","status_id":case,"actor":actor,"id":9,"vehicle":41,
                       "vehicle_probed":True,"seq":seq,**state})
    for rows in (server,client):
        rows.append({"stage":"end","reason":"duration_elapsed"})
    return server, client

class VehicleReadback(unittest.TestCase):
    def test_health_deltas_and_recovery(self):
        states = [{"body_health":b,"engine_health":e}
                  for b,e in [(1000,1000),(500,1000),(500,200),(1000,1000)] for _ in range(2)]
        server, client = paired("D10", "sync-vehhealth", states)
        self.assertTrue(evaluate("D10",server,client)[0])
        client[7]["vehicle"] = 42
        self.assertFalse(evaluate("D10",server,client)[0])

    def test_tyre_window_order(self):
        states = [{"tyre_slot":0,"window_slot":0,"tyre_burst":t,"window_intact":w}
                  for t,w in [(False,True),(True,True),(True,False)] for _ in range(2)]
        server, client = paired("D12", "sync-tyrewindow", states)
        self.assertTrue(evaluate("D12",server,client)[0])
        client[6].pop("window_intact")
        self.assertFalse(evaluate("D12",server,client)[0])

if __name__ == "__main__":
    unittest.main()
