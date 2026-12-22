import unittest
from check_world import evaluate

def fixture():
    client, server = [{"stage":"begin"}], [{"stage":"begin"}]
    for phase, hour, minute, weather, start in (("day",10,12,0xffaa3344,1), ("night",21,47,17,3)):
        server.append({"stage":"world_target","status_id":"W9","phase":phase,"hour":hour,
                       "minute":minute,"expected_weather_hash":weather})
        for seq in (start,start+1):
            label = {"stage":"world_sample","phase":phase,"seq":seq}
            server.append(label)
            signed = weather if weather <= 2**31-1 else weather-2**32
            client.append({**label,"hour":hour,"minute":minute,"weather_hash":signed,
                           "clock_probed":True,"weather_probed":True})
    server.append({"stage":"world_restore","status_id":"W9"})
    for rows in (client,server):
        rows.append({"stage":"end","reason":"duration_elapsed"})
    return server,client

class WorldChecklist(unittest.TestCase):
    def test_same_targets_on_two_phases(self):
        self.assertTrue(evaluate(*fixture())[0])

    def test_missing_native_never_counts(self):
        server, client = fixture()
        client[2]["weather_probed"] = False
        self.assertFalse(evaluate(server,client)[0])

    def test_nominal_match_flag_does_not_override_real_data(self):
        server, client = fixture()
        client[2]["weather_match"] = True
        client[2]["weather_hash"] = 101
        self.assertFalse(evaluate(server,client)[0])

    def test_requires_world_restore(self):
        server, client = fixture()
        server.pop(-2)
        self.assertFalse(evaluate(server, client)[0])

if __name__ == "__main__":
    unittest.main()
