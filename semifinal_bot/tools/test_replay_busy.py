import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import websocket

from review_ranked import load_game, reserve_player, review
from tower_timeline import ViewerBusy, player_frames


class ReplayBusyTests(unittest.TestCase):
    @patch("review_ranked.player_frames")
    def test_local_fetch_reservation_allows_cached_games(self, frames):
        session = Mock(headers={"Authorization": "Bearer test"})
        with tempfile.TemporaryDirectory() as tmp, \
                patch("review_ranked.VIEWER_LOCK", Path(tmp) / "viewer.lock"), \
                patch("review_ranked.CACHE", Path(tmp) / "review"):
            with reserve_player():
                with self.assertRaises(ViewerBusy):
                    load_game(session, "a" * 32, 1)
                frames.assert_not_called()
            data = [{"frame": {"result": {"winner": 0}}}]
            frames.return_value = data
            self.assertEqual(load_game(session, "a" * 32, 1), data)
            with reserve_player():
                self.assertEqual(load_game(session, "a" * 32, 1), data)
            frames.assert_called_once()

    @patch("tower_timeline.websocket.create_connection")
    @patch("review_ranked.get_json")
    def test_busy_viewer_defers_series_without_per_game_retries(self, get, connect):
        get.return_value = dict(match={}, rounds=[dict(game=i, replay=1) for i in (1, 2, 3)])
        connect.return_value.recv_data.return_value = (
            websocket.ABNF.OPCODE_CLOSE, (4409).to_bytes(2, "big"))
        session = Mock(headers={"Authorization": "Bearer test"})
        # A live review can hold the real viewer lock. This test exercises
        # the server's close frame, so it must acquire a separate local lock.
        with tempfile.TemporaryDirectory() as tmp, \
                patch("review_ranked.VIEWER_LOCK", Path(tmp) / "viewer.lock"), \
                patch("review_ranked.CACHE", Path(tmp) / "review"):
            report = review(session, "a"*32)
            self.assertEqual(list((Path(tmp) / "review").iterdir()), [])
        self.assertEqual(len(report["rounds"]), 1)
        self.assertIn("replay_error", report["rounds"][0])
        connect.assert_called_once()
        connect.return_value.close.assert_called_once()

    @patch("tower_timeline.websocket.create_connection")
    def test_complete_and_incomplete_streams(self, connect):
        for count in (1, 2):
            connect.return_value.recv_data.side_effect = [
                (websocket.ABNF.OPCODE_TEXT, json.dumps(dict(type="start", count=count)).encode()),
                (websocket.ABNF.OPCODE_TEXT, b'{"type":"frames","frames":[{"tick":7}]}'),
                (websocket.ABNF.OPCODE_CLOSE, (1000).to_bytes(2, "big")),
            ]
            stream = player_frames("test", "a"*32, 1)
            if count == 1:
                self.assertEqual(list(stream), [{"tick": 7}])
            else:
                with self.assertRaisesRegex(RuntimeError, "Incomplete replay"):
                    list(stream)


if __name__ == "__main__":
    unittest.main()
