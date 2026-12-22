import unittest
from nui_status import classify
class StatusTest(unittest.TestCase):
    def test_chat_text_resembling_protocol_not_an_event(self):
        self.assertEqual(classify(["[01:02:03.000] chat: Hi nui: the page window connected"]),([], "no_host_evidence"))
    def test_midnight_and_privacy(self):
        events,last=classify(["[23:59:59.990] nui: the page window connected","[00:00:00.128] nui: the page window went away usersecret", "[00:00:01.000] chat: private"])
        self.assertEqual(last,"host_lost");self.assertEqual(events[-1], "00:00:00.128 host_lost after 138 ms")
    def test_restart_does_not_reuse_connection(self):
        events,last=classify(["[01:00:00.000] nui: the page window connected","[02:00:00.000] nui: started the page window: secret path", "[02:00:00.001] nui: the page window went away"])
        self.assertEqual(events[-1],"02:00:00.001 host_lost")
if __name__=="__main__": unittest.main()
