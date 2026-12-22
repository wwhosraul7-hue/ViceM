import signal
import subprocess
import unittest
from unittest.mock import Mock, patch
from pilot import stop_group

class CleanupTests(unittest.TestCase):
    def test_group_denial_falls_back_to_exact_owned_child(self):
        p=Mock(pid=123)
        p.poll.return_value=None
        p.wait.side_effect=[subprocess.TimeoutExpired("owned",1),0]
        with patch("pilot.os.killpg",side_effect=PermissionError) as group:
            stop_group(p)
        self.assertEqual(group.call_count,2)
        self.assertEqual([c.args[0] for c in p.send_signal.call_args_list],[signal.SIGTERM,signal.SIGKILL])
    def test_exited_child_is_never_signalled(self):
        p=Mock(pid=123)
        p.poll.return_value=0
        with patch("pilot.os.killpg") as group:
            stop_group(p)
        group.assert_not_called()
        p.send_signal.assert_not_called()

if __name__=="__main__": unittest.main()
